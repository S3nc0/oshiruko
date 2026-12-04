// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests for WordRegisterDialog tool-launch error handling using a fake client
// and a temporary profile (only made-up entries are used).

#include <sys/stat.h>

#include <QApplication>
#include <QCoreApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFont>
#include <QLineEdit>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QTimer>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "client/client.h"
#include "client/client_interface.h"
#include "client/client_mock.h"
#include "dictionary/user_dictionary_storage.h"
#include "gui/base/ui_language_check.h"
#include "gui/base/util.h"
#include "gui/word_register_dialog/word_register_dialog.h"
#include "protocol/user_dictionary_storage.pb.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

void InitWordRegisterDialogResources() {
  Q_INIT_RESOURCE(qrc_word_register_dialog);
}

namespace mozc {
namespace gui {
namespace {

struct FakeServer {
  bool launch_tool_result = true;
  // Runs while the tool is launched, when the dialog has let go of the
  // dictionary: another window can take it then.
  std::function<void()> on_launch_tool;
  int launch_tool_count = 0;
  std::string last_tool_mode;
};

class FakeClient : public client::ClientMock {
 public:
  explicit FakeClient(FakeServer* server) : server_(server) {}
  bool PingServer() const override { return false; }
  bool LaunchTool(absl::string_view mode, absl::string_view) override {
    ++server_->launch_tool_count;
    server_->last_tool_mode = std::string(mode);
    if (server_->on_launch_tool) {
      server_->on_launch_tool();
    }
    return server_->launch_tool_result;
  }

 private:
  FakeServer* server_;
};

class FakeClientFactory : public client::ClientFactoryInterface {
 public:
  explicit FakeClientFactory(FakeServer* server) : server_(server) {}
  std::unique_ptr<client::ClientInterface> NewClient() override {
    return std::make_unique<FakeClient>(server_);
  }

 private:
  FakeServer* server_;
};

int g_argc = 1;
char g_arg0[] = "word_register_dialog_test";
char* g_argv[] = {g_arg0, nullptr};

class QtEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    if (getenv("QT_QPA_PLATFORM") == nullptr) {
      setenv("QT_QPA_PLATFORM", "offscreen", 1);
    }
    InitWordRegisterDialogResources();
    app_ = GuiUtil::InitQt(g_argc, g_argv);
  }
  void TearDown() override { app_.reset(); }

 private:
  std::unique_ptr<QApplication> app_;
};

[[maybe_unused]] ::testing::Environment* const kQtEnvironment =
    ::testing::AddGlobalTestEnvironment(new QtEnvironment);

class WordRegisterDialogTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    TestWithTempUserProfile::SetUp();
    factory_ = std::make_unique<FakeClientFactory>(&server_);
    client::ClientFactory::SetClientFactory(factory_.get());
  }
  void TearDown() override {
    client::ClientFactory::SetClientFactory(nullptr);
    TestWithTempUserProfile::TearDown();
  }

  FakeServer server_;
  std::unique_ptr<FakeClientFactory> factory_;
};

// BUG-15: When LaunchTool("dictionary_tool", "") fails, WordRegisterDialog must
// report an error, stay open (preserving typed fields), and keep storage locked
// so saving still works.
TEST_F(WordRegisterDialogTest, LaunchDictionaryToolFailureShowsWarningAndStaysOpen) {
  server_.launch_tool_result = false;
  WordRegisterDialog dialog;
  ASSERT_TRUE(dialog.IsAvailable());
  dialog.show();
  QCoreApplication::processEvents();

  auto* word = dialog.findChild<QLineEdit*>("WordlineEdit");
  auto* reading = dialog.findChild<QLineEdit*>("ReadinglineEdit");
  auto* launch_btn =
      dialog.findChild<QPushButton*>("LaunchDictionaryToolpushButton");
  auto* buttons =
      dialog.findChild<QDialogButtonBox*>("WordRegisterDialogbuttonBox");
  ASSERT_NE(word, nullptr);
  ASSERT_NE(reading, nullptr);
  ASSERT_NE(launch_btn, nullptr);
  ASSERT_NE(buttons, nullptr);

  word->setText(QStringLiteral("試験語"));
  reading->setText(QStringLiteral("しけんご"));

  int warnings = 0;
  QTimer::singleShot(0, [&]() {
    if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
      ++warnings;
      box->accept();
    }
  });
  launch_btn->click();
  QCoreApplication::processEvents();

  EXPECT_EQ(server_.launch_tool_count, 1);
  EXPECT_EQ(server_.last_tool_mode, "dictionary_tool");
  EXPECT_EQ(warnings, 1) << "Expected warning dialog when dictionary_tool fails";
  EXPECT_TRUE(dialog.isVisible())
      << "Dialog should stay open when dictionary_tool fails to launch";
  EXPECT_EQ(word->text(), QStringLiteral("試験語"));
  EXPECT_EQ(reading->text(), QStringLiteral("しけんご"));

  // Saving the made-up entry should still succeed (lock was re-acquired).
  buttons->button(QDialogButtonBox::Ok)->click();
  QCoreApplication::processEvents();

  UserDictionaryStorage verify_storage;
  ASSERT_TRUE(verify_storage.Load().ok());
  ASSERT_GE(verify_storage.dictionaries_size(), 1);
  ASSERT_EQ(verify_storage.dictionaries(0).entries_size(), 1);
  EXPECT_EQ(verify_storage.dictionaries(0).entries(0).key(), "しけんご");
  EXPECT_EQ(verify_storage.dictionaries(0).entries(0).value(), "試験語");
}

// The tool cannot be opened and, meanwhile, another window has taken the
// user dictionary. The typed word stays in the open dialog, the message says
// it is not saved yet, OK keeps it while the other window holds the
// dictionary, and OK saves it once that window has let go.
TEST_F(WordRegisterDialogTest, WordIsKeptWhenTheDictionaryCannotBeTakenBack) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    UserDictionaryStorage other_window;
    server_.launch_tool_result = false;
    server_.on_launch_tool = [&] { ASSERT_TRUE(other_window.Lock()); };
    auto dialog_owner = std::make_unique<WordRegisterDialog>();
    WordRegisterDialog& dialog = *dialog_owner;
    ASSERT_TRUE(dialog.IsAvailable());
    dialog.show();
    QCoreApplication::processEvents();

    auto* word = dialog.findChild<QLineEdit*>("WordlineEdit");
    auto* reading = dialog.findChild<QLineEdit*>("ReadinglineEdit");
    auto* launch_btn =
        dialog.findChild<QPushButton*>("LaunchDictionaryToolpushButton");
    auto* buttons =
        dialog.findChild<QDialogButtonBox*>("WordRegisterDialogbuttonBox");
    ASSERT_NE(word, nullptr);
    ASSERT_NE(reading, nullptr);
    ASSERT_NE(launch_btn, nullptr);
    ASSERT_NE(buttons, nullptr);
    word->setText(QStringLiteral("仮登録語"));
    reading->setText(QStringLiteral("かりとうろくご"));

    // Answers the next message box and keeps its text.
    QStringList messages;
    const auto answer_next_message = [&] {
      QTimer::singleShot(0, [&] {
        if (auto* box =
                qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
          messages << box->text();
          box->accept();
        }
      });
    };
    const QString not_saved = ui.japanese()
                                  ? QStringLiteral("単語はまだ登録されていません")
                                  : QStringLiteral("The word is not saved yet");

    answer_next_message();
    launch_btn->click();
    QCoreApplication::processEvents();
    ASSERT_EQ(1, messages.size());
    EXPECT_TRUE(messages[0].contains(not_saved)) << messages[0].toStdString();
    EXPECT_TRUE(dialog.isVisible());
    EXPECT_EQ(QStringLiteral("仮登録語"), word->text());
    EXPECT_EQ(QStringLiteral("かりとうろくご"), reading->text());

    // OK while the other window still holds the dictionary.
    answer_next_message();
    buttons->button(QDialogButtonBox::Ok)->click();
    QCoreApplication::processEvents();
    ASSERT_EQ(2, messages.size());
    EXPECT_TRUE(messages[1].contains(not_saved)) << messages[1].toStdString();
    EXPECT_TRUE(dialog.isVisible());
    EXPECT_EQ(QStringLiteral("仮登録語"), word->text());
    {
      // Nothing on disk yet, or the file without the word.
      UserDictionaryStorage on_disk;
      on_disk.Load().IgnoreError();
      for (const auto& dictionary : on_disk.GetProto().dictionaries()) {
        EXPECT_EQ(0, dictionary.entries_size());
      }
    }

    // The other window lets go: OK saves the word and closes the dialog.
    ASSERT_TRUE(other_window.UnLock());
    answer_next_message();
    buttons->button(QDialogButtonBox::Ok)->click();
    QCoreApplication::processEvents();
    EXPECT_EQ(2, messages.size()) << messages.last().toStdString();
    EXPECT_FALSE(dialog.isVisible());
    UserDictionaryStorage on_disk;
    ASSERT_TRUE(on_disk.Load().ok());
    ASSERT_GE(on_disk.dictionaries_size(), 1);
    ASSERT_EQ(1, on_disk.dictionaries(0).entries_size());
    EXPECT_EQ("かりとうろくご", on_disk.dictionaries(0).entries(0).key());
    EXPECT_EQ("仮登録語", on_disk.dictionaries(0).entries(0).value());

    // The next language starts from an empty dictionary again (the dialog
    // holds the dictionary until it goes).
    dialog_owner.reset();
    UserDictionaryStorage cleanup;
    ASSERT_TRUE(cleanup.Load().ok());
    ASSERT_TRUE(cleanup.Lock());
    cleanup.GetProto().mutable_dictionaries(0)->clear_entries();
    ASSERT_TRUE(cleanup.Save().ok());
    server_.on_launch_tool = nullptr;
  }
}

// Made-up dictionaries for the reload tests: DictA holds 甲, DictB holds 乙.
void SaveTwoDictionaries() {
  UserDictionaryStorage storage;
  storage.Load().IgnoreError();
  ASSERT_TRUE(storage.Lock());
  ASSERT_TRUE(storage.CreateDictionary("DictA").ok());
  ASSERT_TRUE(storage.CreateDictionary("DictB").ok());
  const char* const values[] = {"甲", "乙"};
  for (int i = 0; i < 2; ++i) {
    auto* entry = storage.GetProto().mutable_dictionaries(i)->add_entries();
    entry->set_key("こう");
    entry->set_value(values[i]);
    entry->set_pos(user_dictionary::UserDictionary::NOUN);
  }
  ASSERT_TRUE(storage.Save().ok());
  ASSERT_TRUE(storage.UnLock());
}

// "DictA:甲,|DictB:乙,|": every dictionary and entry on disk, in order.
std::string DictionariesOnDisk() {
  UserDictionaryStorage storage;
  if (!storage.Load().ok()) {
    return "(unreadable)";
  }
  std::string all;
  for (const auto& dictionary : storage.GetProto().dictionaries()) {
    all += dictionary.name() + ":";
    for (const auto& entry : dictionary.entries()) {
      all += entry.value() + ",";
    }
    all += "|";
  }
  return all;
}

std::string ReadFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

void WriteFile(const std::string& path, const std::string& data) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(data.data(), data.size());
}

// Another window changes the dictionaries while the dialog has let go (the
// tool could not be opened).
class WordRegisterReloadTest : public WordRegisterDialogTest {
 protected:
  // Opens the dialog, chooses `chosen` (nullptr: keeps the default) and types
  // the word.
  void Open(const char* chosen) {
    dialog_ = std::make_unique<WordRegisterDialog>();
    ASSERT_TRUE(dialog_->IsAvailable());
    dialog_->show();
    QCoreApplication::processEvents();
    word_ = dialog_->findChild<QLineEdit*>("WordlineEdit");
    reading_ = dialog_->findChild<QLineEdit*>("ReadinglineEdit");
    launch_ = dialog_->findChild<QPushButton*>("LaunchDictionaryToolpushButton");
    buttons_ = dialog_->findChild<QDialogButtonBox*>("WordRegisterDialogbuttonBox");
    combo_ = dialog_->findChild<QComboBox*>("DictionarycomboBox");
    ASSERT_NE(word_, nullptr);
    ASSERT_NE(reading_, nullptr);
    ASSERT_NE(launch_, nullptr);
    ASSERT_NE(buttons_, nullptr);
    ASSERT_NE(combo_, nullptr);
    if (chosen != nullptr) {
      combo_->setCurrentIndex(combo_->findText(QString::fromUtf8(chosen)));
      ASSERT_EQ(QString::fromUtf8(chosen), combo_->currentText());
    }
    word_->setText(QStringLiteral("仮登録語"));
    reading_->setText(QStringLiteral("かりとうろくご"));
  }

  // Clicks and answers the message box it opens, if any.
  void Click(QAbstractButton* button) {
    QTimer::singleShot(0, [this] {
      if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
        messages_ << box->text();
        box->accept();
      }
    });
    button->click();
    QCoreApplication::processEvents();
  }
  void ClickOk() { Click(buttons_->button(QDialogButtonBox::Ok)); }

  void ExpectWordKept() {
    EXPECT_TRUE(dialog_->isVisible());
    EXPECT_EQ(QStringLiteral("仮登録語"), word_->text());
    EXPECT_EQ(QStringLiteral("かりとうろくご"), reading_->text());
  }

  QStringList Items() const {
    QStringList items;
    for (int i = 0; i < combo_->count(); ++i) {
      items << combo_->itemText(i);
    }
    return items;
  }

  std::unique_ptr<WordRegisterDialog> dialog_;
  QLineEdit* word_ = nullptr;
  QLineEdit* reading_ = nullptr;
  QPushButton* launch_ = nullptr;
  QDialogButtonBox* buttons_ = nullptr;
  QComboBox* combo_ = nullptr;
  QStringList messages_;
};

// The other window deletes DictA; DictB, the chosen one, moves to the top.
// The word still goes into DictB, by name.
TEST_F(WordRegisterReloadTest, ChosenDictionaryIsKeptByName) {
  SaveTwoDictionaries();
  server_.launch_tool_result = false;
  server_.on_launch_tool = [] {
    UserDictionaryStorage other;
    ASSERT_TRUE(other.Load().ok());
    ASSERT_TRUE(other.Lock());
    other.GetProto().mutable_dictionaries()->DeleteSubrange(0, 1);
    ASSERT_TRUE(other.Save().ok());
    ASSERT_TRUE(other.UnLock());
  };
  Open("DictB");
  Click(launch_);
  ASSERT_EQ(1, messages_.size());
  ExpectWordKept();
  EXPECT_EQ(QStringList{QStringLiteral("DictB")}, Items());
  EXPECT_EQ(QStringLiteral("DictB"), combo_->currentText());

  ClickOk();
  EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictB:乙,仮登録語,|", DictionariesOnDisk());
}

// The other window deletes DictB, the chosen one, while it still holds the
// dictionary when the tool fails. OK says so and keeps the dialog open with
// the new list; OK again saves into the dictionary chosen then.
TEST_F(WordRegisterReloadTest, DeletedDictionaryKeepsTheDialogOpen) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    SaveTwoDictionaries();
    UserDictionaryStorage other;
    server_.launch_tool_result = false;
    server_.on_launch_tool = [&] { ASSERT_TRUE(other.Lock()); };
    Open("DictB");
    Click(launch_);
    ASSERT_EQ(1, messages_.size());
    ExpectWordKept();

    // While the dialog waits, the other window deletes DictB and lets go.
    ASSERT_TRUE(other.Load().ok());
    other.GetProto().mutable_dictionaries()->DeleteSubrange(1, 1);
    ASSERT_TRUE(other.Save().ok());
    ASSERT_TRUE(other.UnLock());

    ClickOk();
    ASSERT_EQ(2, messages_.size());
    const QString gone = ui.japanese()
                             ? QStringLiteral("辞書「DictB」は別のウィンドウで削除")
                             : QStringLiteral("The dictionary \"DictB\" was deleted");
    EXPECT_TRUE(messages_[1].contains(gone)) << messages_[1].toStdString();
    ExpectWordKept();
    EXPECT_EQ(QStringList{QStringLiteral("DictA")}, Items());
    EXPECT_EQ("DictA:甲,|", DictionariesOnDisk());
    // Nothing is chosen for the owner: OK stays off until a dictionary is.
    EXPECT_EQ(-1, combo_->currentIndex());
    EXPECT_FALSE(buttons_->button(QDialogButtonBox::Ok)->isEnabled());
    ClickOk();
    EXPECT_EQ(2, messages_.size());
    ExpectWordKept();
    EXPECT_EQ("DictA:甲,|", DictionariesOnDisk());

    combo_->setCurrentIndex(0);
    EXPECT_TRUE(buttons_->button(QDialogButtonBox::Ok)->isEnabled());
    ClickOk();
    EXPECT_EQ(2, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ("DictA:甲,仮登録語,|", DictionariesOnDisk());

    // The next language starts from an empty profile.
    dialog_.reset();
    messages_.clear();
    server_.on_launch_tool = nullptr;
    std::filesystem::remove(std::string(other.filename()));
  }
}

// The other window leaves the file damaged. The dialog never saves over it:
// it keeps the word and the file as they are, until the file can be read.
TEST_F(WordRegisterReloadTest, DamagedFileIsNotSavedOver) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    SaveTwoDictionaries();
    const std::string path(UserDictionaryStorage().filename());
    const std::string good = ReadFile(path);
    const std::string damaged = good.substr(0, good.size() - 6);
    server_.launch_tool_result = false;
    server_.on_launch_tool = [&] {
      UserDictionaryStorage other;
      ASSERT_TRUE(other.Lock());
      WriteFile(path, damaged);
      ASSERT_TRUE(other.UnLock());
    };
    Open("DictB");
    const QString unreadable =
        ui.japanese() ? QStringLiteral("ユーザー辞書を読み込めなかったため")
                      : QStringLiteral("The user dictionary could not be read");

    Click(launch_);
    ASSERT_EQ(1, messages_.size());
    EXPECT_TRUE(messages_[0].contains(unreadable)) << messages_[0].toStdString();
    ExpectWordKept();
    EXPECT_EQ(damaged, ReadFile(path));

    ClickOk();
    ASSERT_EQ(2, messages_.size());
    EXPECT_TRUE(messages_[1].contains(unreadable)) << messages_[1].toStdString();
    ExpectWordKept();
    EXPECT_EQ(damaged, ReadFile(path));
    // The dialog let go, so the dictionary tool can open the file.
    {
      UserDictionaryStorage tool;
      EXPECT_TRUE(tool.Lock());
    }

    // The file is put right; OK now adds the word once, after the others.
    WriteFile(path, good);
    ClickOk();
    EXPECT_EQ(2, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ("DictA:甲,|DictB:乙,仮登録語,|", DictionariesOnDisk());

    dialog_.reset();
    messages_.clear();
    server_.on_launch_tool = nullptr;
    std::filesystem::remove(path);
  }
}

// First use: no file yet. OK saves the word once, with no message.
TEST_F(WordRegisterReloadTest, FirstUseSavesOnce) {
  Open(nullptr);
  ClickOk();
  EXPECT_TRUE(messages_.isEmpty()) << messages_.join("|").toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  UserDictionaryStorage on_disk;
  ASSERT_TRUE(on_disk.Load().ok());
  ASSERT_EQ(1, on_disk.dictionaries_size());
  ASSERT_EQ(1, on_disk.dictionaries(0).entries_size());
  EXPECT_EQ("仮登録語", on_disk.dictionaries(0).entries(0).value());
}

// The file is cut short before the dialog opens. It reads only part of it,
// so OK never saves over the file: the word stays in the open dialog until
// the file is put right, and then goes into the dictionary chosen then.
TEST_F(WordRegisterReloadTest, FileDamagedBeforeOpeningIsNotSavedOver) {
  SaveTwoDictionaries();
  const std::string path(UserDictionaryStorage().filename());
  const std::string good = ReadFile(path);
  const std::string damaged = good.substr(0, good.size() - 6);
  WriteFile(path, damaged);
  Open(nullptr);
  ClickOk();
  ASSERT_EQ(1, messages_.size());
  EXPECT_TRUE(messages_[0].contains(
      QStringLiteral("The user dictionary could not be read")))
      << messages_[0].toStdString();
  ExpectWordKept();
  EXPECT_EQ(damaged, ReadFile(path));
  ClickOk();
  EXPECT_EQ(2, messages_.size());
  ExpectWordKept();
  EXPECT_EQ(damaged, ReadFile(path));

  WriteFile(path, good);
  ClickOk();
  ASSERT_EQ(3, messages_.size());
  EXPECT_TRUE(messages_[2].contains(
      QStringLiteral("The user dictionary can be read again")))
      << messages_[2].toStdString();
  ExpectWordKept();
  EXPECT_EQ("DictA:甲,|DictB:乙,|", DictionariesOnDisk());
  combo_->setCurrentIndex(1);
  ClickOk();
  EXPECT_EQ(3, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:甲,|DictB:乙,仮登録語,|", DictionariesOnDisk());
}

// The file cannot be read at all when the dialog opens (no permission). OK
// does not replace it with a new dictionary; once it can be read, the word
// goes into the dictionary the owner then chooses.
TEST_F(WordRegisterReloadTest, UnreadableFileIsNotReplaced) {
  SaveTwoDictionaries();
  const std::string path(UserDictionaryStorage().filename());
  const std::string good = ReadFile(path);
  ASSERT_EQ(0, ::chmod(path.c_str(), 0));
  Open(nullptr);
  ClickOk();
  ASSERT_EQ(1, messages_.size());
  EXPECT_TRUE(messages_[0].contains(
      QStringLiteral("The user dictionary could not be read")))
      << messages_[0].toStdString();
  ExpectWordKept();
  struct stat st = {};
  ASSERT_EQ(0, ::stat(path.c_str(), &st));
  EXPECT_EQ(0, st.st_mode & 0777);
  EXPECT_EQ(good.size(), static_cast<size_t>(st.st_size));

  ASSERT_EQ(0, ::chmod(path.c_str(), 0600));
  EXPECT_EQ(good, ReadFile(path));
  // The dictionary shown while the file could not be read was only in
  // memory: OK asks for a dictionary of the file.
  ClickOk();
  ASSERT_EQ(2, messages_.size());
  EXPECT_TRUE(messages_[1].contains(
      QStringLiteral("The user dictionary can be read again")))
      << messages_[1].toStdString();
  ExpectWordKept();
  EXPECT_EQ(-1, combo_->currentIndex());
  EXPECT_EQ((QStringList{QStringLiteral("DictA"), QStringLiteral("DictB")}),
            Items());
  EXPECT_EQ("DictA:甲,|DictB:乙,|", DictionariesOnDisk());
  combo_->setCurrentIndex(1);
  ClickOk();
  EXPECT_EQ(2, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:甲,|DictB:乙,仮登録語,|", DictionariesOnDisk());
}

// Save() writes a file of 256 MB or more and then reports it as too big.
// The word is saved: the dialog says so and closes.
TEST_F(WordRegisterReloadTest, TooBigFileSavesAndSaysSo) {
  constexpr int kBigEntries = 257;
  {
    UserDictionaryStorage storage;
    ASSERT_TRUE(storage.Lock());
    ASSERT_TRUE(storage.CreateDictionary("DictA").ok());
    user_dictionary::UserDictionary* dictionary =
        storage.GetProto().mutable_dictionaries(0);
    const std::string big(1 << 20, 'x');
    for (int i = 0; i < kBigEntries; ++i) {
      auto* entry = dictionary->add_entries();
      entry->set_key("こう");
      entry->set_value(big);
      entry->set_pos(user_dictionary::UserDictionary::NOUN);
    }
    // The file is already over the limit before the word is added.
    EXPECT_TRUE(absl::IsResourceExhausted(storage.Save()));
    ASSERT_TRUE(storage.UnLock());
  }
  Open("DictA");
  ClickOk();
  ASSERT_EQ(1, messages_.size());
  EXPECT_TRUE(messages_[0].contains(QStringLiteral("The word is saved")))
      << messages_[0].toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  dialog_.reset();
  {
    UserDictionaryStorage on_disk;
    ASSERT_TRUE(on_disk.Load().ok());
    ASSERT_EQ(1, on_disk.dictionaries_size());
    ASSERT_EQ(kBigEntries + 1, on_disk.dictionaries(0).entries_size());
    EXPECT_EQ("仮登録語",
              on_disk.dictionaries(0).entries(kBigEntries).value());
  }
  std::filesystem::remove(std::string(UserDictionaryStorage().filename()));
}

// A save that fails keeps the dialog and the word, and does not add the
// word twice when OK is pressed again.
TEST_F(WordRegisterReloadTest, FailedSaveKeepsTheWord) {
  SaveTwoDictionaries();
  Open("DictA");
  const std::string dir =
      std::filesystem::path(std::string(UserDictionaryStorage().filename()))
          .parent_path()
          .string();
  ASSERT_EQ(0, ::chmod(dir.c_str(), 0500));
  ClickOk();
  ASSERT_EQ(0, ::chmod(dir.c_str(), 0700));
  ASSERT_EQ(1, messages_.size());
  ExpectWordKept();
  EXPECT_EQ("DictA:甲,|DictB:乙,|", DictionariesOnDisk());

  ClickOk();
  EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:甲,仮登録語,|DictB:乙,|", DictionariesOnDisk());
}

// The file is cut to 3 bytes before the dialog opens; what can be read of
// it is a dictionary with no name. The list shows none of it, only one
// placeholder, and OK reads the file again.
TEST_F(WordRegisterReloadTest, DamagedFileShowsNoPartialDictionary) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    SaveTwoDictionaries();
    const std::string path(UserDictionaryStorage().filename());
    const std::string good = ReadFile(path);
    const std::string damaged = good.substr(0, 3);
    WriteFile(path, damaged);
    Open(nullptr);
    const QString placeholder = ui.japanese()
                                    ? QStringLiteral("(読み込めません)")
                                    : QStringLiteral("(could not be read)");
    EXPECT_EQ(QStringList{placeholder}, Items());
    EXPECT_TRUE(buttons_->button(QDialogButtonBox::Ok)->isEnabled());

    ClickOk();
    ASSERT_EQ(1, messages_.size());
    const QString unreadable =
        ui.japanese() ? QStringLiteral("ユーザー辞書を読み込めなかったため")
                      : QStringLiteral("The user dictionary could not be read");
    EXPECT_TRUE(messages_[0].contains(unreadable))
        << messages_[0].toStdString();
    ExpectWordKept();
    EXPECT_EQ(damaged, ReadFile(path));
    EXPECT_EQ(QStringList{placeholder}, Items());

    WriteFile(path, good);
    ClickOk();
    ASSERT_EQ(2, messages_.size());
    ExpectWordKept();
    EXPECT_EQ(-1, combo_->currentIndex());
    EXPECT_EQ((QStringList{QStringLiteral("DictA"), QStringLiteral("DictB")}),
              Items());
    combo_->setCurrentIndex(1);
    ClickOk();
    EXPECT_EQ(2, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ("DictA:甲,|DictB:乙,仮登録語,|", DictionariesOnDisk());

    dialog_.reset();
    messages_.clear();
    std::filesystem::remove(path);
  }
}

// A good file may hold a dictionary with no name. The list shows a name for
// it instead of a blank row; the word goes into it, and the name on disk
// stays empty, also after the dialog read the file again.
TEST_F(WordRegisterReloadTest, DictionaryWithNoNameIsShownWithAName) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    SaveTwoDictionaries();
    {
      UserDictionaryStorage storage;
      ASSERT_TRUE(storage.Load().ok());
      ASSERT_TRUE(storage.Lock());
      storage.GetProto().mutable_dictionaries(1)->set_name("");
      ASSERT_TRUE(storage.Save().ok());
      ASSERT_TRUE(storage.UnLock());
    }
    const QString no_name = ui.japanese() ? QStringLiteral("(名前なし)")
                                          : QStringLiteral("(no name)");
    server_.launch_tool_result = false;
    Open(nullptr);
    EXPECT_EQ((QStringList{QStringLiteral("DictA"), no_name}), Items());
    combo_->setCurrentIndex(1);
    // The dialog reads the file again; the dictionary is still chosen.
    Click(launch_);
    ASSERT_EQ(1, messages_.size());
    EXPECT_EQ(1, combo_->currentIndex());
    EXPECT_EQ((QStringList{QStringLiteral("DictA"), no_name}), Items());
    ClickOk();
    EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ("DictA:甲,|:乙,仮登録語,|", DictionariesOnDisk());

    dialog_.reset();
    messages_.clear();
    std::filesystem::remove(std::string(UserDictionaryStorage().filename()));
  }
}

// The file is damaged when the dialog opens, and then removed. Nothing that
// was read from the damaged file is saved: the dialog says the file was
// removed and that the word goes into a new dictionary, and only OK again
// saves that dictionary with just the word.
TEST_F(WordRegisterReloadTest, DamagedThenRemovedFileStartsAfresh) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    SaveTwoDictionaries();
    const std::string path(UserDictionaryStorage().filename());
    const std::string good = ReadFile(path);
    WriteFile(path, good.substr(0, good.size() - 6));
    Open(nullptr);
    ASSERT_TRUE(std::filesystem::remove(path));

    ClickOk();
    ASSERT_EQ(1, messages_.size());
    const QString new_name = ui.japanese()
                                 ? QStringLiteral("ユーザー辞書 1")
                                 : QStringLiteral("User Dictionary 1");
    EXPECT_TRUE(messages_[0].contains(
        ui.japanese() ? QStringLiteral("ユーザー辞書のファイルが削除されて")
                      : QStringLiteral("The user dictionary file was removed")))
        << messages_[0].toStdString();
    EXPECT_TRUE(messages_[0].contains(new_name)) << messages_[0].toStdString();
    ExpectWordKept();
    EXPECT_FALSE(std::filesystem::exists(path));
    EXPECT_EQ(QStringList{new_name}, Items());
    EXPECT_EQ(0, combo_->currentIndex());

    ClickOk();
    EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ(new_name.toStdString() + ":仮登録語,|", DictionariesOnDisk());

    dialog_.reset();
    messages_.clear();
    std::filesystem::remove(path);
  }
}

// The same when the file is damaged after the dialog opened (it could not
// be read again) and removed after that.
TEST_F(WordRegisterReloadTest, DamagedLaterThenRemovedFileStartsAfresh) {
  SaveTwoDictionaries();
  const std::string path(UserDictionaryStorage().filename());
  const std::string good = ReadFile(path);
  server_.launch_tool_result = false;
  server_.on_launch_tool = [&] {
    UserDictionaryStorage other;
    ASSERT_TRUE(other.Lock());
    WriteFile(path, good.substr(0, good.size() - 6));
    ASSERT_TRUE(other.UnLock());
  };
  Open("DictB");
  Click(launch_);
  ASSERT_EQ(1, messages_.size());
  ASSERT_TRUE(std::filesystem::remove(path));
  ClickOk();
  ASSERT_EQ(2, messages_.size());
  EXPECT_TRUE(messages_[1].contains(
      QStringLiteral("The user dictionary file was removed")))
      << messages_[1].toStdString();
  ExpectWordKept();
  EXPECT_FALSE(std::filesystem::exists(path));
  ClickOk();
  EXPECT_EQ(2, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("User Dictionary 1:仮登録語,|", DictionariesOnDisk());
}

// A file with no dictionary is 0 bytes: the dictionary tool saves that when
// the last dictionary is deleted. The dialog saves the word into a new
// "User Dictionary 1" and says so, once, so a file emptied by damage is
// noticed.
TEST_F(WordRegisterReloadTest, EmptyFileSavesAndSaysSo) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    const std::string path(UserDictionaryStorage().filename());
    {
      UserDictionaryStorage storage;
      ASSERT_TRUE(storage.Lock());
      absl::StatusOr<uint64_t> id = storage.CreateDictionary("DictA");
      ASSERT_TRUE(id.ok());
      ASSERT_TRUE(storage.Save().ok());
      ASSERT_TRUE(storage.DeleteDictionary(*id).ok());
      ASSERT_TRUE(storage.Save().ok());
      ASSERT_TRUE(storage.UnLock());
    }
    ASSERT_EQ(0, std::filesystem::file_size(path));
    const QString new_name = ui.japanese()
                                 ? QStringLiteral("ユーザー辞書 1")
                                 : QStringLiteral("User Dictionary 1");
    Open(nullptr);
    EXPECT_EQ(QStringList{new_name}, Items());
    ClickOk();
    ASSERT_EQ(1, messages_.size());
    EXPECT_TRUE(messages_[0].contains(
        ui.japanese() ? QStringLiteral("ユーザー辞書が空だったため")
                      : QStringLiteral("The user dictionary was empty")))
        << messages_[0].toStdString();
    EXPECT_TRUE(messages_[0].contains(new_name)) << messages_[0].toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ(new_name.toStdString() + ":仮登録語,|", DictionariesOnDisk());

    // The file is not empty any more: the next word is saved without a
    // message.
    dialog_.reset();
    Open(nullptr);
    ClickOk();
    EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
    EXPECT_EQ(new_name.toStdString() + ":仮登録語,仮登録語,|",
              DictionariesOnDisk());

    dialog_.reset();
    messages_.clear();
    std::filesystem::remove(path);
  }
}

// After "the file was removed", the file is put back (from a backup, behind
// the app) before OK is pressed again. OK reads it again: the file is not
// saved over, and the owner is asked to choose one of its dictionaries.
TEST_F(WordRegisterReloadTest, RemovedThenRestoredIsNotOverwritten) {
  SaveTwoDictionaries();
  const std::string path(UserDictionaryStorage().filename());
  const std::string good = ReadFile(path);
  WriteFile(path, good.substr(0, good.size() - 6));
  Open(nullptr);
  ASSERT_TRUE(std::filesystem::remove(path));
  ClickOk();
  ASSERT_EQ(1, messages_.size());
  WriteFile(path, good);
  ClickOk();
  EXPECT_EQ("DictA:甲,|DictB:乙,|", DictionariesOnDisk())
      << "restored file was overwritten with only the new dictionary";
  ASSERT_EQ(2, messages_.size());
  EXPECT_TRUE(messages_[1].contains(
      QStringLiteral("The user dictionary can be read again")))
      << messages_[1].toStdString();
  ExpectWordKept();
  EXPECT_EQ(-1, combo_->currentIndex());
  EXPECT_EQ((QStringList{QStringLiteral("DictA"), QStringLiteral("DictB")}),
            Items());
  combo_->setCurrentIndex(0);
  ClickOk();
  EXPECT_EQ(2, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:甲,仮登録語,|DictB:乙,|", DictionariesOnDisk());
}

// The file is empty when the dialog opens, and another window adds DictA
// while the dialog waits. The word goes into DictA, and the dialog does not
// say that the dictionary was empty.
TEST_F(WordRegisterReloadTest, StaleEmptyNote) {
  {
    UserDictionaryStorage storage;
    ASSERT_TRUE(storage.Lock());
    absl::StatusOr<uint64_t> id = storage.CreateDictionary("DictA");
    ASSERT_TRUE(id.ok());
    ASSERT_TRUE(storage.DeleteDictionary(*id).ok());
    ASSERT_TRUE(storage.Save().ok());
    ASSERT_TRUE(storage.UnLock());
  }
  server_.launch_tool_result = false;
  server_.on_launch_tool = [] {
    UserDictionaryStorage other;
    ASSERT_TRUE(other.Load().ok());
    ASSERT_TRUE(other.Lock());
    ASSERT_TRUE(other.CreateDictionary("DictA").ok());
    ASSERT_TRUE(other.Save().ok());
    ASSERT_TRUE(other.UnLock());
  };
  Open(nullptr);
  Click(launch_);
  combo_->setCurrentIndex(combo_->findText(QStringLiteral("DictA")));
  ASSERT_EQ(QStringLiteral("DictA"), combo_->currentText());
  const int before = messages_.size();
  ClickOk();
  EXPECT_EQ(before, messages_.size())
      << "stale empty-file note: " << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:仮登録語,|", DictionariesOnDisk());
}

// An unexpected error (here a part of speech that does not exist) keeps the
// dialog and the word, says so, and saves nothing; OK saves once the part of
// speech is right.
TEST_F(WordRegisterReloadTest, UnexpectedErrorKeepsTheWord) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    SaveTwoDictionaries();
    Open("DictA");
    auto* pos = dialog_->findChild<QComboBox*>("PartOfSpeechcomboBox");
    ASSERT_NE(pos, nullptr);
    const int noun = pos->currentIndex();
    pos->addItem(QStringLiteral("存在しない品詞"));
    pos->setCurrentIndex(pos->count() - 1);
    ClickOk();
    ASSERT_EQ(1, messages_.size());
    EXPECT_TRUE(messages_[0].contains(
        ui.japanese() ? QStringLiteral("予期しないエラーのため")
                      : QStringLiteral("An unexpected error occurred")))
        << messages_[0].toStdString();
    ExpectWordKept();
    EXPECT_EQ("DictA:甲,|DictB:乙,|", DictionariesOnDisk());

    pos->setCurrentIndex(noun);
    ClickOk();
    EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ("DictA:甲,仮登録語,|DictB:乙,|", DictionariesOnDisk());

    dialog_.reset();
    messages_.clear();
    std::filesystem::remove(std::string(UserDictionaryStorage().filename()));
  }
}

// A dictionary name with a byte that is not UTF-8 (the file still reads).
// The word goes into that dictionary and its name stays as it was.
TEST_F(WordRegisterReloadTest, NameThatIsNotUtf8KeepsTheWord) {
  SaveTwoDictionaries();
  const std::string path(UserDictionaryStorage().filename());
  std::string bytes = ReadFile(path);
  const size_t at = bytes.find("DictB");
  ASSERT_NE(std::string::npos, at);
  bytes[at + 4] = static_cast<char>(0xFF);
  WriteFile(path, bytes);
  ASSERT_EQ("DictA:甲,|Dict\xFF:乙,|", DictionariesOnDisk());
  Open(nullptr);
  combo_->setCurrentIndex(1);
  ClickOk();
  EXPECT_TRUE(messages_.isEmpty()) << messages_.join("|").toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:甲,|Dict\xFF:乙,仮登録語,|", DictionariesOnDisk());
}

// Two dictionaries with the same name, or none: the chosen one is kept by
// its id when the dialog reads the file again.
TEST_F(WordRegisterReloadTest, SameNamesKeepTheChosenOne) {
  for (const char* name : {"", "Same"}) {
    SCOPED_TRACE(name);
    {
      UserDictionaryStorage storage;
      ASSERT_TRUE(storage.Lock());
      ASSERT_TRUE(storage.CreateDictionary("A").ok());
      ASSERT_TRUE(storage.CreateDictionary("B").ok());
      for (int i = 0; i < 2; ++i) {
        auto* dictionary = storage.GetProto().mutable_dictionaries(i);
        dictionary->set_name(name);
        auto* entry = dictionary->add_entries();
        entry->set_key("こう");
        entry->set_value(i == 0 ? "甲" : "乙");
        entry->set_pos(user_dictionary::UserDictionary::NOUN);
      }
      ASSERT_TRUE(storage.Save().ok());
      ASSERT_TRUE(storage.UnLock());
    }
    server_.launch_tool_result = false;
    Open(nullptr);
    combo_->setCurrentIndex(1);
    Click(launch_);
    ASSERT_EQ(1, messages_.size());
    EXPECT_EQ(1, combo_->currentIndex());
    ClickOk();
    EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ(std::string(name) + ":甲,|" + name + ":乙,仮登録語,|",
              DictionariesOnDisk());
    dialog_.reset();
    messages_.clear();
    std::filesystem::remove(std::string(UserDictionaryStorage().filename()));
  }
}

// A file without dictionary ids gets new ones at each read. The chosen
// dictionary is then found by its name.
TEST_F(WordRegisterReloadTest, FileWithoutIdsKeepsTheChosenByName) {
  SaveTwoDictionaries();
  {
    UserDictionaryStorage storage;
    ASSERT_TRUE(storage.Load().ok());
    ASSERT_TRUE(storage.Lock());
    for (int i = 0; i < 2; ++i) {
      storage.GetProto().mutable_dictionaries(i)->set_id(0);
    }
    ASSERT_TRUE(storage.Save().ok());
    ASSERT_TRUE(storage.UnLock());
  }
  server_.launch_tool_result = false;
  Open("DictB");
  Click(launch_);
  ASSERT_EQ(1, messages_.size());
  EXPECT_EQ(QStringLiteral("DictB"), combo_->currentText());
  ClickOk();
  EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:甲,|DictB:乙,仮登録語,|", DictionariesOnDisk());
}

// The placeholders are italic, in the list and in the closed box, so a
// dictionary really called "(no name)" cannot be taken for one.
TEST_F(WordRegisterReloadTest, PlaceholdersLookDifferent) {
  SaveTwoDictionaries();
  {
    UserDictionaryStorage storage;
    ASSERT_TRUE(storage.Load().ok());
    ASSERT_TRUE(storage.Lock());
    storage.GetProto().mutable_dictionaries(0)->set_name("(no name)");
    storage.GetProto().mutable_dictionaries(1)->set_name("");
    ASSERT_TRUE(storage.Save().ok());
    ASSERT_TRUE(storage.UnLock());
  }
  Open(nullptr);
  ASSERT_EQ((QStringList{QStringLiteral("(no name)"),
                         QStringLiteral("(no name)")}),
            Items());
  // Each item says whether it is italic, so the open list does not take the
  // italic of the closed box.
  ASSERT_TRUE(combo_->itemData(0, Qt::FontRole).isValid());
  EXPECT_FALSE(combo_->itemData(0, Qt::FontRole).value<QFont>().italic());
  EXPECT_TRUE(combo_->itemData(1, Qt::FontRole).value<QFont>().italic());
  combo_->setCurrentIndex(0);
  EXPECT_FALSE(combo_->font().italic());
  combo_->setCurrentIndex(1);
  EXPECT_TRUE(combo_->font().italic());
  EXPECT_NE(combo_->palette().color(QPalette::ButtonText),
            dialog_->palette().color(QPalette::ButtonText));
  ClickOk();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("(no name):甲,|:乙,仮登録語,|", DictionariesOnDisk());
  dialog_.reset();
  std::filesystem::remove(std::string(UserDictionaryStorage().filename()));

  // The placeholder shown while the file cannot be read.
  SaveTwoDictionaries();
  const std::string path(UserDictionaryStorage().filename());
  WriteFile(path, ReadFile(path).substr(0, 3));
  Open(nullptr);
  EXPECT_TRUE(combo_->itemData(0, Qt::FontRole).value<QFont>().italic());
  EXPECT_TRUE(combo_->font().italic());
}

// After "the file was removed", a save fails (read-only folder) and the
// file is put back before OK is pressed again. The failed save leaves the
// dialog to read the file again, so the restored file is not saved over.
TEST_F(WordRegisterReloadTest, RemovedSaveFailsThenRestoredIsNotOverwritten) {
  SaveTwoDictionaries();
  const std::string path(UserDictionaryStorage().filename());
  const std::string good = ReadFile(path);
  WriteFile(path, good.substr(0, 3));
  Open(nullptr);
  ASSERT_TRUE(std::filesystem::remove(path));
  ClickOk();
  ASSERT_EQ(1, messages_.size());
  const std::string dir = std::filesystem::path(path).parent_path().string();
  ASSERT_EQ(0, ::chmod(dir.c_str(), 0500));
  ClickOk();
  ASSERT_EQ(0, ::chmod(dir.c_str(), 0700));
  ASSERT_EQ(2, messages_.size());
  ExpectWordKept();
  WriteFile(path, good);
  ClickOk();
  EXPECT_EQ("DictA:甲,|DictB:乙,|", DictionariesOnDisk())
      << "restored file overwritten after a failed save";
  ASSERT_EQ(3, messages_.size());
  EXPECT_TRUE(messages_[2].contains(
      QStringLiteral("The user dictionary can be read again")))
      << messages_[2].toStdString();
  ExpectWordKept();
  combo_->setCurrentIndex(1);
  ClickOk();
  EXPECT_EQ(3, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("DictA:甲,|DictB:乙,仮登録語,|", DictionariesOnDisk());
}

// Saves dictionaries with the given names and ids (a damaged or edited file
// may repeat an id); each holds one entry, A, B, ... in order.
void SaveDictionariesWithIds(
    const std::vector<std::pair<std::string, uint64_t>>& dictionaries) {
  UserDictionaryStorage storage;
  ASSERT_TRUE(storage.Lock());
  for (size_t i = 0; i < dictionaries.size(); ++i) {
    ASSERT_TRUE(storage.CreateDictionary("Dict" + std::to_string(i)).ok());
    auto* dictionary = storage.GetProto().mutable_dictionaries(i);
    dictionary->set_name(dictionaries[i].first);
    dictionary->set_id(dictionaries[i].second);
    auto* entry = dictionary->add_entries();
    entry->set_key("こう");
    entry->set_value(std::string(1, static_cast<char>('A' + i)));
    entry->set_pos(user_dictionary::UserDictionary::NOUN);
  }
  ASSERT_TRUE(storage.Save().ok());
  ASSERT_TRUE(storage.UnLock());
}

// Two dictionaries share an id. Without a reload the word goes into the
// chosen one; after a reload the chosen one is found by its name, and with
// the same name too, the owner is asked to choose and nothing is saved.
TEST_F(WordRegisterReloadTest, RepeatedIdKeepsTheChosenOrAsks) {
  SaveDictionariesWithIds({{"One", 77}, {"Two", 77}});
  Open(nullptr);
  combo_->setCurrentIndex(1);
  ClickOk();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("One:A,|Two:B,仮登録語,|", DictionariesOnDisk());
  dialog_.reset();
  std::filesystem::remove(std::string(UserDictionaryStorage().filename()));

  SaveDictionariesWithIds({{"One", 77}, {"Two", 77}});
  server_.launch_tool_result = false;
  Open(nullptr);
  combo_->setCurrentIndex(1);
  Click(launch_);
  ASSERT_EQ(1, messages_.size());
  EXPECT_EQ(1, combo_->currentIndex());
  ClickOk();
  EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ("One:A,|Two:B,仮登録語,|", DictionariesOnDisk());
  dialog_.reset();
  messages_.clear();
  std::filesystem::remove(std::string(UserDictionaryStorage().filename()));

  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    SaveDictionariesWithIds({{"Same", 77}, {"Same", 77}});
    Open(nullptr);
    combo_->setCurrentIndex(1);
    Click(launch_);
    ASSERT_EQ(1, messages_.size());
    EXPECT_TRUE(messages_[0].contains(
        ui.japanese() ? QStringLiteral("辞書「Same」に当てはまる辞書が複数")
                      : QStringLiteral("More than one dictionary now matches "
                                       "\"Same\"")))
        << messages_[0].toStdString();
    EXPECT_EQ(-1, combo_->currentIndex());
    EXPECT_FALSE(buttons_->button(QDialogButtonBox::Ok)->isEnabled());
    ExpectWordKept();
    EXPECT_EQ("Same:A,|Same:B,|", DictionariesOnDisk());
    combo_->setCurrentIndex(0);
    ClickOk();
    EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
    EXPECT_FALSE(dialog_->isVisible());
    EXPECT_EQ("Same:A,仮登録語,|Same:B,|", DictionariesOnDisk());
    dialog_.reset();
    messages_.clear();
    std::filesystem::remove(std::string(UserDictionaryStorage().filename()));
  }
}

// The same question reached through OK instead of the tool launch: the file
// could not be read when the launch failed, and is then put right with two
// dictionaries of the same name and id. OK must say that more than one
// dictionary matches, choose none, keep the word and leave the file alone.
TEST_F(WordRegisterReloadTest, AmbiguousAtOkShowsTheMessage) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    const std::string path(UserDictionaryStorage().filename());
    SaveDictionariesWithIds({{"Same", 77}, {"Same", 77}});
    const std::string repeated = ReadFile(path);
    SaveDictionariesWithIds({{"Same", 5}, {"Same", 6}});
    const std::string good = ReadFile(path);
    server_.launch_tool_result = false;
    server_.on_launch_tool = [&] {
      UserDictionaryStorage other;
      ASSERT_TRUE(other.Lock());
      WriteFile(path, good.substr(0, good.size() - 6));
      ASSERT_TRUE(other.UnLock());
    };
    Open(nullptr);
    combo_->setCurrentIndex(1);
    Click(launch_);
    const QString unreadable =
        ui.japanese() ? QStringLiteral("ユーザー辞書を読み込めなかったため")
                      : QStringLiteral("The user dictionary could not be read");
    ASSERT_EQ(1, messages_.size());
    EXPECT_TRUE(messages_[0].contains(unreadable))
        << messages_[0].toStdString();
    server_.on_launch_tool = nullptr;
    WriteFile(path, repeated);
    ClickOk();
    ASSERT_EQ(2, messages_.size()) << "no message at OK";
    EXPECT_TRUE(messages_[1].contains(
        ui.japanese() ? QStringLiteral("辞書「Same」に当てはまる辞書が複数")
                      : QStringLiteral("More than one dictionary now matches "
                                       "\"Same\"")))
        << messages_[1].toStdString();
    EXPECT_TRUE(dialog_->isVisible());
    EXPECT_EQ(-1, combo_->currentIndex());
    EXPECT_FALSE(buttons_->button(QDialogButtonBox::Ok)->isEnabled());
    EXPECT_EQ(repeated, ReadFile(path));
    ExpectWordKept();
    dialog_.reset();
    messages_.clear();
    server_.launch_tool_result = true;
    std::filesystem::remove(path);
  }
}

// A dictionary renamed in another window keeps its id, so it stays chosen
// and gets the word under its new name.
TEST_F(WordRegisterReloadTest, RenamedElsewhereStaysChosen) {
  SaveTwoDictionaries();
  server_.launch_tool_result = false;
  server_.on_launch_tool = [] {
    UserDictionaryStorage other;
    ASSERT_TRUE(other.Load().ok());
    ASSERT_TRUE(other.Lock());
    other.GetProto().mutable_dictionaries(1)->set_name("Renamed");
    ASSERT_TRUE(other.Save().ok());
    ASSERT_TRUE(other.UnLock());
  };
  Open("DictB");
  Click(launch_);
  ASSERT_EQ(1, messages_.size());
  EXPECT_EQ(1, combo_->currentIndex());
  EXPECT_EQ(QStringLiteral("Renamed"), combo_->currentText());
  ClickOk();
  EXPECT_EQ(1, messages_.size()) << messages_.last().toStdString();
  EXPECT_EQ("DictA:甲,|Renamed:乙,仮登録語,|", DictionariesOnDisk());
}

TEST_F(WordRegisterDialogTest, LaunchDictionaryToolSuccessClosesDialog) {
  server_.launch_tool_result = true;
  WordRegisterDialog dialog;
  ASSERT_TRUE(dialog.IsAvailable());
  dialog.show();
  QCoreApplication::processEvents();

  auto* launch_btn =
      dialog.findChild<QPushButton*>("LaunchDictionaryToolpushButton");
  ASSERT_NE(launch_btn, nullptr);

  int warnings = 0;
  QTimer::singleShot(0, [&]() {
    if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
      ++warnings;
      box->accept();
    }
  });
  launch_btn->click();
  QCoreApplication::processEvents();

  EXPECT_EQ(server_.launch_tool_count, 1);
  EXPECT_EQ(warnings, 0);
  EXPECT_FALSE(dialog.isVisible());
}

// Every visible string of the dialog is in the UI language. Categories and
// dictionary names are data and stay as they are.
TEST_F(WordRegisterDialogTest, EveryVisibleTextIsInTheUiLanguage) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "word_register_dialog"});
    WordRegisterDialog dialog;
    ASSERT_TRUE(dialog.IsAvailable());
    dialog.show();
    QCoreApplication::processEvents();
    QStringList data;
    for (const char* name : {"PartOfSpeechcomboBox", "DictionarycomboBox"}) {
      auto* combo = dialog.findChild<QComboBox*>(name);
      ASSERT_NE(combo, nullptr) << name;
      for (int i = 0; i < combo->count(); ++i) {
        data << combo->itemText(i);
      }
    }
    EXPECT_EQ(std::vector<std::string>(),
              FindTextInTheWrongLanguage(&dialog, ui.japanese(), data));
    dialog.close();
  }
}

}  // namespace
}  // namespace gui
}  // namespace mozc
