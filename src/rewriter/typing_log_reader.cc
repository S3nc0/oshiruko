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


#include "rewriter/typing_log_reader.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/functional/function_ref.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_key_store.h"

namespace mozc {
namespace typing_log {
namespace {

// Warnings printed per file; the rest are only counted.
constexpr size_t kMaxBreaksShown = 20;

constexpr absl::string_view kUsage =
    "usage: typing_log_reader [--keychain FILE] [--with-source] LOG_FILE...\n";

// Reads a whole file. False if it cannot be read.
bool ReadWholeFile(const std::string& path, std::string* content) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  in.seekg(0, std::ios::end);
  const std::streamoff size = in.tellg();
  if (size < 0) {
    return false;
  }
  in.seekg(0, std::ios::beg);
  // One buffer of the right size, so that no second copy is left behind.
  content->assign(static_cast<size_t>(size), '\0');
  in.read(content->data(), size);
  return static_cast<std::streamoff>(in.gcount()) == size;
}

}  // namespace

LogReader::~LogReader() {
  for (auto& [key_id, key] : keys_) {
    if (key.has_value()) {
      Wipe(&*key);
    }
  }
}

const std::string* LogReader::KeyFor(const std::string& key_id) {
  auto it = keys_.find(key_id);
  if (it == keys_.end()) {
    std::string key;
    std::optional<std::string> found;
    if (store_ != nullptr &&
        store_->Read(key_id, &key) == KeyStore::Result::kOk &&
        KeyId(key) == key_id) {
      found = std::move(key);
    }
    Wipe(&key);
    it = keys_.emplace(key_id, std::move(found)).first;
  }
  return it->second.has_value() ? &*it->second : nullptr;
}

void LogReader::Read(
    absl::string_view content,
    absl::FunctionRef<void(size_t, absl::string_view)> emit) {
  breaks_.clear();
  struct Sequence {
    uint64_t next = 1;
    absl::flat_hash_set<uint64_t> seen;
  };
  absl::flat_hash_map<std::string, Sequence> sequences;
  size_t line_no = 0;
  for (absl::string_view line : absl::StrSplit(content, '\n')) {
    ++line_no;
    absl::ConsumeSuffix(&line, "\r");
    if (line.empty()) {
      continue;
    }
    Record record;
    if (!ParseRecord(line, &record)) {
      if (LooksLikeRecord(line)) {
        // A record with a number the writer never makes: changed by hand.
        ++counts_.damaged;
        continue;
      }
      emit(line_no, line);
      ++counts_.plain;
      continue;
    }
    const std::string* key = KeyFor(record.key_id);
    if (key == nullptr) {
      ++counts_.no_key[record.key_id];
      continue;
    }
    std::string plain;
    if (DecryptRecord(*key, record, &plain) != DecryptResult::kOk) {
      ++counts_.damaged;
      continue;
    }
    // The number is covered by the tag, so only now can it be trusted.
    Sequence& seq = sequences[record.key_id];
    if (!seq.seen.insert(record.seq).second) {
      breaks_.push_back({SequenceBreak::kRepeated, line_no, record.key_id,
                         seq.next, record.seq});
      ++counts_.repeated;
      Wipe(&plain);
      continue;
    }
    if (record.seq > seq.next) {
      breaks_.push_back({SequenceBreak::kMissing, line_no, record.key_id,
                         seq.next, record.seq});
    } else if (record.seq < seq.next) {
      breaks_.push_back({SequenceBreak::kOutOfOrder, line_no, record.key_id,
                         seq.next, record.seq});
    }
    if (record.seq >= seq.next) {
      seq.next = record.seq + 1;
    }
    emit(line_no, plain);
    Wipe(&plain);
    ++counts_.decrypted;
  }
}

void LogReader::Read(absl::string_view content, std::string* out) {
  Read(content, [out](size_t, absl::string_view text) {
    absl::StrAppend(out, text, "\n");
  });
}

int ReaderMain(
    const std::vector<std::string>& args,
    const std::function<std::unique_ptr<KeyStore>(const std::string&)>&
        make_store,
    std::ostream& out, std::ostream& err) {
  std::string keychain;
  bool with_source = false;
  std::vector<std::string> files;
  for (size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "--keychain" && i + 1 < args.size()) {
      keychain = args[++i];
    } else if (args[i] == "--with-source") {
      with_source = true;
    } else if (args[i] == "-h" || args[i] == "--help" ||
               absl::StartsWith(args[i], "--")) {
      err << kUsage
          << "Prints the typing log as plain lines on standard output.\n";
      return kReaderUsage;
    } else {
      files.push_back(args[i]);
    }
  }
  if (files.empty()) {
    err << kUsage;
    return kReaderUsage;
  }
  const std::unique_ptr<KeyStore> store = make_store(keychain);
  LogReader reader(store.get());
  int result = kReaderOk;
  size_t breaks = 0;
  for (size_t index = 0; index < files.size(); ++index) {
    const std::string& file = files[index];
    std::string content;
    if (!ReadWholeFile(file, &content)) {
      err << "typing_log_reader: cannot read " << file << "\n";
      result = kReaderError;
      Wipe(&content);
      continue;
    }
    // Written line by line: no second buffer of plain text in this program.
    reader.Read(content, [&](size_t line_no, absl::string_view text) {
      if (with_source) {
        out << index << '\t' << line_no << '\t';
      }
      out << text << '\n';
    });
    out.flush();
    // Plain lines of files written before encryption.
    Wipe(&content);
    for (size_t i = 0; i < reader.breaks().size(); ++i) {
      const LogReader::SequenceBreak& b = reader.breaks()[i];
      ++breaks;
      if (i == kMaxBreaksShown) {
        err << "typing_log_reader: " << file << ": "
            << reader.breaks().size() - kMaxBreaksShown
            << " more places where lines are missing, repeated or moved\n";
        break;
      }
      err << "typing_log_reader: WARNING: " << file << " line " << b.line
          << ", key " << b.key_id << ": ";
      switch (b.kind) {
        case LogReader::SequenceBreak::kMissing:
          err << "lines " << b.expected << " to " << b.found - 1
              << " are missing before this line\n";
          break;
        case LogReader::SequenceBreak::kOutOfOrder:
          err << "line number " << b.found << " comes after " << b.expected - 1
              << ": lines were moved\n";
          break;
        case LogReader::SequenceBreak::kRepeated:
          err << "line number " << b.found
              << " was already read: repeated line left out\n";
          break;
      }
    }
  }
  const LogReader::Counts& counts = reader.counts();
  size_t no_key = 0;
  for (const auto& [key_id, lines] : counts.no_key) {
    err << "typing_log_reader: " << lines << " lines skipped: key " << key_id
        << " is not in the keychain, or reading it was not allowed\n";
    no_key += lines;
  }
  err << "typing_log_reader: " << counts.decrypted << " decrypted, "
      << counts.plain << " plain, " << counts.damaged << " damaged, " << no_key
      << " without a key, " << counts.repeated << " repeated, " << breaks
      << " sequence warnings\n";
  if (result == kReaderOk && no_key > 0) {
    result = kReaderMissingKey;
  }
  return result;
}

}  // namespace typing_log
}  // namespace mozc
