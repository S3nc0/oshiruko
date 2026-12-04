// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests for DictionaryCostDialog. Uses an injected QueryFn so no IPC or socket
// connection to any running Oshiruko server is ever made.

#include <QApplication>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <Qt>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>

#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "gui/base/util.h"
#include "gui/dictionary_cost_inspector/dictionary_cost_dialog.h"
#include "gui/dictionary_cost_inspector/query_client.h"
#include "testing/gunit.h"

namespace mozc::gui::cost_inspector {
namespace {

int g_argc = 1;
char g_arg0[] = "dictionary_cost_dialog_test";
char* g_argv[] = {g_arg0, nullptr};

class QtEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    if (getenv("QT_QPA_PLATFORM") == nullptr) {
      setenv("QT_QPA_PLATFORM", "offscreen", 1);
    }
    app_ = gui::GuiUtil::InitQt(g_argc, g_argv);
  }
  void TearDown() override { app_.reset(); }

 private:
  std::unique_ptr<QApplication> app_;
};

[[maybe_unused]] ::testing::Environment* const kQtEnvironment =
    ::testing::AddGlobalTestEnvironment(new QtEnvironment);

// BUG-16: Pressing Escape or calling reject() while a lookup worker is running
// must be blocked by the same busy guard as closeEvent().
TEST(DictionaryCostDialogTest, EscapeAndRejectBlockedWhileLookupRunning) {
  std::mutex mu;
  std::condition_variable cv;
  bool started = false;
  bool release = false;

  auto fake_query = [&](absl::string_view, uint32_t,
                        absl::Duration) -> QueryOutcome {
    std::unique_lock<std::mutex> lock(mu);
    started = true;
    cv.notify_all();
    cv.wait_for(lock, std::chrono::seconds(5), [&] { return release; });
    QueryOutcome out;
    out.status = QueryStatus::kOk;
    return out;
  };

  DictionaryCostDialog dialog(nullptr, fake_query);
  dialog.show();
  QCoreApplication::processEvents();
  ASSERT_TRUE(dialog.isVisible());

  auto* reading = dialog.findChild<QLineEdit*>();
  auto* search = dialog.findChild<QPushButton*>();
  ASSERT_NE(reading, nullptr);
  ASSERT_NE(search, nullptr);

  reading->setText(QStringLiteral("はし"));
  search->click();

  // Wait until the worker thread is actively running inside fake_query.
  {
    std::unique_lock<std::mutex> lock(mu);
    ASSERT_TRUE(
        cv.wait_for(lock, std::chrono::seconds(2), [&] { return started; }));
  }

  // First verify close() is blocked while busy.
  EXPECT_FALSE(dialog.close());
  EXPECT_TRUE(dialog.isVisible());

  // Now send a Qt-level Escape key event (never a native macOS key event).
  QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(&dialog, &esc);
  QCoreApplication::processEvents();
  EXPECT_TRUE(dialog.isVisible())
      << "Escape bypassed closeEvent() busy guard while lookup was active";

  // Also test direct reject() while busy.
  dialog.reject();
  QCoreApplication::processEvents();
  EXPECT_TRUE(dialog.isVisible())
      << "reject() bypassed closeEvent() busy guard while lookup was active";

  // Check that the busy status message is displayed.
  bool found_busy_msg = false;
  for (QLabel* label : dialog.findChildren<QLabel*>()) {
    if (label->text().contains(QStringLiteral("検索の完了後に閉じられます"))) {
      found_busy_msg = true;
      break;
    }
  }
  EXPECT_TRUE(found_busy_msg);

  // Release the worker and let QThread::finished propagate to OnFinished().
  {
    std::lock_guard<std::mutex> lock(mu);
    release = true;
    cv.notify_all();
  }
  for (int i = 0; i < 50 && !search->isEnabled(); ++i) {
    QEventLoop loop;
    QTimer::singleShot(10, &loop, &QEventLoop::quit);
    loop.exec();
  }
  ASSERT_TRUE(search->isEnabled());

  // Once idle, Escape / reject() closes the dialog cleanly.
  dialog.reject();
  QCoreApplication::processEvents();
  EXPECT_FALSE(dialog.isVisible());
  EXPECT_EQ(dialog.result(), QDialog::Rejected);
}

}  // namespace
}  // namespace mozc::gui::cost_inspector
