// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "english/english_engine_loader.h"

#include <string>

#include "base/file/temp_dir.h"
#include "base/file_util.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace english {
namespace {

using ::testing::IsEmpty;
using ::testing::SizeIs;

class EnglishEngineLoaderTest : public ::testing::Test {
 protected:
  EnglishEngineLoaderTest()
      : directory_(testing::MakeTempDirectoryOrDie()),
        dictionary_(FileUtil::JoinPath(directory_.path(), "words.txt")),
        personal_(FileUtil::JoinPath(directory_.path(), "personal.txt")) {}

  TempDirectory directory_;
  const std::string dictionary_;
  const std::string personal_;
};

TEST_F(EnglishEngineLoaderTest, NothingIsLoadedBeforeStart) {
  ASSERT_OK(FileUtil::SetContents(dictionary_, "the 10\n"));
  EnglishEngineLoader loader(dictionary_, personal_);
  EXPECT_EQ(loader.engine(), nullptr);
}

TEST_F(EnglishEngineLoaderTest, MissingFiles) {
  EnglishEngineLoader loader(dictionary_, personal_);
  loader.Start();
  loader.WaitForTesting();
  ASSERT_NE(loader.engine(), nullptr);
  EXPECT_THAT(loader.engine()->Suggest("th"), IsEmpty());
}

TEST_F(EnglishEngineLoaderTest, ReloadsChangedPersonalList) {
  ASSERT_OK(FileUtil::SetContents(dictionary_, "\xEF\xBB\xBFthe 10\n"));
  EnglishEngineLoader loader(dictionary_, personal_);
  loader.Start();
  loader.WaitForTesting();
  const EnglishEngine* first = loader.engine();
  ASSERT_NE(first, nullptr);
  EXPECT_THAT(first->Suggest("th"), SizeIs(1));

  // No change, no new engine.
  loader.Start();
  loader.WaitForTesting();
  EXPECT_EQ(loader.engine(), first);

  ASSERT_OK(FileUtil::SetContents(personal_, "Thoth\n"));
  loader.Start();
  loader.WaitForTesting();
  ASSERT_NE(loader.engine(), nullptr);
  EXPECT_THAT(loader.engine()->Suggest("th"), SizeIs(2));

  ASSERT_OK(FileUtil::Unlink(personal_));
  loader.Start();
  loader.WaitForTesting();
  EXPECT_THAT(loader.engine()->Suggest("th"), SizeIs(1));
}

TEST_F(EnglishEngineLoaderTest, TooLargePersonalListIsIgnored) {
  ASSERT_OK(FileUtil::SetContents(dictionary_, "the 10\n"));
  std::string personal = "Thoth\n";
  personal.resize(EnglishEngineLoader::kMaxPersonalBytes, '\n');
  ASSERT_OK(FileUtil::SetContents(personal_, personal));
  {
    EnglishEngineLoader loader(dictionary_, personal_);
    loader.Start();
    loader.WaitForTesting();
    ASSERT_NE(loader.engine(), nullptr);
    EXPECT_THAT(loader.engine()->Suggest("th"), SizeIs(2));
  }

  personal.push_back('\n');
  ASSERT_OK(FileUtil::SetContents(personal_, personal));
  EnglishEngineLoader loader(dictionary_, personal_);
  loader.Start();
  loader.WaitForTesting();
  ASSERT_NE(loader.engine(), nullptr);
  EXPECT_THAT(loader.engine()->Suggest("th"), SizeIs(1));
}

TEST_F(EnglishEngineLoaderTest, DestructionWaitsForTheThread) {
  ASSERT_OK(FileUtil::SetContents(dictionary_, "the 10\n"));
  EnglishEngineLoader loader(dictionary_, personal_);
  loader.Start();
}

}  // namespace
}  // namespace english
}  // namespace mozc
