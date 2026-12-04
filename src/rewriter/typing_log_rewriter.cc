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
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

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

#ifdef _WIN32
#include <fstream>
#else  // _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif  // _WIN32

namespace mozc {
namespace {

constexpr absl::string_view kDirName = "typing_log";
constexpr absl::string_view kEnabledFlag = "ENABLED";
constexpr absl::string_view kFilePrefix = "typing-";
constexpr absl::string_view kFileSuffix = ".jsonl";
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

#ifndef _WIN32
class ScopedFd {
 public:
  explicit ScopedFd(int fd) : fd_(fd) {}
  ScopedFd(const ScopedFd&) = delete;
  ScopedFd& operator=(const ScopedFd&) = delete;
  ~ScopedFd() {
    if (fd_ >= 0) {
      ::close(fd_);
    }
  }
  bool ok() const { return fd_ >= 0; }
  int get() const { return fd_; }

 private:
  const int fd_;
};

// Opens the log folder. Fails if it is a symbolic link, because the target may
// be a shared or synced folder, or if it belongs to another user.
int OpenLogDir(const std::string& log_dir) {
  const int fd =
      ::open(log_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) {
    return -1;
  }
  struct stat st;
  if (::fstat(fd, &st) != 0 || st.st_uid != ::geteuid()) {
    ::close(fd);
    return -1;
  }
  return fd;
}

// Opens the log folder only if logging is on: `ENABLED` must be a regular file
// of the user with no other name (a hard link could point at a file that
// someone else controls). Writing goes through the returned folder, so the
// switch and the log file are checked in the same folder.
int OpenEnabledLogDir(const std::string& log_dir) {
  const int fd = OpenLogDir(log_dir);
  if (fd < 0) {
    return -1;
  }
  struct stat st;
  if (::fstatat(fd, std::string(kEnabledFlag).c_str(), &st,
                AT_SYMLINK_NOFOLLOW) != 0 ||
      !S_ISREG(st.st_mode) || st.st_uid != ::geteuid() || st.st_nlink != 1) {
    ::close(fd);
    return -1;
  }
  return fd;
}
#endif  // !_WIN32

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
    : log_dir_(std::move(log_dir)) {}

bool TypingLogRewriter::IsEnabled() const {
#ifdef _WIN32
  return FileUtil::FileExists(FileUtil::JoinPath(log_dir_, kEnabledFlag)).ok();
#else   // _WIN32
  const ScopedFd dir(OpenEnabledLogDir(log_dir_));
  return dir.ok();
#endif  // _WIN32
}

bool TypingLogRewriter::AppendLine(absl::string_view line) const {
  const std::string name = absl::StrCat(
      kFilePrefix,
      absl::FormatTime("%Y-%m", Clock::GetAbslTime(), Clock::GetTimeZone()),
      kFileSuffix);
  const std::string data = absl::StrCat(line, "\n");
#ifdef _WIN32
  std::ofstream out(FileUtil::JoinPath(log_dir_, name),
                    std::ios::app | std::ios::binary);
  out << data;
  out.close();
  return out.good();
#else   // _WIN32
  // Checks the switch again, through the folder that is written to.
  const ScopedFd dir(OpenEnabledLogDir(log_dir_));
  if (!dir.ok()) {
    return false;
  }
  // Owner-only folder and file, whatever the umask or earlier modes were. The
  // modes are set before any text is written.
  if (::fchmod(dir.get(), 0700) != 0) {
    LOG(WARNING) << "typing log: cannot use the log folder";
    return false;
  }
  // O_NONBLOCK keeps a FIFO with this name from blocking the converter.
  const ScopedFd file(::openat(
      dir.get(), name.c_str(),
      O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
      0600));
  struct stat st;
  if (!file.ok() || ::fstat(file.get(), &st) != 0 || !S_ISREG(st.st_mode) ||
      st.st_uid != ::geteuid() || st.st_nlink != 1 ||
      ::fchmod(file.get(), 0600) != 0) {
    LOG(WARNING) << "typing log: cannot use the log file";
    return false;
  }
  size_t written = 0;
  while (written < data.size()) {
    const ssize_t n =
        ::write(file.get(), data.data() + written, data.size() - written);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      LOG(WARNING) << "typing log: write failed";
      return false;
    }
    written += n;
  }
  return true;
#endif  // _WIN32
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
    if (!AppendLine(absl::StrCat(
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
  // the id only. AppendLine checks that logging is on.
  if (AppendLine(absl::StrCat("{\"revert\":", revert_id, "}"))) {
    logged_ids_.erase(it);
  }
}

bool TypingLogRewriter::IsLogFileName(absl::string_view name) {
  return name.size() > kFilePrefix.size() + kFileSuffix.size() &&
         absl::StartsWith(name, kFilePrefix) &&
         absl::EndsWith(name, kFileSuffix);
}

void TypingLogRewriter::Clear() {
  logged_text_.clear();
  logged_ids_.clear();

#ifdef _WIN32
  // Collect first: removing files while reading a folder can skip entries.
  std::vector<std::filesystem::path> logs;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(log_dir_, ec), end;
       !ec && it != end; it.increment(ec)) {
    if (IsLogFileName(it->path().filename().string()) &&
        it->is_regular_file(ec)) {
      logs.push_back(it->path());
    }
  }
  for (const std::filesystem::path& log : logs) {
    std::error_code remove_error;
    if (!std::filesystem::remove(log, remove_error)) {
      LOG(ERROR) << "typing log: cannot delete a log file: "
                 << remove_error.message();
    }
  }
#else   // _WIN32
  // Same checks as for writing: a linked folder or one of another user is not
  // read, so nothing outside the profile is deleted.
  const int fd = OpenLogDir(log_dir_);
  if (fd < 0) {
    return;
  }
  const int list_fd = ::dup(fd);
  const ScopedFd dir(fd);
  DIR* const list = list_fd < 0 ? nullptr : ::fdopendir(list_fd);
  if (list == nullptr) {
    if (list_fd >= 0) {
      ::close(list_fd);
    }
    LOG(ERROR) << "typing log: cannot read the log folder";
    return;
  }
  // Collect first: removing files while reading a folder can skip entries.
  std::vector<std::string> logs;
  while (const struct dirent* entry = ::readdir(list)) {
    if (IsLogFileName(entry->d_name)) {
      logs.emplace_back(entry->d_name);
    }
  }
  ::closedir(list);
  for (const std::string& name : logs) {
    struct stat st;
    // Only regular files: links and folders with a log name stay.
    if (::fstatat(dir.get(), name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(st.st_mode)) {
      continue;
    }
    if (::unlinkat(dir.get(), name.c_str(), 0) != 0) {
      LOG(ERROR) << "typing log: cannot delete a log file, errno " << errno;
    }
  }
#endif  // _WIN32
}

}  // namespace mozc
