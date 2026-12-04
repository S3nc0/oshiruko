// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests for WordRegisterDialog tool-launch error handling using a fake client
// and a temporary profile (only made-up entries are used).

#include <QApplication>
#include <QCoreApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "client/client.h"
#include "client/client_interface.h"
#include "client/client_mock.h"
#include "dictionary/user_dictionary_storage.h"
#include "gui/base/ui_language_check.h"
#include "gui/base/util.h"
#include "gui/word_register_dialog/word_register_dialog.h"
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
