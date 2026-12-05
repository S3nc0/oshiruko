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


// Reads typing log files back as plain lines, for the training scripts.
//
// typing_log_reader [--keychain FILE] [--with-source] LOG_FILE...
//
// Prints the plain lines to standard output only; nothing is written to disk.
// Keys come from the login Keychain, and macOS may ask the user to allow this
// program to read them. Each key is read at most once per run, however many
// files use it, so one run over all files asks at most once per key.
//
// With --with-source every line is printed as
//   <file index>\t<line number>\t<text>
// (file index from 0 in the order given, line number from 1 in that file), so
// that one run can serve many files.
//
// Sequence numbers: within one file the records of one key are numbered 1, 2,
// 3, ... The reader warns (standard error, exit code unchanged) when numbers
// are missing or out of order, and leaves out a record whose number it has
// already seen in that file (a repeated line). Lines removed from the end of
// a file cannot be noticed.

#ifndef MOZC_REWRITER_TYPING_LOG_READER_H_
#define MOZC_REWRITER_TYPING_LOG_READER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "absl/functional/function_ref.h"
#include "absl/strings/string_view.h"
#include "rewriter/typing_log_key_store.h"

namespace mozc {
namespace typing_log {

class LogReader {
 public:
  struct Counts {
    size_t decrypted = 0;
    size_t plain = 0;    // Lines written before encryption, passed through.
    // Records whose tag does not match, or whose "seq" is out of range:
    // left out.
    size_t damaged = 0;
    size_t repeated = 0;  // Records whose number was seen before: left out.
    // Records whose key is not in the store or may not be read: left out.
    std::map<std::string, size_t> no_key;
  };

  // A place where the numbers of one key in one file do not run on.
  struct SequenceBreak {
    enum Kind {
      kMissing,     // Numbers skipped: lines removed before this one.
      kOutOfOrder,  // A number lower than one already seen: lines moved.
      kRepeated,    // A number already seen: a line repeated (left out).
    };
    Kind kind;
    size_t line = 0;  // Line number in the file, from 1.
    std::string key_id;
    uint64_t expected = 0;
    uint64_t found = 0;
  };

  // Keys are read from `store` once per key id.
  explicit LogReader(KeyStore* store) : store_(store) {}
  LogReader(const LogReader&) = delete;
  LogReader& operator=(const LogReader&) = delete;
  // Wipes the keys.
  ~LogReader();

  // Reads one whole file. Calls `emit` with the line number (from 1) and the
  // plain text of every line, in order: records decrypted, other lines as
  // they are. The decrypted text is wiped after `emit` returns.
  void Read(absl::string_view content,
                absl::FunctionRef<void(size_t, absl::string_view)> emit);
  // Same, appending the lines to `out`.
  void Read(absl::string_view content, std::string* out);

  const Counts& counts() const { return counts_; }
  // The sequence breaks of the last Read.
  const std::vector<SequenceBreak>& breaks() const { return breaks_; }

 private:
  const std::string* KeyFor(const std::string& key_id);

  KeyStore* const store_;
  std::map<std::string, std::optional<std::string>> keys_;
  Counts counts_;
  std::vector<SequenceBreak> breaks_;
};

// Exit codes of the tool.
inline constexpr int kReaderOk = 0;
inline constexpr int kReaderError = 1;  // A file could not be read.
inline constexpr int kReaderUsage = 2;
inline constexpr int kReaderMissingKey = 3;  // Some lines had no usable key.

// The tool. `make_store` gets the --keychain path ("" for the login
// keychain).
int ReaderMain(
    const std::vector<std::string>& args,
    const std::function<std::unique_ptr<KeyStore>(const std::string&)>&
        make_store,
    std::ostream& out, std::ostream& err);

}  // namespace typing_log
}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_READER_H_
