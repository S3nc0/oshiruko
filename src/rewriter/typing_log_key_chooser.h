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

// Which key the typing logger writes with.

#ifndef MOZC_REWRITER_TYPING_LOG_KEY_CHOOSER_H_
#define MOZC_REWRITER_TYPING_LOG_KEY_CHOOSER_H_

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "absl/time/time.h"
#include "rewriter/typing_log_key_store.h"

namespace mozc {
namespace typing_log {

// The store the converter uses: the login Keychain on macOS (without any
// prompt), none elsewhere. Tests replace it with
// SetDefaultKeyStoreFactoryForTesting.
std::unique_ptr<KeyStore> CreateDefaultKeyStore();
// `factory` == nullptr restores the default.
void SetDefaultKeyStoreFactoryForTesting(
    std::function<std::unique_ptr<KeyStore>()> factory);

// Chooses the key the logger writes with. Not thread-safe; the log writer
// calls it from its own thread only.
//
// - Uses the newest stored key this program can read.
// - Makes and stores a new key only if the keychain is unlocked and no stored
//   key exists or none can be read without asking (after an update of an
//   ad-hoc signed app, macOS no longer counts the new program as the one that
//   made the item). Never after any other error.
// - Checks now and then that the key is still stored; if it was deleted, the
//   next call makes a new one.
// - After a failed attempt, waits before trying again.
class KeyChooser {
 public:
  struct Key {
    std::string key;
    std::string id;
  };

  explicit KeyChooser(std::unique_ptr<KeyStore> store);
  KeyChooser(const KeyChooser&) = delete;
  KeyChooser& operator=(const KeyChooser&) = delete;
  // Wipes the key from memory.
  ~KeyChooser();

  // nullptr if no key can be had now.
  const Key* Get(absl::Time now);
  // Forgets (and wipes) the key in memory, so that the next Get reads the
  // store again.
  void Reset();

  KeyStore* store() { return store_.get(); }

  static constexpr absl::Duration kRecheckInterval = absl::Seconds(60);
  static constexpr absl::Duration kRetryInterval = absl::Seconds(10);

 private:
  const Key* Load();
  void Forget();

  std::unique_ptr<KeyStore> store_;
  std::optional<Key> key_;
  absl::Time checked_at_ = absl::InfinitePast();
  absl::Time next_try_ = absl::InfinitePast();
};

}  // namespace typing_log
}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_KEY_CHOOSER_H_
