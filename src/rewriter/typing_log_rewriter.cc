// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


#include "rewriter/typing_log_rewriter.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "absl/log/log.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/file_util.h"
#include "base/strings/japanese.h"
#include "base/strings/unicode.h"
#include "base/system_util.h"
#include "base/util.h"
#include "converter/attribute.h"
#include "converter/segments.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/typing_log_key_chooser.h"
#include "rewriter/typing_log_key_store.h"
#include "rewriter/typing_log_writer.h"

namespace mozc {
namespace {

constexpr absl::string_view kDirName = "typing_log";
// How much of the text before the cursor to keep, in characters.
constexpr size_t kMaxContextChars = 40;
// How much already logged text to remember, in characters. It has to cover the
// history segments that the converter keeps.
constexpr size_t kMaxLoggedTextChars = 400;
// How many logged commits can still be reverted.
constexpr size_t kMaxLoggedIds = 256;

std::string LastChars(absl::string_view text, size_t n) {
  const size_t len = Util::CharsLen(text);
  if (len <= n) {
    return std::string(text);
  }
  return std::string(Util::Utf8SubString(text, len - n));
}

// Full-width ASCII (U+FF01..U+FF5E) to ASCII and U+3000 to a space, plus the
// look-alikes in Mozc's own table (such as U+2212 and U+301C).
std::string ToHalfWidth(absl::string_view text) {
  const std::string mapped = japanese::FullWidthAsciiToHalfWidthAscii(text);
  std::string out;
  out.reserve(mapped.size());
  for (const char32_t c : Utf8AsChars32(mapped)) {
    if (c >= 0xFF01 && c <= 0xFF5E) {
      out += static_cast<char>(c - 0xFF01 + 0x21);
    } else if (c == 0x3000) {
      out += ' ';
    } else {
      Util::CodepointToUtf8Append(c, &out);
    }
  }
  return out;
}

// Digits written as single kanji numerals (〇零一二三四五六七八九) or circled
// numbers (⓪, ①..⑳) become ASCII digits, one per character.
std::string NumeralsToDigits(absl::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char32_t c : Utf8AsChars32(text)) {
    switch (c) {
      case U'〇':
      case U'零':
      case U'⓪':
        out += '0';
        continue;
      case U'一':
        out += '1';
        continue;
      case U'二':
        out += '2';
        continue;
      case U'三':
        out += '3';
        continue;
      case U'四':
        out += '4';
        continue;
      case U'五':
        out += '5';
        continue;
      case U'六':
        out += '6';
        continue;
      case U'七':
        out += '7';
        continue;
      case U'八':
        out += '8';
        continue;
      case U'九':
        out += '9';
        continue;
      default:
        break;
    }
    if (c >= U'①' && c <= U'⑨') {
      out += static_cast<char>('1' + (c - U'①'));
    } else if (c >= U'⑩' && c <= U'⑳') {
      out += '1';  // Counts as one digit.
    } else {
      Util::CodepointToUtf8Append(c, &out);
    }
  }
  return out;
}

bool IsPasswordField(const ConversionRequest& request) {
  return request.context().is_private_input() ||
         request.context().input_field_type() == commands::Context::PASSWORD ||
         request.composer().GetInputFieldType() == commands::Context::PASSWORD;
}

}  // namespace

TypingLogRewriter::TypingLogRewriter()
    : TypingLogRewriter(FileUtil::JoinPath(
          SystemUtil::GetUserProfileDirectory(), kDirName)) {}

TypingLogRewriter::TypingLogRewriter(std::string log_dir)
    : TypingLogRewriter(std::move(log_dir),
                        typing_log::CreateDefaultKeyStore()) {}

TypingLogRewriter::TypingLogRewriter(
    std::string log_dir, std::unique_ptr<typing_log::KeyStore> store)
    : log_dir_(std::move(log_dir)),
      writer_(std::make_unique<TypingLogWriter>(log_dir_, std::move(store))) {}

bool TypingLogRewriter::IsEnabled() const {
  return TypingLogWriter::IsEnabled(log_dir_);
}

// Skips text that could be personal or secret: email addresses, numbers (phone,
// card or account numbers) and ASCII-only strings (passwords, URLs, codes).
// Full-width forms count like half-width ones.
bool TypingLogRewriter::LooksSensitive(absl::string_view text) {
  const std::string half = ToHalfWidth(text);
  if (half.empty() || half.find('@') != std::string::npos) {
    return true;
  }
  const bool all_ascii = std::all_of(half.begin(), half.end(), [](char c) {
    return static_cast<unsigned char>(c) < 0x80;
  });
  return all_ascii || HasNumberPattern(half);
}

bool TypingLogRewriter::LooksLikeNumber(absl::string_view text) {
  return HasNumberPattern(ToHalfWidth(text));
}

bool TypingLogRewriter::HasNumberPattern(absl::string_view half) {
  const std::string digits = NumeralsToDigits(half);
  return HasDigitRun(digits) || HasSeparatedNumber(digits);
}

// 6+ digits in a row, or 9+ digits that make up half the text.
// (A date such as 2026年12月31日 has at most 8 digits and is kept.)
bool TypingLogRewriter::HasDigitRun(absl::string_view text) {
  int digit_run = 0, digits = 0;
  for (const char c : text) {
    if (c >= '0' && c <= '9') {
      ++digits;
      if (++digit_run >= 6) {
        return true;
      }
    } else {
      digit_run = 0;
    }
  }
  return digits >= 9 && digits * 2 >= static_cast<int>(Util::CharsLen(text));
}

// 9+ digits with nothing but separators between them, such as 090-1234-5678.
// (A date such as 2026-12-31 has 8 digits and is kept.)
bool TypingLogRewriter::HasSeparatedNumber(absl::string_view text) {
  const std::string joined = absl::StrReplaceAll(
      text, {{"-", ""},  {"/", ""},  {".", ""},  {",", ""},  {" ", ""},
             {"(", ""},  {")", ""},  {"_", ""},  {":", ""},  {"\t", ""},
             {"\r", ""}, {"\n", ""}, {"　", ""}, {"ー", ""}, {"ｰ", ""},
             {"−", ""},  {"‐", ""},  {"‑", ""},  {"–", ""},  {"—", ""},
             {"―", ""},  {"－", ""}, {"・", ""}, {"･", ""}});
  int digit_run = 0;
  for (const char c : joined) {
    digit_run = (c >= '0' && c <= '9') ? digit_run + 1 : 0;
    if (digit_run >= 9) {
      return true;
    }
  }
  return false;
}

std::string TypingLogRewriter::JsonEscape(absl::string_view text) {
  std::string out;
  out.reserve(text.size() + 2);
  for (const char c : text) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          absl::StrAppendFormat(&out, "\\u%04x", static_cast<int>(c));
        } else {
          out += c;  // UTF-8 passes through unchanged.
        }
    }
  }
  return out;
}

void TypingLogRewriter::Finish(const ConversionRequest& request,
                               const Segments& segments) {
  if (!MaybeLog(request, segments)) {
    // The converter keeps this text as history segments. Forget what was logged
    // before, so that the text does not come back as context of a later entry.
    logged_text_.clear();
  }
}

bool TypingLogRewriter::MaybeLog(const ConversionRequest& request,
                                 const Segments& segments) {
  if (!IsEnabled() || request.incognito_mode() || IsPasswordField(request) ||
      request.config().history_learning_level() !=
          config::Config::DEFAULT_HISTORY) {
    return false;
  }

  std::string reading, output, segs;
  for (const Segment& segment : segments.conversion_segments()) {
    if (segment.candidates_size() == 0) {
      return false;
    }
    if (segment.segment_type() != Segment::FIXED_VALUE &&
        segment.segment_type() != Segment::SUBMITTED) {
      return false;  // Not a confirmed conversion.
    }
    const converter::Candidate& cand = segment.candidate(0);
    if (cand.attributes & converter::Attribute::NO_HISTORY_LEARNING) {
      return false;
    }
    // A number in one segment can be too short a part of the whole text.
    if (LooksLikeNumber(cand.key) || LooksLikeNumber(cand.value)) {
      return false;
    }
    absl::StrAppend(&reading, cand.key);
    absl::StrAppend(&output, cand.value);
    absl::StrAppend(&segs, segs.empty() ? "" : ",", "[\"",
                    JsonEscape(cand.key), "\",\"", JsonEscape(cand.value),
                    "\"]");
  }
  if (reading.empty() || output.empty() || LooksSensitive(reading) ||
      LooksSensitive(output)) {
    return false;
  }

  // One-character conversions such as "。" get no entry of their own, but may
  // be part of the next context.
  if (Util::CharsLen(reading) >= 2) {
    const std::string time = absl::FormatTime(
        "%Y-%m-%dT%H:%M:%S%Ez", Clock::GetAbslTime(), Clock::GetTimeZone());
    // Queued for the writer thread, which encrypts it and checks again that
    // logging is on.
    if (!writer_->AddEntry(segments.revert_id(), absl::StrCat(
            "{\"t\":\"", time, "\",\"id\":", segments.revert_id(),
            ",\"context\":\"", JsonEscape(GetContext(segments)),
            "\",\"reading\":\"", JsonEscape(reading), "\",\"output\":\"",
            JsonEscape(output), "\",\"segs\":[", segs, "]}"))) {
      return false;
    }
    logged_ids_.push_back(segments.revert_id());
    if (logged_ids_.size() > kMaxLoggedIds) {
      logged_ids_.pop_front();
    }
  }
  logged_text_ =
      LastChars(absl::StrCat(logged_text_, output), kMaxLoggedTextChars);
  return true;
}

// Left context: the text committed just before this conversion. The text that
// the app reports is not used: it may have been typed in incognito mode, pasted
// or written by someone else.
std::string TypingLogRewriter::GetContext(const Segments& segments) const {
  std::string context;
  for (const Segment& segment : segments.history_segments()) {
    // History that the converter rebuilt from the app's text is marked
    // NO_LEARNING; it is not the logger's own entry even if the text matches.
    if (segment.candidates_size() == 0 ||
        (segment.candidate(0).attributes &
         converter::Attribute::NO_HISTORY_LEARNING)) {
      return "";
    }
    absl::StrAppend(&context, segment.candidate(0).value);
  }
  if (!absl::EndsWith(logged_text_, context)) {
    return "";  // Includes text that was not allowed in the log.
  }
  // Check the text before cutting it too: the cut can split a number so that
  // the rest no longer looks like one.
  const std::string tail = LastChars(context, kMaxContextChars);
  return LooksSensitive(context) || LooksSensitive(tail) ? "" : tail;
}

void TypingLogRewriter::Revert(const Segments& segments) {
  LogRevert(segments.revert_id());
}

void TypingLogRewriter::NotifyUndone(const Segments& segments) {
  LogRevert(segments.revert_id());
}

void TypingLogRewriter::LogRevert(uint64_t revert_id) {
  // The undone text must not come back as context.
  logged_text_.clear();
  const auto it =
      std::find(logged_ids_.begin(), logged_ids_.end(), revert_id);
  if (it == logged_ids_.end()) {
    // Never logged (for example typed in incognito mode, a password field or
    // with the log off), or its revert record is already written.
    return;
  }
  // The training script drops entries whose id was reverted. The record holds
  // the id only. The writer writes it only if it wrote the entry, and checks
  // that logging is on.
  writer_->AddRevert(revert_id);
  logged_ids_.erase(it);
}

void TypingLogRewriter::Clear() {
  logged_text_.clear();
  logged_ids_.clear();
  writer_->Clear();
}

}  // namespace mozc
