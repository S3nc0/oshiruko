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


// Writes typing log lines, encrypted, on a thread of its own.
//
// The typing path only puts a line in a queue. The writer thread gets the key
// (typing_log_key_store.h), encrypts the line (typing_log_crypto.h) and
// appends one record line to the month's file. Nothing plain is ever written:
// without a key the line is dropped and counted.
//
// The first time a key is used, every log file that still holds plain lines
// (written before encryption) is converted: the whole file is written again,
// encrypted, under a temporary name, then renamed over the old one. Doing it
// again after a crash gives the same lines, never a second copy.
//
// Files: typing-YYYY-MM.jsonl. If that file holds records of another key (the
// old key was deleted or cannot be read any more), lines go to
// typing-YYYY-MM-k<key id>.jsonl instead, so that no file mixes keys. The
// records of one key in one file are numbered 1, 2, 3, ... ("seq").
//
// Waiting: the keychain is asked on the writer thread only, without any lock
// that Clear() takes, so "clear history" never waits for the keychain. The
// destructor waits at most kStopWait for the thread; if the thread is still
// in a keychain call then, the queued lines are wiped and dropped and the
// thread is left to end by itself, writing nothing more.
//
// Memory: queued lines are wiped once written, dropped or cleared, and so are
// the plain lines read while converting and the derived keys. The key itself
// stays in memory while the writer lives and is wiped with it.

#ifndef MOZC_REWRITER_TYPING_LOG_WRITER_H_
#define MOZC_REWRITER_TYPING_LOG_WRITER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "absl/time/time.h"
#include "rewriter/typing_log_key_store.h"

namespace mozc {

class TypingLogWriter {
 public:
  TypingLogWriter(std::string log_dir,
                  std::unique_ptr<typing_log::KeyStore> store);
  TypingLogWriter(const TypingLogWriter&) = delete;
  TypingLogWriter& operator=(const TypingLogWriter&) = delete;
  // Writes what is queued, then stops the thread; waits at most kStopWait.
  ~TypingLogWriter();

  // Whether logging is on: `ENABLED` is a regular file of the user with no
  // second hard link, in a folder of the user that is not a link. Cheap.
  static bool IsEnabled(const std::string& log_dir);

  // Typing path: queue a log entry or a revert record for entry `id`. Never
  // waits for the disk or the keychain. False if the line cannot be written
  // at all (no system crypto or key store) or the queue is full.
  bool AddEntry(uint64_t id, std::string line);
  void AddRevert(uint64_t id);

  // Drops (and wipes) what is queued and deletes every log file. Waits for a
  // file write that is under way, never for the keychain; not for the typing
  // path.
  void Clear();

  // Waits until everything queued so far is handled.
  void Flush();
  // Flush() on every writer of this process.
  static void FlushAllForTesting();

  struct Counts {
    uint64_t written = 0;     // Lines appended.
    uint64_t no_key = 0;      // Dropped: no key available.
    uint64_t not_written = 0;  // Dropped: logging off, file refused or failed.
    uint64_t queue_full = 0;  // Dropped on the typing path.
    uint64_t converted = 0;   // Plain lines encrypted in old files.
    uint64_t stopped = 0;     // Dropped: the writer stopped while waiting.
  };
  Counts counts() const;

  static constexpr size_t kMaxQueue = 1024;
  // How many written entries a revert record can still refer to.
  static constexpr size_t kMaxWrittenIds = 256;
  // How long the destructor waits for the writer thread.
  static constexpr absl::Duration kStopWait = absl::Seconds(1);

 private:
  class Core;
  // Shared with the writer thread, which may outlive this object (see
  // kStopWait).
  std::shared_ptr<Core> core_;
};

}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_WRITER_H_
