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

#include "rewriter/typing_log_key_chooser.h"

#include <memory>
#include <string>
#include <vector>

#include "absl/time/time.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_fake_key_store.h"
#include "rewriter/typing_log_key_store.h"
#include "testing/gunit.h"

namespace mozc {
namespace typing_log {
namespace {

class KeyChooserTest : public ::testing::Test {
 protected:
  KeyChooserTest()
      : keys_(std::make_shared<FakeKeys>()),
        chooser_(std::make_unique<FakeKeyStore>(keys_)),
        now_(absl::FromUnixSeconds(1800000000)) {}

  const KeyChooser::Key* Get() { return chooser_.Get(now_); }

  std::shared_ptr<FakeKeys> keys_;
  KeyChooser chooser_;
  absl::Time now_;
};

TEST_F(KeyChooserTest, MakesAKeyOnFirstUse) {
  const KeyChooser::Key* key = Get();
  ASSERT_NE(key, nullptr);
  EXPECT_EQ(key->key.size(), kKeySize);
  EXPECT_EQ(key->id, KeyId(key->key));
  EXPECT_EQ(keys_->Ids(), std::vector<std::string>{key->id});
  EXPECT_EQ(keys_->KeyOf(key->id), key->key);
  // Kept: no second key.
  now_ += absl::Hours(1);
  EXPECT_EQ(Get()->id, keys_->Ids()[0]);
  EXPECT_EQ(keys_->Ids().size(), 1);
}

TEST_F(KeyChooserTest, UsesTheStoredKey) {
  const std::string id = keys_->AddKey(std::string(32, 'a'));
  ASSERT_NE(Get(), nullptr);
  EXPECT_EQ(Get()->id, id);
  EXPECT_EQ(keys_->Ids().size(), 1);
}

TEST_F(KeyChooserTest, UsesTheNewestReadableKey) {
  const std::string old_id = keys_->AddKey(std::string(32, 'a'));
  const std::string new_id = keys_->AddKey(std::string(32, 'b'));
  EXPECT_EQ(Get()->id, new_id);

  KeyChooser other(std::make_unique<FakeKeyStore>(keys_));
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->denied.insert(new_id);
  }
  EXPECT_EQ(other.Get(now_)->id, old_id);
}

// After an update of the ad-hoc signed app, macOS no longer counts the
// converter as the program that made the item: reading it would need the
// user's OK. The converter makes a new key instead of asking.
TEST_F(KeyChooserTest, MakesANewKeyWhenTheOldOneMayNotBeRead) {
  const std::string old_id = keys_->AddKey(std::string(32, 'a'));
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->denied.insert(old_id);
  }
  const KeyChooser::Key* key = Get();
  ASSERT_NE(key, nullptr);
  EXPECT_NE(key->id, old_id);
  // The old item stays, for the reader tool.
  EXPECT_EQ(keys_->Ids(), (std::vector<std::string>{old_id, key->id}));
}

TEST_F(KeyChooserTest, NothingWhileLocked) {
  const std::string id = keys_->AddKey(std::string(32, 'a'));
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->locked = true;
  }
  EXPECT_EQ(Get(), nullptr);
  EXPECT_EQ(keys_->Ids().size(), 1);  // No new key either.
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->locked = false;
  }
  // Waits before trying again.
  EXPECT_EQ(Get(), nullptr);
  now_ += KeyChooser::kRetryInterval;
  ASSERT_NE(Get(), nullptr);
  EXPECT_EQ(Get()->id, id);
}

TEST_F(KeyChooserTest, NoNewKeyAfterOtherErrors) {
  keys_->AddKey(std::string(32, 'a'));
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->fail_list = true;
  }
  EXPECT_EQ(Get(), nullptr);
  EXPECT_EQ(keys_->Ids().size(), 1);
}

TEST_F(KeyChooserTest, NothingIfAddingFails) {
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->fail_add = true;
  }
  EXPECT_EQ(Get(), nullptr);
  EXPECT_TRUE(keys_->Ids().empty());
}

TEST_F(KeyChooserTest, MakesANewKeyWhenTheItemIsDeleted) {
  const std::string first = Get()->id;
  keys_->Remove(first);
  // Still used until the next check.
  now_ += KeyChooser::kRecheckInterval - absl::Seconds(1);
  EXPECT_EQ(Get()->id, first);
  now_ += absl::Seconds(1);
  const KeyChooser::Key* key = Get();
  ASSERT_NE(key, nullptr);
  EXPECT_NE(key->id, first);
  EXPECT_EQ(keys_->Ids(), std::vector<std::string>{key->id});
}

TEST_F(KeyChooserTest, KeepsTheKeyWhileLocked) {
  const std::string first = Get()->id;
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->locked = true;
  }
  now_ += KeyChooser::kRecheckInterval;
  ASSERT_NE(Get(), nullptr);
  EXPECT_EQ(Get()->id, first);
}

TEST_F(KeyChooserTest, NoStoreNoKey) {
  KeyChooser none(nullptr);
  EXPECT_EQ(none.Get(now_), nullptr);
}

}  // namespace
}  // namespace typing_log
}  // namespace mozc
