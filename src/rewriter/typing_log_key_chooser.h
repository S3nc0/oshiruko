// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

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
