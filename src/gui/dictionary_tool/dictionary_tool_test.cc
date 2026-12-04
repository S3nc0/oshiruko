// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests for DictionaryTool and FindDialog. They run with a fake client and a
// temporary user profile (only made-up entries are used; the owner's profile
// and installed IME are never touched).

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QPalette>
#include <QPixmap>
#include <QPoint>
#include <QPushButton>
#include <QStyleHints>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimer>
#include <QTranslator>
#include <functional>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "client/client.h"
#include "client/client_interface.h"
#include "client/client_mock.h"
#include "dictionary/user_dictionary_storage.h"
#include "protocol/config.pb.h"
#include "gui/base/ui_language_check.h"
#include "gui/base/util.h"
#include "gui/dictionary_tool/dictionary_content_table_widget.h"
#include "gui/dictionary_tool/dictionary_tool.h"
#include "gui/dictionary_tool/find_dialog.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

void InitDictionaryToolResources() { Q_INIT_RESOURCE(qrc_dictionary_tool); }

namespace mozc {
namespace gui {
namespace {

struct FakeServer {
  int ping_count = 0;
  int check_version_count = 0;
  int reload_count = 0;
};

class FakeClient : public client::ClientMock {
 public:
  explicit FakeClient(FakeServer* server) : server_(server) {}
  bool PingServer() const override {
    ++server_->ping_count;
    return true;
  }
  bool CheckVersionOrRestartServer() override {
    ++server_->check_version_count;
    return true;
  }
  bool Reload() override {
    ++server_->reload_count;
    return true;
  }
  bool GetConfig(config::Config* config) override {
    config->Clear();
    return true;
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
char g_arg0[] = "dictionary_tool_test";
char* g_argv[] = {g_arg0, nullptr};

class QtEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    if (getenv("QT_QPA_PLATFORM") == nullptr) {
      setenv("QT_QPA_PLATFORM", "offscreen", 1);
    }
    InitDictionaryToolResources();
    app_ = GuiUtil::InitQt(g_argc, g_argv);
  }
  void TearDown() override { app_.reset(); }

 private:
  std::unique_ptr<QApplication> app_;
};

[[maybe_unused]] ::testing::Environment* const kQtEnvironment =
    ::testing::AddGlobalTestEnvironment(new QtEnvironment);

double LinearChannel(double c) {
  return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double RelativeLuminance(const QColor& color) {
  return 0.2126 * LinearChannel(color.redF()) +
         0.7152 * LinearChannel(color.greenF()) +
         0.0722 * LinearChannel(color.blueF());
}

double ContrastRatio(const QColor& a, const QColor& b) {
  const double l1 = RelativeLuminance(a);
  const double l2 = RelativeLuminance(b);
  return (std::max(l1, l2) + 0.05) / (std::min(l1, l2) + 0.05);
}

void SetDarkChrome(bool dark) {
  QGuiApplication::styleHints()->setColorScheme(
      dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
  if (dark) {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(0x25, 0x27, 0x24));
    palette.setColor(QPalette::WindowText, QColor(0xe2, 0xe3, 0xdd));
    palette.setColor(QPalette::Base, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::AlternateBase, QColor(0x25, 0x27, 0x24));
    palette.setColor(QPalette::Text, QColor(0xe2, 0xe3, 0xdd));
    palette.setColor(QPalette::Button, QColor(0x33, 0x36, 0x32));
    palette.setColor(QPalette::ButtonText, QColor(0xe2, 0xe3, 0xdd));
    palette.setColor(QPalette::Highlight, QColor(0x2d, 0x6a, 0x4f));
    palette.setColor(QPalette::HighlightedText, QColor(0xff, 0xff, 0xff));
    qApp->setPalette(palette);
  } else {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(0xec, 0xec, 0xec));
    palette.setColor(QPalette::WindowText, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::Base, QColor(0xff, 0xff, 0xff));
    palette.setColor(QPalette::AlternateBase, QColor(0xf4, 0xf5, 0xf0));
    palette.setColor(QPalette::Text, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::Button, QColor(0xf0, 0xf0, 0xf0));
    palette.setColor(QPalette::ButtonText, QColor(0x1a, 0x1c, 0x19));
    palette.setColor(QPalette::Highlight, QColor(0x1b, 0x5e, 0x20));
    palette.setColor(QPalette::HighlightedText, QColor(0xff, 0xff, 0xff));
    qApp->setPalette(palette);
  }
}

void PopulateRow(QTableWidget* table, int row, const QString& reading,
                 const QString& word) {
  if (row >= table->rowCount()) {
    table->setRowCount(row + 1);
  }
  table->setItem(row, 0, new QTableWidgetItem(reading));
  table->setItem(row, 1, new QTableWidgetItem(word));
  table->setItem(row, 2, new QTableWidgetItem(QStringLiteral("名詞")));
  table->setItem(row, 3, new QTableWidgetItem(QString()));
}

class DictionaryToolTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    TestWithTempUserProfile::SetUp();
    SetDarkChrome(false);
    factory_ = std::make_unique<FakeClientFactory>(&server_);
    client::ClientFactory::SetClientFactory(factory_.get());
  }

  void TearDown() override {
    client::ClientFactory::SetClientFactory(nullptr);
    SetDarkChrome(false);
    TestWithTempUserProfile::TearDown();
  }

  FakeServer server_;
  std::unique_ptr<FakeClientFactory> factory_;
};

// BUG-02: FindDialog::Find(BACKWARD) must not crash on an empty table.
TEST_F(DictionaryToolTest, FindBackwardOnEmptyTableDoesNotCrash) {
  QTableWidget table(0, 4);
  FindDialog dialog(nullptr, &table);
  dialog.show();
  QCoreApplication::processEvents();

  auto* query = dialog.findChild<QLineEdit*>("QuerylineEdit");
  auto* backward = dialog.findChild<QPushButton*>("FindBackwardpushButton");
  ASSERT_NE(query, nullptr);
  ASSERT_NE(backward, nullptr);

  query->setText(QStringLiteral("テスト"));
  int message_boxes = 0;
  QTimer::singleShot(0, [&]() {
    if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
      ++message_boxes;
      box->accept();
    }
  });
  backward->click();
  QCoreApplication::processEvents();

  EXPECT_EQ(message_boxes, 1);
  dialog.close();
}

// BUG-02 additional guard: null cell items inside a non-empty table must not
// crash FindForward or FindBackward.
TEST_F(DictionaryToolTest, FindWithNullTableItemsDoesNotCrash) {
  QTableWidget table(2, 4);
  // Row 0 intentionally has nullptr items; row 1 has valid items.
  PopulateRow(&table, 1, QStringLiteral("てすと"), QStringLiteral("試験"));
  table.setCurrentCell(0, 0);

  FindDialog dialog(nullptr, &table);
  dialog.show();
  auto* query = dialog.findChild<QLineEdit*>("QuerylineEdit");
  auto* forward = dialog.findChild<QPushButton*>("FindForwardpushButton");
  auto* backward = dialog.findChild<QPushButton*>("FindBackwardpushButton");
  ASSERT_NE(query, nullptr);
  ASSERT_NE(forward, nullptr);
  ASSERT_NE(backward, nullptr);

  query->setText(QStringLiteral("試験"));
  forward->click();
  EXPECT_EQ(table.currentRow(), 1);
  EXPECT_EQ(table.currentColumn(), 1);

  // Backward search passes through row 0's nullptr items without crashing.
  int message_boxes = 0;
  QTimer::singleShot(0, [&]() {
    if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
      ++message_boxes;
      box->accept();
    }
  });
  backward->click();
  QCoreApplication::processEvents();
  EXPECT_EQ(message_boxes, 1);
  dialog.close();
}

// BUG-13 part 1 check: verify whether FindBackward sets FindBackwardpushButton
// as the default button.
TEST_F(DictionaryToolTest, FindBackwardSetsBackwardAsDefaultButton) {
  QTableWidget table(2, 4);
  PopulateRow(&table, 0, QStringLiteral("あるふぁ"), QStringLiteral("Alpha1"));
  PopulateRow(&table, 1, QStringLiteral("あるふぁ"), QStringLiteral("Alpha2"));
  table.setCurrentCell(1, 0);

  FindDialog dialog(nullptr, &table);
  dialog.show();
  QCoreApplication::processEvents();

  auto* query = dialog.findChild<QLineEdit*>("QuerylineEdit");
  auto* forward = dialog.findChild<QPushButton*>("FindForwardpushButton");
  auto* backward = dialog.findChild<QPushButton*>("FindBackwardpushButton");
  ASSERT_NE(query, nullptr);
  ASSERT_NE(forward, nullptr);
  ASSERT_NE(backward, nullptr);

  EXPECT_TRUE(forward->isDefault());
  query->setText(QStringLiteral("あるふぁ"));
  backward->click();
  QCoreApplication::processEvents();

  EXPECT_TRUE(backward->isDefault());
  EXPECT_FALSE(forward->isDefault());
  dialog.close();
}

// BUG-13 part 2: deleting a matched item/row and inserting a new matching item
// must not skip the new item due to a dangling QTableWidgetItem* pointer.
TEST_F(DictionaryToolTest, FindDoesNotSkipNewItemAfterRowDeleted) {
  QTableWidget table(1, 2);
  table.setItem(0, 0, new QTableWidgetItem(QStringLiteral("あるふぁ")));
  table.setItem(0, 1, new QTableWidgetItem(QStringLiteral("別")));
  table.setCurrentCell(0, 0);

  FindDialog dialog(nullptr, &table);
  dialog.show();
  QCoreApplication::processEvents();

  auto* query = dialog.findChild<QLineEdit*>("QuerylineEdit");
  auto* forward = dialog.findChild<QPushButton*>("FindForwardpushButton");
  ASSERT_NE(query, nullptr);
  ASSERT_NE(forward, nullptr);

  query->setText(QStringLiteral("あるふぁ"));

  int not_found_count = 0;
  for (int iter = 0; iter < 8; ++iter) {
    QTimer::singleShot(0, [&]() {
      if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
        ++not_found_count;
        box->accept();
      }
    });
    forward->click();
    QCoreApplication::processEvents();
    ASSERT_EQ(not_found_count, 0)
        << "Skipped newly inserted matching item on iteration " << iter;
    EXPECT_EQ(table.currentRow(), 0);
    EXPECT_EQ(table.currentColumn(), 0);

    // Delete the matched item (freeing the pointer cached in last_item_) and
    // place a brand-new matching item in the table.
    table.setItem(0, 0, nullptr);
    table.setItem(0, 0, new QTableWidgetItem(QStringLiteral("あるふぁ")));
    table.setCurrentCell(0, 0);
  }
  dialog.close();
}

// BUG-27: FindDialog highlight must not hard-code yellow and must maintain
// readable contrast (>= 4.5:1) in Dark Mode as well as Light Mode.
TEST_F(DictionaryToolTest, FindDialogHighlightIsReadableInDarkMode) {
  SetDarkChrome(true);
  QTableWidget table(1, 4);
  PopulateRow(&table, 0, QStringLiteral("くらやみ"), QStringLiteral("暗闇"));
  table.setCurrentCell(0, 0);

  FindDialog dialog(&table, &table);
  dialog.show();
  QCoreApplication::processEvents();

  auto* query = dialog.findChild<QLineEdit*>("QuerylineEdit");
  auto* forward = dialog.findChild<QPushButton*>("FindForwardpushButton");
  ASSERT_NE(query, nullptr);
  ASSERT_NE(forward, nullptr);

  query->setText(QStringLiteral("暗闇"));
  forward->click();
  QCoreApplication::processEvents();

  const QString sheet = table.styleSheet();
  EXPECT_EQ(sheet.indexOf(QStringLiteral("yellow"), 0, Qt::CaseInsensitive), -1)
      << "Hard-coded yellow stylesheet remains: " << sheet.toStdString();

  const QColor bg = table.palette().color(QPalette::Active, QPalette::Highlight);
  const QColor fg =
      table.palette().color(QPalette::Active, QPalette::HighlightedText);
  EXPECT_GE(ContrastRatio(bg, fg), 4.5);

  // Live switch to Light Mode refreshes the highlight without recursing.
  SetDarkChrome(false);
  QCoreApplication::processEvents();
  EXPECT_EQ(table.styleSheet().indexOf(QStringLiteral("yellow"), 0,
                                       Qt::CaseInsensitive),
            -1);
  const QColor light_bg =
      table.palette().color(QPalette::Active, QPalette::Highlight);
  const QColor light_fg =
      table.palette().color(QPalette::Active, QPalette::HighlightedText);
  EXPECT_GE(ContrastRatio(light_bg, light_fg), 4.5);

  dialog.close();
  EXPECT_TRUE(table.styleSheet().isEmpty());
}

// The empty area under the words keeps the row stripes in the colours of the
// rows above, in Light and Dark Mode, with and without the Find highlight
// (a style sheet on the table). It turned light grey in Dark Mode once Find
// had set its style sheet.
TEST_F(DictionaryToolTest, EmptyRowsAreStripedLikeTheWords) {
  for (const bool dark : {false, true}) {
    for (const bool highlight : {false, true}) {
      SCOPED_TRACE(std::string(dark ? "dark" : "light") +
                   (highlight ? ", find highlight" : ""));
      SetDarkChrome(dark);
      // On macOS the item views get a palette of their own (here: the
      // stripe colour), different from the application palette.
      QPalette item_view_palette = qApp->palette();
      item_view_palette.setColor(QPalette::AlternateBase,
                                 dark ? QColor(0x22, 0x22, 0x22)
                                      : QColor(0xf1, 0xf2, 0xf2));
      qApp->setPalette(item_view_palette, "QAbstractItemView");
      // The application palette itself has another stripe colour, as the
      // macOS one has (#8e8e8e in Dark Mode).
      QPalette app_palette = qApp->palette();
      app_palette.setColor(QPalette::AlternateBase, QColor(0x8e, 0x8e, 0x8e));
      qApp->setPalette(app_palette);
      qApp->setPalette(item_view_palette, "QAbstractItemView");
      DictionaryContentTableWidget table(nullptr);
      table.setColumnCount(4);
      table.setRowCount(2);
      PopulateRow(&table, 0, QStringLiteral("あるふぁ"), QStringLiteral("仮語"));
      PopulateRow(&table, 1, QStringLiteral("べーた"), QStringLiteral("仮語"));
      table.setAlternatingRowColors(true);
      table.setShowGrid(false);
      table.setFrameStyle(QFrame::NoFrame);
      table.verticalHeader()->hide();
      table.horizontalHeader()->hide();
      table.verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
      table.verticalHeader()->setDefaultSectionSize(20);
      table.resize(400, 200);
      if (highlight) {
        table.setStyleSheet(QStringLiteral(
            "selection-background-color: #2d6a4f; selection-color: #ffffff;"));
      }
      table.show();
      QCoreApplication::processEvents();

      const QImage image = table.viewport()->grab().toImage();
      const int h = table.rowHeight(0);
      ASSERT_EQ(20, h);
      // Column 3 (the comment) is empty in every row, so these pixels are
      // the row background only.
      const int x = table.viewport()->width() - 10;
      const QColor word = image.pixelColor(x, h * 0 + h / 2);
      const QColor word_alternate = image.pixelColor(x, h * 1 + h / 2);
      ASSERT_NE(word.name(), word_alternate.name());
      for (int row = 2; row < 8; ++row) {
        const QColor empty = image.pixelColor(x, h * row + h / 2);
        EXPECT_EQ((row % 2 == 1 ? word_alternate : word).name().toStdString(),
                  empty.name().toStdString())
            << "empty row " << row;
      }
    }
  }
  // Setting the application palette drops the item view palette again, so
  // the later tests see the usual palette.
  SetDarkChrome(false);
  EXPECT_EQ(qApp->palette().color(QPalette::AlternateBase).name().toStdString(),
            qApp->palette("QAbstractItemView")
                .color(QPalette::AlternateBase)
                .name()
                .toStdString());
}

// BUG-12: ApplicationDeactivate delivered to qApp and multiple widgets must
// trigger OnDeactivate() (sync + save + reload) only once, and preserve user
// dictionary entries.
TEST_F(DictionaryToolTest, ApplicationDeactivateTriggersSingleReload) {
  DictionaryTool tool;
  ASSERT_TRUE(tool.IsAvailable());
  tool.show();
  QCoreApplication::processEvents();

  auto* table = tool.findChild<QTableWidget*>("dic_content_");
  ASSERT_NE(table, nullptr);
  ASSERT_GE(table->rowCount(), 1);
  // Enter a made-up word in the temporary profile.
  table->item(0, 0)->setText(QStringLiteral("てすと"));
  table->item(0, 1)->setText(QStringLiteral("試験語"));
  QCoreApplication::processEvents();

  server_.ping_count = 0;
  server_.reload_count = 0;

  // Simulate Qt delivering ApplicationDeactivate to qApp and top-level widgets
  // (DictionaryTool, FindDialog, ImportDialog).
  QEvent deactivate_event(QEvent::ApplicationDeactivate);
  QCoreApplication::sendEvent(qApp, &deactivate_event);
  QCoreApplication::sendEvent(&tool, &deactivate_event);
  for (QWidget* w : tool.findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
    QCoreApplication::sendEvent(w, &deactivate_event);
  }

  // Wait longer than the 200 ms single-shot delay.
  QEventLoop loop;
  QTimer::singleShot(350, &loop, &QEventLoop::quit);
  loop.exec();

  EXPECT_EQ(server_.ping_count, 1);
  EXPECT_EQ(server_.reload_count, 1);

  // Verify the made-up entry was saved cleanly and not lost or rewritten.
  UserDictionaryStorage verify_storage;
  ASSERT_TRUE(verify_storage.Load().ok());
  ASSERT_GE(verify_storage.dictionaries_size(), 1);
  ASSERT_GE(verify_storage.dictionaries(0).entries_size(), 1);
  EXPECT_EQ(verify_storage.dictionaries(0).entries(0).key(), "てすと");
  EXPECT_EQ(verify_storage.dictionaries(0).entries(0).value(), "試験語");

  tool.close();
}

// The owner may delete every dictionary. The file then holds none and is
// 0 bytes, so an empty file is a real state of the user dictionary (the word
// register window saves into it and says so).
TEST_F(DictionaryToolTest, DeletingTheLastDictionaryLeavesAnEmptyFile) {
  {
    DictionaryTool tool;
    ASSERT_TRUE(tool.IsAvailable());
    tool.show();
    QCoreApplication::processEvents();
    auto* list = tool.findChild<QListWidget*>("dic_list_");
    ASSERT_NE(list, nullptr);
    ASSERT_EQ(1, list->count());
    int questions = 0;
    QTimer::singleShot(0, [&] {
      if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
        ++questions;
        box->button(QMessageBox::Yes)->click();
      }
    });
    ASSERT_TRUE(QMetaObject::invokeMethod(&tool, "DeleteDictionary",
                                          Qt::DirectConnection));
    EXPECT_EQ(1, questions);
    EXPECT_EQ(0, list->count());
    tool.close();
  }
  UserDictionaryStorage storage;
  ASSERT_TRUE(storage.Load().ok());
  EXPECT_EQ(0, storage.dictionaries_size());
  const QString path = QString::fromStdString(std::string(storage.filename()));
  EXPECT_EQ(0, QFileInfo(path).size());
}

// BUG-15: Right-click context menus in DictionaryTool must not leak QMenu
// children on every invocation.
TEST_F(DictionaryToolTest, ContextMenusDoNotLeakQMenuInstances) {
  DictionaryTool tool;
  ASSERT_TRUE(tool.IsAvailable());
  tool.resize(640, 480);
  tool.show();
  QCoreApplication::processEvents();

  auto* table = tool.findChild<QTableWidget*>("dic_content_");
  auto* list = tool.findChild<QListWidget*>("dic_list_");
  ASSERT_NE(table, nullptr);
  ASSERT_NE(list, nullptr);
  ASSERT_GE(table->rowCount(), 1);
  ASSERT_GE(list->count(), 1);

  const int initial_menus = tool.findChildren<QMenu*>().size();
  const QPoint table_pt = table->visualItemRect(table->item(0, 0)).center();
  const QPoint list_pt = list->visualItemRect(list->item(0)).center();

  for (int i = 0; i < 3; ++i) {
    QTimer::singleShot(0, []() {
      if (QWidget* popup = qApp->activePopupWidget()) {
        popup->close();
      }
    });
    ASSERT_TRUE(QMetaObject::invokeMethod(
        &tool, "OnContextMenuRequestedForContent", Qt::DirectConnection,
        Q_ARG(QPoint, table_pt)));
    QCoreApplication::processEvents();

    QTimer::singleShot(0, []() {
      if (QWidget* popup = qApp->activePopupWidget()) {
        popup->close();
      }
    });
    ASSERT_TRUE(QMetaObject::invokeMethod(
        &tool, "OnContextMenuRequestedForList", Qt::DirectConnection,
        Q_ARG(QPoint, list_pt)));
    QCoreApplication::processEvents();
  }

  EXPECT_EQ(tool.findChildren<QMenu*>().size(), initial_menus);
  tool.close();
}

TEST_F(DictionaryToolTest, Snapshots) {
  const char* dir = getenv("OSHIRUKO_SNAPSHOT_DIR");
  if (dir == nullptr || *dir == '\0') {
    GTEST_SKIP() << "OSHIRUKO_SNAPSHOT_DIR is not set";
  }
  QDir().mkpath(QString::fromUtf8(dir));

  for (const char* language : {"en", "ja"}) {
    QTranslator translator;
    const bool loaded =
        translator.load(QString(":/dictionary_tool_%1.qm").arg(language));
    if (loaded) {
      qApp->installTranslator(&translator);
    }
    for (const bool dark : {false, true}) {
      SetDarkChrome(dark);
      QTableWidget table(3, 4);
      table.setHorizontalHeaderLabels({QStringLiteral("Reading"),
                                       QStringLiteral("Word"),
                                       QStringLiteral("Category"),
                                       QStringLiteral("Comment")});
      PopulateRow(&table, 0, QStringLiteral("おしるこ"),
                  QStringLiteral("お汁粉"));
      PopulateRow(&table, 1, QStringLiteral("てすと"),
                  QStringLiteral("検索対象"));
      PopulateRow(&table, 2, QStringLiteral("みほん"),
                  QStringLiteral("見本語"));
      table.resize(520, 200);
      table.setCurrentCell(0, 0);
      table.show();

      FindDialog dialog(&table, &table);
      dialog.show();
      QCoreApplication::processEvents();
      auto* query = dialog.findChild<QLineEdit*>("QuerylineEdit");
      auto* forward = dialog.findChild<QPushButton*>("FindForwardpushButton");
      ASSERT_NE(query, nullptr);
      ASSERT_NE(forward, nullptr);
      query->setText(QStringLiteral("検索"));
      forward->click();
      QCoreApplication::processEvents();

      const QString suffix = QStringLiteral("%1-%2")
                                 .arg(language)
                                 .arg(dark ? "dark" : "light");
      EXPECT_TRUE(table.grab().save(
          QStringLiteral("%1/find-table-%2.png").arg(dir).arg(suffix)));
      EXPECT_TRUE(dialog.grab().save(
          QStringLiteral("%1/find-dialog-%2.png").arg(dir).arg(suffix)));
      dialog.close();
      table.close();
    }
    if (loaded) {
      qApp->removeTranslator(&translator);
    }
  }
  SetDarkChrome(false);
}

// The status bar names the dictionary and counts its words, with the name
// first, for 0, 1 and 2 words in each UI language.
TEST_F(DictionaryToolTest, StatusBarNamesTheDictionaryAndCountsItsWords) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "dictionary_tool"});
    DictionaryTool tool;
    ASSERT_TRUE(tool.IsAvailable());
    tool.show();
    QCoreApplication::processEvents();

    auto* table = tool.findChild<QTableWidget*>("dic_content_");
    auto* list = tool.findChild<QListWidget*>("dic_list_");
    auto* status = tool.findChild<QStatusBar*>();
    ASSERT_NE(table, nullptr);
    ASSERT_NE(list, nullptr);
    ASSERT_NE(status, nullptr);
    ASSERT_NE(list->currentItem(), nullptr);
    const QString name = list->currentItem()->text();
    ASSERT_FALSE(name.isEmpty());

    const auto expected = [&](int count) {
      if (ui.japanese()) {
        return name + QStringLiteral(": 総数 %1 個").arg(count);
      }
      return name + (count == 1 ? QStringLiteral(": 1 entry")
                                : QStringLiteral(": %1 entries").arg(count));
    };

    table->setRowCount(0);
    ASSERT_TRUE(QMetaObject::invokeMethod(&tool, "UpdateUIStatus",
                                          Qt::DirectConnection));
    EXPECT_EQ(expected(0).toStdString(),
              status->currentMessage().toStdString());
    for (int count : {1, 2}) {
      ASSERT_TRUE(
          QMetaObject::invokeMethod(&tool, "AddWord", Qt::DirectConnection));
      ASSERT_EQ(count, table->rowCount());
      EXPECT_EQ(expected(count).toStdString(),
                status->currentMessage().toStdString());
    }
    tool.close();
  }
}

// Every visible string of the dictionary tool, its menus and the windows it
// opens is in the UI language: Japanese in the English UI or English in the
// Japanese UI fails.
TEST_F(DictionaryToolTest, EveryVisibleTextIsInTheUiLanguage) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const ScopedUiLanguage ui(language, {"tr", "dictionary_tool"});
    DictionaryTool tool;
    ASSERT_TRUE(tool.IsAvailable());
    tool.resize(640, 480);
    tool.show();
    QCoreApplication::processEvents();
    EXPECT_EQ(std::vector<std::string>(),
              FindTextInTheWrongLanguage(&tool, ui.japanese()))
        << "main window";

    auto* table = tool.findChild<QTableWidget*>("dic_content_");
    auto* list = tool.findChild<QListWidget*>("dic_list_");
    ASSERT_NE(table, nullptr);
    ASSERT_NE(list, nullptr);
    ASSERT_GE(table->rowCount(), 1);
    ASSERT_GE(list->count(), 1);
    table->setCurrentCell(0, 0);

    // The find window.
    for (FindDialog* find : tool.findChildren<FindDialog*>()) {
      find->show();
      QCoreApplication::processEvents();
      EXPECT_EQ(std::vector<std::string>(),
                FindTextInTheWrongLanguage(find, ui.japanese()))
          << "find";
      find->hide();
    }

    // A window opened by |open|, checked and closed again.
    const auto check_modal = [&](const char* what,
                                 const std::function<void()>& open) {
      std::vector<std::string> problems;
      bool opened = false;
      QTimer::singleShot(0, [&] {
        auto* window =
            qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (window == nullptr) {
          return;
        }
        opened = true;
        QCoreApplication::processEvents();
        problems = FindTextInTheWrongLanguage(window, ui.japanese());
        window->reject();
      });
      open();
      EXPECT_TRUE(opened) << what;
      EXPECT_EQ(std::vector<std::string>(), problems) << what;
    };
    check_modal("import as new", [&] {
      QMetaObject::invokeMethod(&tool, "ImportAndCreateDictionary",
                                Qt::DirectConnection);
    });
    check_modal("import to current", [&] {
      QMetaObject::invokeMethod(&tool, "ImportAndAppendDictionary",
                                Qt::DirectConnection);
    });
    int external_buttons = 0;
    for (QPushButton* button : tool.findChildren<QPushButton*>()) {
      if (button->text() == (ui.japanese()
                                 ? QStringLiteral("外部辞書の設定")
                                 : QStringLiteral("External Dictionaries"))) {
        ++external_buttons;
        check_modal("external dictionaries", [button] { button->click(); });
      }
    }
    EXPECT_EQ(1, external_buttons);

    // The context menus of the word list and of the dictionary list.
    const auto check_menu = [&](const char* what, const char* slot,
                                const QPoint& point) {
      std::vector<std::string> problems;
      bool opened = false;
      QTimer::singleShot(0, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
          return;
        }
        opened = true;
        problems = FindTextInTheWrongLanguage(menu, ui.japanese());
        menu->close();
      });
      ASSERT_TRUE(QMetaObject::invokeMethod(&tool, slot, Qt::DirectConnection,
                                            Q_ARG(QPoint, point)));
      QCoreApplication::processEvents();
      EXPECT_TRUE(opened) << what;
      EXPECT_EQ(std::vector<std::string>(), problems) << what;
    };
    check_menu("word menu", "OnContextMenuRequestedForContent",
               table->visualItemRect(table->item(0, 0)).center());
    check_menu("dictionary menu", "OnContextMenuRequestedForList",
               list->visualItemRect(list->item(0)).center());
    tool.close();
  }
}

}  // namespace
}  // namespace gui
}  // namespace mozc
