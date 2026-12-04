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

#include "english/learned_words.h"

#ifndef _WIN32
#include <sys/stat.h>
#include <sys/types.h>
#endif  // _WIN32

#include <cstddef>
#include <string>

#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace english {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

class LearnedWordsTest : public testing::TestWithTempUserProfile {
 protected:
  LearnedWordsTest()
      : path_(FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(),
                                 "words.db")) {}

  const std::string path_;
};

void LearnTimes(LearnedWords& words, absl::string_view word, bool known,
                int times) {
  for (int i = 0; i < times; ++i) {
    words.Learn(word, known);
  }
}

TEST_F(LearnedWordsTest, MostUsedFirst) {
  LearnedWords words(path_);
  words.Learn("there", true);
  LearnTimes(words, "then", true, 2);
  words.Learn("zebra", true);
  EXPECT_THAT(words.Complete("TH"), ElementsAre("then", "there"));
}

TEST_F(LearnedWordsTest, UnknownWordFromTheThirdUse) {
  LearnedWords words(path_);
  LearnTimes(words, "mozzle", false, 2);
  EXPECT_THAT(words.Complete("mo"), IsEmpty());
  // Not even in the file.
  words.SaveAndWait();
  EXPECT_FALSE(FileUtil::FileExists(path_).ok());
  words.Learn("mozzle", false);
  EXPECT_THAT(words.Complete("mo"), ElementsAre("mozzle"));
}

TEST_F(LearnedWordsTest, OnlyWords) {
  LearnedWords words(path_);
  for (const absl::string_view text :
       {"", "a", "two words", "abc1", "-ab", "ab-", "ab'", "a.b", "a\tb",
        "a\nb", "caf\xC3\xA9"}) {
    LearnTimes(words, text, true, 3);
  }
  LearnTimes(words, std::string(65, 'a'), true, 3);
  words.Learn("don't", true);
  words.Learn("well-known", true);
  EXPECT_THAT(words.Complete(""), ElementsAre("don't", "well-known"));
}

TEST_F(LearnedWordsTest, FileIsEncryptedAndReadAgain) {
  {
    LearnedWords words(path_);
    LearnTimes(words, "elephant", true, 3);
    words.Learn("element", true);
    words.SaveAndWait();
  }
  const absl::StatusOr<std::string> data = FileUtil::GetContents(path_);
  ASSERT_TRUE(data.ok());
  EXPECT_FALSE(absl::StrContains(*data, "ele"));

  LearnedWords words(path_);
  EXPECT_THAT(words.Complete("e"), ElementsAre("elephant", "element"));
}

#ifndef _WIN32
// Mode 0600 whatever the umask the test (or the server) runs with, for a new
// file and for an older file that others could read.
TEST_F(LearnedWordsTest, FileIsOwnerOnly) {
  for (const mode_t mask : {mode_t{077}, mode_t{022}, mode_t{0}}) {
    for (const bool old_file : {false, true}) {
      SCOPED_TRACE(absl::StrCat("umask ", absl::Hex(mask), " old file ",
                                old_file));
      (void)FileUtil::Unlink(path_);
      if (old_file) {
        ASSERT_OK(FileUtil::SetContents(path_, std::string(100, 'x')));
        ASSERT_EQ(::chmod(path_.c_str(), 0644), 0);
      }

      const mode_t saved = ::umask(mask);
      {
        LearnedWords words(path_);
        words.Learn("element", true);
        words.SaveAndWait();
      }
      ::umask(saved);

      struct stat st;
      ASSERT_EQ(::stat(path_.c_str(), &st), 0);
      EXPECT_EQ(st.st_mode & 0777, 0600);
      EXPECT_FALSE(FileUtil::FileExists(path_ + ".tmp").ok());
      EXPECT_THAT(LearnedWords(path_).Complete("e"), ElementsAre("element"));
    }
  }
}
#endif  // _WIN32

TEST_F(LearnedWordsTest, BrokenFile) {
  ASSERT_OK(FileUtil::SetContents(path_, std::string(100, 'x')));
  LearnedWords words(path_);
  EXPECT_THAT(words.Complete("e"), IsEmpty());
  words.Learn("element", true);
  words.SaveAndWait();
  EXPECT_THAT(LearnedWords(path_).Complete("e"), ElementsAre("element"));
}

TEST_F(LearnedWordsTest, Clear) {
  LearnedWords words(path_);
  words.Learn("element", true);
  LearnTimes(words, "mozzle", false, 2);
  words.Save();
  words.Clear();
  EXPECT_FALSE(FileUtil::FileExists(path_).ok());
  EXPECT_THAT(words.Complete(""), IsEmpty());
  words.Learn("mozzle", false);
  EXPECT_THAT(words.Complete(""), IsEmpty());
  words.SaveAndWait();
  EXPECT_FALSE(FileUtil::FileExists(path_).ok());

  // Also when nothing was loaded yet.
  words.Learn("element", true);
  words.SaveAndWait();
  ASSERT_TRUE(FileUtil::FileExists(path_).ok());
  LearnedWords(path_).Clear();
  EXPECT_FALSE(FileUtil::FileExists(path_).ok());
}

TEST_F(LearnedWordsTest, SizeLimitKeepsTheMostUsedWords) {
  LearnedWords words(path_);
  LearnTimes(words, "favorite", true, 100);
  for (size_t i = 0; i < 2 * LearnedWords::kMaxWords; ++i) {
    std::string word = "w";
    for (size_t n = i; n > 0; n /= 26) {
      word.push_back(static_cast<char>('a' + n % 26));
    }
    words.Learn(absl::StrCat(word, "x"), true);
  }
  EXPECT_LE(words.Complete("").size(), LearnedWords::kMaxWords);
  EXPECT_THAT(words.Complete("fav"), ElementsAre("favorite"));
}

}  // namespace
}  // namespace english
}  // namespace mozc
