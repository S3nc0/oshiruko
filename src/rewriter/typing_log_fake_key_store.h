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

// An in-memory key store for tests. Never touches a keychain.

#ifndef MOZC_REWRITER_TYPING_LOG_FAKE_KEY_STORE_H_
#define MOZC_REWRITER_TYPING_LOG_FAKE_KEY_STORE_H_

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "absl/strings/string_view.h"
#include "absl/synchronization/mutex.h"
#include "absl/synchronization/notification.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_key_store.h"

namespace mozc {
namespace typing_log {

// Shared between the test and the store that the code under test owns.
struct FakeKeys {
  absl::Mutex mutex;
  // Oldest first.
  std::vector<std::pair<std::string, std::string>> items
      ABSL_GUARDED_BY(mutex);
  bool locked ABSL_GUARDED_BY(mutex) = false;
  // Ids whose items exist but may not be read (another program made them).
  absl::flat_hash_set<std::string> denied ABSL_GUARDED_BY(mutex);
  bool fail_add ABSL_GUARDED_BY(mutex) = false;
  bool fail_list ABSL_GUARDED_BY(mutex) = false;
  // If set, IsUnlocked (the first call of every key lookup) waits for it
  // first (a slow or stuck keychain).
  absl::Notification* gate = nullptr;
  int waiting ABSL_GUARDED_BY(mutex) = 0;  // Calls that reached the gate.
  int calls ABSL_GUARDED_BY(mutex) = 0;  // Of any kind.
  int reads ABSL_GUARDED_BY(mutex) = 0;
  int adds ABSL_GUARDED_BY(mutex) = 0;

  std::vector<std::string> Ids() {
    absl::MutexLock lock(mutex);
    std::vector<std::string> ids;
    for (const auto& [id, key] : items) {
      ids.push_back(id);
    }
    return ids;
  }
  std::string KeyOf(absl::string_view id) {
    absl::MutexLock lock(mutex);
    for (const auto& [item_id, key] : items) {
      if (item_id == id) {
        return key;
      }
    }
    return "";
  }
  void Remove(absl::string_view id) {
    absl::MutexLock lock(mutex);
    std::erase_if(items, [id](const auto& item) { return item.first == id; });
  }
  // Adds a key as if another program had made it.
  std::string AddKey(absl::string_view key) {
    absl::MutexLock lock(mutex);
    std::string id = KeyId(key);
    items.emplace_back(id, std::string(key));
    return id;
  }
};

class FakeKeyStore : public KeyStore {
 public:
  explicit FakeKeyStore(std::shared_ptr<FakeKeys> keys)
      : keys_(std::move(keys)) {}

  bool IsUnlocked() override {
    if (keys_->gate != nullptr) {
      {
        absl::MutexLock lock(keys_->mutex);
        ++keys_->waiting;
      }
      keys_->gate->WaitForNotification();
    }
    absl::MutexLock lock(keys_->mutex);
    ++keys_->calls;
    return !keys_->locked;
  }
  Result ListKeyIds(std::vector<std::string>* ids) override {
    absl::MutexLock lock(keys_->mutex);
    ++keys_->calls;
    ids->clear();
    if (keys_->fail_list) {
      return Result::kError;
    }
    for (auto it = keys_->items.rbegin(); it != keys_->items.rend(); ++it) {
      ids->push_back(it->first);
    }
    return Result::kOk;
  }
  Result Contains(absl::string_view key_id) override {
    absl::MutexLock lock(keys_->mutex);
    ++keys_->calls;
    for (const auto& [id, key] : keys_->items) {
      if (id == key_id) {
        return Result::kOk;
      }
    }
    return Result::kNotFound;
  }
  Result Read(absl::string_view key_id, std::string* key) override {
    absl::MutexLock lock(keys_->mutex);
    ++keys_->calls;
    ++keys_->reads;
    for (const auto& [id, stored] : keys_->items) {
      if (id != key_id) {
        continue;
      }
      // A locked keychain answers like a denied read.
      if (keys_->locked || keys_->denied.contains(id)) {
        return Result::kDenied;
      }
      *key = stored;
      return Result::kOk;
    }
    return Result::kNotFound;
  }
  Result Add(absl::string_view key_id, absl::string_view key) override {
    absl::MutexLock lock(keys_->mutex);
    ++keys_->calls;
    if (keys_->locked || keys_->fail_add) {
      return Result::kDenied;
    }
    for (const auto& [id, stored] : keys_->items) {
      if (id == key_id) {
        return Result::kError;
      }
    }
    ++keys_->adds;
    keys_->items.emplace_back(std::string(key_id), std::string(key));
    return Result::kOk;
  }
  bool NewKey(std::string* key) override { return RandomBytes(kKeySize, key); }

 private:
  std::shared_ptr<FakeKeys> keys_;
};

}  // namespace typing_log
}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_FAKE_KEY_STORE_H_
