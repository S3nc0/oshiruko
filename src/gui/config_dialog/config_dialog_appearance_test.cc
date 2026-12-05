// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests of the Appearance page of the settings dialog. They open the real
// dialog offscreen (Qt's "offscreen" platform) with a fake settings server and
// a temporary profile: no window is shown, the user's settings are never read
// or written, and nothing is installed.
//
// With OSHIRUKO_SNAPSHOT_DIR set, the last test also draws the page to PNG
// files (light and dark, English and Japanese).

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPoint>
#include <QTimer>
#include <QScrollArea>
#include <QScrollBar>
#include <QLocale>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>
#include <QWheelEvent>
#include <QStyleHints>
#include <QTabBar>
#include <QTabWidget>
#include <cstdint>
#include <cstdlib>
#include <istream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "base/config_file_stream.h"
#include "client/client.h"
#include "client/client_interface.h"
#include "client/client_mock.h"
#include "config/config_handler.h"
#include "gui/base/ui_language_check.h"
#include "gui/base/util.h"
#include "gui/config_dialog/config_dialog.h"
#include "gui/config_dialog/dialog_teardown.h"
#include "gui/config_dialog/generic_table_editor.h"
#include "gui/config_dialog/oshiruko_window_preview.h"
#include "gui/config_dialog/roman_table_editor.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "protocol/renderer_style.pb.h"
#include "renderer/renderer_color_theme.h"
#include "renderer/renderer_material_theme.h"
#include "renderer/renderer_style_config.h"
#include "renderer/renderer_style_handler.h"
#include "google/protobuf/descriptor.h"
#include "google/protobuf/message.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

void InitConfigDialogResources() { Q_INIT_RESOURCE(qrc_config_dialog); }

namespace mozc {
namespace gui {
namespace {

using Config = config::Config;
using renderer::MaterialSeed;

// The settings server the dialog talks to: it keeps one Config.
struct FakeServer {
  Config stored;
  Config last_saved;
  int save_count = 0;
  bool check_version_result = true;
  bool launch_tool_result = true;
  int launch_tool_count = 0;
  std::string last_tool_mode;
  int clear_history_count = 0;
  int clear_prediction_count = 0;
  int clear_unused_prediction_count = 0;
};

class FakeClient : public client::ClientMock {
 public:
  explicit FakeClient(FakeServer* server) : server_(server) {}
  bool CheckVersionOrRestartServer() override {
    return server_->check_version_result;
  }
  bool GetConfig(Config* config) override {
    *config = server_->stored;
    return true;
  }
  commands::Output::ConfigUpdateResult CompareAndSetConfig(
      const Config&, const Config& config, Config* committed) override {
    server_->last_saved = config;
    server_->stored = config;
    ++server_->save_count;
    *committed = config;
    return commands::Output::CONFIG_UPDATE_SUCCESS;
  }
  bool ClearUserHistory() override {
    ++server_->clear_history_count;
    return true;
  }
  bool ClearUserPrediction() override {
    ++server_->clear_prediction_count;
    return true;
  }
  bool ClearUnusedUserPrediction() override {
    ++server_->clear_unused_prediction_count;
    return true;
  }
  bool LaunchTool(absl::string_view mode, absl::string_view) override {
    ++server_->launch_tool_count;
    server_->last_tool_mode = std::string(mode);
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
char g_arg0[] = "config_dialog_appearance_test";
char* g_argv[] = {g_arg0, nullptr};

// One QApplication for the whole run, shared by the tests of every page.
class QtEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    setenv("QT_QPA_PLATFORM", "offscreen", 1);
    InitConfigDialogResources();
    app_ = GuiUtil::InitQt(g_argc, g_argv);
  }
  void TearDown() override { app_.reset(); }

 private:
  std::unique_ptr<QApplication> app_;
};

[[maybe_unused]] ::testing::Environment* const kQtEnvironment =
    ::testing::AddGlobalTestEnvironment(new QtEnvironment);

class ConfigDialogAppearanceTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    TestWithTempUserProfile::SetUp();
    factory_ = std::make_unique<FakeClientFactory>(&server_);
    client::ClientFactory::SetClientFactory(factory_.get());
  }
  void TearDown() override {
    dialog_.reset();
    client::ClientFactory::SetClientFactory(nullptr);
    TestWithTempUserProfile::TearDown();
  }

  // Opens the dialog on |config| in the given UI language ("en" or "ja").
  void Open(const Config& config, const char* language = "en") {
    dialog_.reset();
    // Strings without a translation follow the default locale (the older
    // parts of the page): ScopedUiLanguage makes that the language asked for,
    // whatever the language list of the Mac is.
    ui_language_.reset();
    ui_language_.emplace(language,
                         QStringList{QStringLiteral("tr"),
                                     QStringLiteral("config_dialog"),
                                     QStringLiteral("keymap")});
    server_.stored = config;
    dialog_ = std::make_unique<ConfigDialog>();
  }

  template <typename T>
  T* Find(const char* name) const {
    T* widget = dialog_->findChild<T*>(QString::fromLatin1(name));
    EXPECT_NE(nullptr, widget) << name;
    return widget;
  }
  QSpinBox* Spin(const char* name) const { return Find<QSpinBox>(name); }
  QComboBox* Combo(const char* name) const { return Find<QComboBox>(name); }
  QCheckBox* Check(const char* name) const { return Find<QCheckBox>(name); }

  static void SelectData(QComboBox* combo, int data) {
    const int index = combo->findData(data);
    ASSERT_GE(index, 0);
    combo->setCurrentIndex(index);
  }

  QDialogButtonBox* Buttons() const {
    return Find<QDialogButtonBox>("configDialogButtonBox");
  }
  void PressOk() {
    const int before = server_.save_count;
    Buttons()->button(QDialogButtonBox::Ok)->click();
    ASSERT_EQ(before + 1, server_.save_count) << "OK did not save";
  }

  const renderer::CandidateWindowLook& CandidateLook() const {
    return static_cast<OshirukoWindowPreview*>(
               Find<QWidget>("candidateWindowAppearancePreview"))
        ->look();
  }

  FakeServer server_;
  std::unique_ptr<FakeClientFactory> factory_;
  // Declared before the dialog, which goes first.
  std::optional<ScopedUiLanguage> ui_language_;
  std::unique_ptr<ConfigDialog> dialog_;
};

// A profile with every field of the page set by hand, as an older profile
// that had been saved by the dialog would be.
Config OldProfile() {
  Config config;
  config.set_candidate_window_color_theme(Config::RENDERER_WINDOW_COLOR_LIGHT);
  config.set_suggest_window_color_theme(
      Config::RENDERER_WINDOW_COLOR_FOLLOW_CANDIDATE);
  config.set_candidate_window_custom_corner_radius(6);
  config.set_suggest_window_custom_corner_radius(6);
  config.set_candidate_window_opacity_percent(95);
  config.set_suggest_window_opacity_percent(95);
  config.set_oshiruko_theme_seed(Config::OSHIRUKO_SEED_BLUE);
  config.set_oshiruko_show_ai_label(false);
  config.set_oshiruko_show_usage_panel(false);
  return config;
}

// The settings the Appearance page owns, compared one by one.
void ExpectSameAppearance(const Config& want, const Config& got) {
  EXPECT_EQ(want.has_candidate_window_color_theme(),
            got.has_candidate_window_color_theme());
  EXPECT_EQ(want.candidate_window_color_theme(),
            got.candidate_window_color_theme());
  EXPECT_EQ(want.suggest_window_color_theme(), got.suggest_window_color_theme());
  EXPECT_EQ(want.has_candidate_window_custom_corner_radius(),
            got.has_candidate_window_custom_corner_radius());
  EXPECT_EQ(want.candidate_window_custom_corner_radius(),
            got.candidate_window_custom_corner_radius());
  EXPECT_EQ(want.has_suggest_window_custom_corner_radius(),
            got.has_suggest_window_custom_corner_radius());
  EXPECT_EQ(want.suggest_window_custom_corner_radius(),
            got.suggest_window_custom_corner_radius());
  EXPECT_EQ(want.has_candidate_window_opacity_percent(),
            got.has_candidate_window_opacity_percent());
  EXPECT_EQ(want.candidate_window_opacity_percent(),
            got.candidate_window_opacity_percent());
  EXPECT_EQ(want.has_suggest_window_opacity_percent(),
            got.has_suggest_window_opacity_percent());
  EXPECT_EQ(want.suggest_window_opacity_percent(),
            got.suggest_window_opacity_percent());
  EXPECT_EQ(want.has_oshiruko_theme_seed(), got.has_oshiruko_theme_seed());
  EXPECT_EQ(want.oshiruko_theme_seed(), got.oshiruko_theme_seed());
  EXPECT_EQ(want.has_oshiruko_show_ai_label(), got.has_oshiruko_show_ai_label());
  EXPECT_EQ(want.oshiruko_show_ai_label(), got.oshiruko_show_ai_label());
  EXPECT_EQ(want.has_oshiruko_show_usage_panel(),
            got.has_oshiruko_show_usage_panel());
  EXPECT_EQ(want.oshiruko_show_usage_panel(), got.oshiruko_show_usage_panel());
  EXPECT_EQ(want.has_candidate_window_custom_color_palette(),
            got.has_candidate_window_custom_color_palette());
  EXPECT_EQ(want.has_suggest_window_custom_color_palette(),
            got.has_suggest_window_custom_color_palette());
  EXPECT_EQ(want.candidate_window_custom_color_palette().SerializeAsString(),
            got.candidate_window_custom_color_palette().SerializeAsString());
  const auto& want_status = want.conversion_status_indicator_style();
  const auto& got_status = got.conversion_status_indicator_style();
  EXPECT_EQ(want_status.use_custom_colors(), got_status.use_custom_colors());
  EXPECT_EQ(want_status.mozc_color(), got_status.mozc_color());
  EXPECT_EQ(want_status.text_color(), got_status.text_color());
}

// The fields the Appearance page can write: the three windows, the Oshiruko
// switches and the conversion status indicator. The other tabs of the dialog
// write their own fields on every save, which is not under test here.
bool IsPageField(const std::string& name) {
  for (const char* prefix :
       {"candidate_window_", "suggest_window_", "ruby_window_", "oshiruko_",
        "conversion_status_indicator_style", "show_conversion_status_indicator",
        "use_dark_mode_candidate_window", "candidate_ruby_font_name"}) {
    if (name.rfind(prefix, 0) == 0) {
      return true;
    }
  }
  return false;
}

Config PageFields(const Config& config) {
  Config result = config;
  const google::protobuf::Descriptor* descriptor = Config::descriptor();
  const google::protobuf::Reflection* reflection = Config::GetReflection();
  for (int i = 0; i < descriptor->field_count(); ++i) {
    const google::protobuf::FieldDescriptor* field = descriptor->field(i);
    if (!IsPageField(std::string(field->name()))) {
      reflection->ClearField(&result, field);
    }
  }
  return result;
}

// The page fields of |got| are exactly those of |want|: no field added or
// changed, none dropped.
#define EXPECT_SAME_PAGE_FIELDS(want, got)                                 \
  EXPECT_EQ(PageFields(want).SerializeAsString(),                          \
            PageFields(got).SerializeAsString())                           \
      << "wanted:\n" << PageFields(want).DebugString() << "\ngot:\n"       \
      << PageFields(got).DebugString()

TEST_F(ConfigDialogAppearanceTest, AnOlderDarkModeProfileKeepsItsDarkTheme) {
  // Before the theme field existed, the dark look was a plain switch. The
  // dialog shows it as Dark and does not rewrite it as another theme.
  Config old;
  old.set_use_dark_mode_candidate_window(true);
  Open(old);
  EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_DARK,
            Combo("candidateWindowColorThemeComboBox")->currentData().toInt());
  PressOk();
  EXPECT_FALSE(server_.last_saved.has_candidate_window_color_theme());
  EXPECT_TRUE(server_.last_saved.use_dark_mode_candidate_window());
  EXPECT_TRUE(renderer::BuildCandidateWindowLook(
                  server_.last_saved, renderer::SystemColorTheme::kLight)
                  .dark);
}

// The dark look of an older profile is only in the dark-mode switch. Auto is
// the default theme, so it must still be written when it is chosen there:
// left out, the switch (now off) would make the window Light.
TEST_F(ConfigDialogAppearanceTest, AnOlderDarkModeProfileCanBeSwitchedToAuto) {
  for (const char* language : {"en", "ja"}) {
    Config old;
    old.set_use_dark_mode_candidate_window(true);
    Open(old, language);
    SelectData(Combo("candidateWindowColorThemeComboBox"),
               Config::RENDERER_WINDOW_COLOR_AUTO);
    PressOk();
    const Config saved = server_.last_saved;
    EXPECT_TRUE(saved.has_candidate_window_color_theme()) << language;
    EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_AUTO,
              saved.candidate_window_color_theme())
        << language;
    EXPECT_TRUE(renderer::BuildCandidateWindowLook(
                    saved, renderer::SystemColorTheme::kDark)
                    .dark)
        << language;
    EXPECT_FALSE(renderer::BuildCandidateWindowLook(
                     saved, renderer::SystemColorTheme::kLight)
                     .dark)
        << language;
    Open(saved, language);
    EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_AUTO,
              Combo("candidateWindowColorThemeComboBox")->currentData().toInt())
        << language;
  }
}

// An older profile has one font for all windows. A window font that is not
// stored shows that font, and choosing the system font (an empty name, the
// default) must store the empty name, or the shared font would come back.
TEST_F(ConfigDialogAppearanceTest, AnOlderSharedFontCanBeSetBackToTheSystemFont) {
  for (const char* name :
       {"candidateRubyFontComboBox", "rubyWindowFontNameComboBox"}) {
    Config old;
    old.set_candidate_ruby_font_name("Menlo");
    Open(old);
    QComboBox* combo = Combo(name);
    ASSERT_NE(nullptr, combo);
    EXPECT_EQ("Menlo", combo->currentData().toString().toStdString()) << name;
    const int system_font = combo->findData(QString());
    ASSERT_GE(system_font, 0) << name;
    combo->setCurrentIndex(system_font);
    PressOk();
    const Config saved = server_.last_saved;
    const bool ruby = std::string(name) == "rubyWindowFontNameComboBox";
    if (ruby) {
      EXPECT_TRUE(saved.has_ruby_window_font_name()) << name;
      EXPECT_EQ("", saved.ruby_window_font_name()) << name;
      EXPECT_FALSE(saved.has_candidate_window_font_name()) << name;
      EXPECT_EQ("Menlo", saved.candidate_ruby_font_name()) << name;
    } else {
      EXPECT_TRUE(saved.has_candidate_window_font_name()) << name;
      EXPECT_EQ("", saved.candidate_window_font_name()) << name;
      // The shared field follows the candidate font, so it goes; the ruby
      // window keeps the font it showed as its own.
      EXPECT_FALSE(saved.has_candidate_ruby_font_name()) << name;
      EXPECT_EQ("Menlo", saved.ruby_window_font_name()) << name;
    }
    Open(saved);
    EXPECT_EQ("", Combo(name)->currentData().toString().toStdString()) << name;
    EXPECT_EQ("Menlo",
              Combo(ruby ? "candidateRubyFontComboBox"
                         : "rubyWindowFontNameComboBox")
                  ->currentData()
                  .toString()
                  .toStdString())
        << name << ": the other window keeps its font";
  }
}

// What ~ConfigDialog does before its children go: after it, no control of the
// page may reach the dialog (here: its previews) any more.
TEST_F(ConfigDialogAppearanceTest, NoAppearanceControlReachesTheDialogAfterTeardown) {
  Open(Config());
  QSpinBox* radius = Spin("candidateWindowCornerRadiusSpinBox");
  ASSERT_NE(nullptr, radius);
  radius->setValue(20);
  // 20 at the Medium size (80 %).
  ASSERT_EQ(16u, CandidateLook().corner_radius) << "the preview follows";
  DisconnectChildrenFrom(dialog_.get());
  radius->setValue(24);
  EXPECT_EQ(16u, CandidateLook().corner_radius)
      << "a control still refreshes the preview of the dialog";
  const renderer::CandidateWindowLook before = CandidateLook();
  SelectData(Combo("oshirukoThemeSeedComboBox"), Config::OSHIRUKO_SEED_ORANGE);
  SelectData(Combo("oshirukoWindowSizeComboBox"),
             Config::OSHIRUKO_WINDOW_SIZE_LARGE);
  EXPECT_EQ(before.style.SerializeAsString(),
            CandidateLook().style.SerializeAsString());
  EXPECT_EQ(before.corner_radius, CandidateLook().corner_radius);
}

TEST_F(ConfigDialogAppearanceTest, TheLimitsAreThoseOfTheRenderer) {
  Open(Config());
  for (const char* name : {"candidateWindowCornerRadiusSpinBox"}) {
    EXPECT_EQ(4, Spin(name)->minimum()) << name;
    EXPECT_EQ(28, Spin(name)->maximum()) << name;
    EXPECT_EQ(16, Spin(name)->value()) << name;
  }
  for (const char* name : {"candidateWindowOpacityPercentSpinBox"}) {
    EXPECT_EQ(70, Spin(name)->minimum()) << name;
    EXPECT_EQ(100, Spin(name)->maximum()) << name;
    EXPECT_EQ(100, Spin(name)->value()) << name;
  }
  // The ruby window keeps its own limits.
  EXPECT_EQ(0, Spin("rubyWindowCornerRadiusSpinBox")->minimum());
  EXPECT_EQ(24, Spin("rubyWindowCornerRadiusSpinBox")->maximum());
  EXPECT_EQ(20, Spin("rubyWindowOpacityPercentSpinBox")->minimum());
}

TEST_F(ConfigDialogAppearanceTest, TheControlsShowTheStoredSettings) {
  Open(OldProfile());
  EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_LIGHT,
            Combo("candidateWindowColorThemeComboBox")->currentData().toInt());
  EXPECT_EQ(Config::OSHIRUKO_SEED_BLUE,
            Combo("oshirukoThemeSeedComboBox")->currentData().toInt());
  EXPECT_FALSE(Check("oshirukoShowAiLabelCheckBox")->isChecked());
  EXPECT_FALSE(Check("oshirukoShowUsagePanelCheckBox")->isChecked());
  EXPECT_EQ(6, Spin("candidateWindowCornerRadiusSpinBox")->value());
  EXPECT_EQ(95, Spin("candidateWindowOpacityPercentSpinBox")->value());
}

TEST_F(ConfigDialogAppearanceTest, OpeningTheDialogIsNotAChange) {
  Open(OldProfile());
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
}

TEST_F(ConfigDialogAppearanceTest, OkWithoutChangesKeepsTheSettings) {
  const Config original = OldProfile();
  Open(original);
  PressOk();
  ExpectSameAppearance(original, server_.last_saved);
}

TEST_F(ConfigDialogAppearanceTest, OkKeepsAnEmptyProfileEmpty) {
  Open(Config());
  PressOk();
  const Config empty;
  ExpectSameAppearance(empty, server_.last_saved);
  // Not only the fields compared above: no field of the page was added.
  EXPECT_SAME_PAGE_FIELDS(empty, server_.last_saved);
}

TEST_F(ConfigDialogAppearanceTest, ApplyWritesOnlyTheChangedField) {
  Open(Config());
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(20);
  auto* apply = Buttons()->button(QDialogButtonBox::Apply);
  ASSERT_TRUE(apply->isEnabled());
  const int before = server_.save_count;
  apply->click();
  ASSERT_EQ(before + 1, server_.save_count);
  Config want;
  want.set_candidate_window_custom_corner_radius(20);
  EXPECT_SAME_PAGE_FIELDS(want, server_.last_saved);
  // OK after Apply, with nothing more changed, adds nothing either.
  PressOk();
  EXPECT_SAME_PAGE_FIELDS(want, server_.last_saved);
}

// Every field the page writes, set to a value outside what its control can
// show (or to one the control rounds): an older profile.
Config OutOfRangeProfile() {
  Config config;
  config.set_candidate_window_size_percent(50);
  config.set_suggest_window_size_percent(400);
  config.set_ruby_window_size_percent(3);
  config.set_candidate_window_font_weight(450);
  config.set_suggest_window_font_weight(950);
  config.set_ruby_window_font_weight(30);
  config.set_candidate_window_font_name("Some Font That Is Not Installed");
  config.set_suggest_window_font_name("");
  config.set_candidate_ruby_font_name("Legacy Font");
  config.set_candidate_window_shadow_size(99);
  config.set_candidate_window_shadow_opacity_percent(500);
  config.set_candidate_window_shadow_angle_degrees(405);
  config.set_candidate_window_shadow_distance(90);
  config.set_suggest_window_shadow_size(99);
  config.set_suggest_window_shadow_opacity_percent(500);
  config.set_suggest_window_shadow_angle_degrees(720);
  config.set_suggest_window_shadow_distance(90);
  config.set_ruby_window_shadow_size(99);
  config.set_ruby_window_shadow_opacity_percent(500);
  config.set_ruby_window_shadow_angle_degrees(405);
  config.set_ruby_window_shadow_distance(90);
  config.set_ruby_window_custom_corner_radius(40);
  config.set_ruby_window_opacity_percent(5);
  config.set_ruby_window_horizontal_padding(500);
  config.set_ruby_window_vertical_padding(500);
  config.set_ruby_window_composition_gap(500);
  config.set_ruby_window_fixed_x_percent(500);
  config.set_ruby_window_fixed_y_percent(500);
  config.set_ruby_window_fixed_offset_x(-100000);
  config.set_ruby_window_fixed_offset_y(100000);
  config.set_ruby_window_fixed_wrap_width_percent(5);
  config.set_candidate_window_custom_corner_radius(4294967295u);
  config.set_suggest_window_custom_corner_radius(0);
  config.set_candidate_window_opacity_percent(4294967295u);
  config.set_suggest_window_opacity_percent(0);
  auto* status = config.mutable_conversion_status_indicator_style();
  status->set_width(5);
  status->set_height(500);
  status->set_font_size(1);
  status->set_corner_radius(500);
  status->set_border_width(500);
  status->set_opacity_percent(5);
  status->set_shadow_size(99);
  status->set_shadow_opacity_percent(500);
  status->set_shadow_angle_degrees(405);
  status->set_shadow_distance(500);
  status->set_offset_x(-100000);
  status->set_offset_y(100000);
  status->set_gap(500);
  config.mutable_ruby_window_custom_color_palette()->set_text_color(0x123456);
  config.mutable_candidate_window_custom_color_palette()->set_text_color(
      0x654321);
  return config;
}

TEST_F(ConfigDialogAppearanceTest, OkKeepsOldOutOfRangeValuesAsTheyAre) {
  const Config original = OutOfRangeProfile();
  Open(original);
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_SAME_PAGE_FIELDS(original, server_.last_saved);
}

TEST_F(ConfigDialogAppearanceTest, AChangedControlWritesOnlyItsOwnField) {
  // On an empty profile, one change adds exactly one field.
  struct Case {
    const char* spin;
    int value;
    void (*expect)(Config*);
  };
  const Case cases[] = {
      {"candidateWindowShadowSizeSpinBox", 12,
       [](Config* c) { c->set_candidate_window_shadow_size(12); }},
      {"candidateWindowShadowAngleDegreesSpinBox", 180,
       [](Config* c) { c->set_candidate_window_shadow_angle_degrees(180); }},
      {"rubyWindowCornerRadiusSpinBox", 12,
       [](Config* c) { c->set_ruby_window_custom_corner_radius(12); }},
      {"rubyWindowFixedOffsetXSpinBox", -5,
       [](Config* c) { c->set_ruby_window_fixed_offset_x(-5); }},
      {"candidateWindowSizePercentSpinBox", 120,
       [](Config* c) { c->set_candidate_window_size_percent(120); }},
      {"conversionStatusWidthSpinBox", 30,
       [](Config* c) {
         c->mutable_conversion_status_indicator_style()->set_width(30);
       }},
  };
  for (const Case& test : cases) {
    SCOPED_TRACE(test.spin);
    Open(Config());
    Spin(test.spin)->setValue(test.value);
    PressOk();
    Config want;
    test.expect(&want);
    EXPECT_SAME_PAGE_FIELDS(want, server_.last_saved);
  }
  // A combo box likewise.
  Open(Config());
  SelectData(Combo("candidateWindowFontWeightComboBox"), 700);
  PressOk();
  Config want;
  want.set_candidate_window_font_weight(700);
  EXPECT_SAME_PAGE_FIELDS(want, server_.last_saved);
}

TEST_F(ConfigDialogAppearanceTest, ValuesOutsideTheNewLimitsAreNotRewritten) {
  Config old;
  // Older versions allowed 0-24 px and 20-100 %.
  old.set_candidate_window_custom_corner_radius(2);
  old.set_suggest_window_custom_corner_radius(40);
  old.set_candidate_window_opacity_percent(30);
  old.set_suggest_window_opacity_percent(55);
  Open(old);
  // The controls show the nearest value inside the limits ...
  EXPECT_EQ(4, Spin("candidateWindowCornerRadiusSpinBox")->value());
  EXPECT_EQ(70, Spin("candidateWindowOpacityPercentSpinBox")->value());
  // ... and OK without a change does not turn that into the stored value.
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_EQ(2u, server_.last_saved.candidate_window_custom_corner_radius());
  EXPECT_EQ(40u, server_.last_saved.suggest_window_custom_corner_radius());
  EXPECT_EQ(30u, server_.last_saved.candidate_window_opacity_percent());
  EXPECT_EQ(55u, server_.last_saved.suggest_window_opacity_percent());

  // The renderer still draws these inside the limits (the radius 4 at the
  // Medium size is 3).
  const Config& saved = server_.last_saved;
  EXPECT_EQ(3u, renderer::BuildCandidateWindowLook(
                    saved, renderer::SystemColorTheme::kLight)
                    .corner_radius);
  EXPECT_EQ(70u, renderer::BuildCandidateWindowLook(
                     saved, renderer::SystemColorTheme::kLight)
                     .opacity_percent);
}

TEST_F(ConfigDialogAppearanceTest, OnlyTheChangedControlIsWritten) {
  Config old;
  old.set_candidate_window_custom_corner_radius(2);
  old.set_candidate_window_opacity_percent(30);
  Open(old);
  // Changing the radius writes the radius; the opacity, still shown clamped,
  // keeps its stored value.
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(20);
  EXPECT_TRUE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_EQ(20u, server_.last_saved.candidate_window_custom_corner_radius());
  EXPECT_EQ(30u, server_.last_saved.candidate_window_opacity_percent());
  EXPECT_FALSE(server_.last_saved.has_oshiruko_theme_seed());
  EXPECT_FALSE(server_.last_saved.has_oshiruko_show_ai_label());
}

TEST_F(ConfigDialogAppearanceTest, ChangesReachTheSavedSettings) {
  Open(Config());
  SelectData(Combo("candidateWindowColorThemeComboBox"),
             Config::RENDERER_WINDOW_COLOR_DARK);
  SelectData(Combo("oshirukoThemeSeedComboBox"), Config::OSHIRUKO_SEED_PURPLE);
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(24);
  Spin("candidateWindowOpacityPercentSpinBox")->setValue(80);
  Check("oshirukoShowAiLabelCheckBox")->setChecked(false);
  Check("oshirukoShowUsagePanelCheckBox")->setChecked(false);
  PressOk();
  const Config& saved = server_.last_saved;
  EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_DARK,
            saved.candidate_window_color_theme());
  EXPECT_EQ(Config::OSHIRUKO_SEED_PURPLE, saved.oshiruko_theme_seed());
  EXPECT_EQ(24u, saved.candidate_window_custom_corner_radius());
  EXPECT_EQ(80u, saved.candidate_window_opacity_percent());
  EXPECT_FALSE(saved.oshiruko_show_ai_label());
  EXPECT_FALSE(saved.oshiruko_show_usage_panel());
}

TEST_F(ConfigDialogAppearanceTest, TheSlidersFollowTheSpinBoxes) {
  Open(Config());
  auto* spin = Spin("candidateWindowCornerRadiusSpinBox");
  const auto sliders = dialog_->findChildren<QSlider*>();
  QSlider* radius_slider = nullptr;
  for (QSlider* slider : sliders) {
    if (slider->minimum() == 4 && slider->maximum() == 28) {
      radius_slider = slider;
    }
  }
  ASSERT_NE(nullptr, radius_slider);
  spin->setValue(9);
  EXPECT_EQ(9, radius_slider->value());
  radius_slider->setValue(25);
  EXPECT_EQ(25, spin->value());
}

TEST_F(ConfigDialogAppearanceTest, ResetReturnsToTheSpecDefaults) {
  // An older profile with the Mozkey shadows (5 px, 10 %, 45 degrees, 6).
  Config old = OldProfile();
  old.set_candidate_window_shadow_size(5);
  old.set_candidate_window_shadow_opacity_percent(10);
  old.set_candidate_window_shadow_angle_degrees(45);
  old.set_candidate_window_shadow_distance(6);
  old.set_suggest_window_shadow_size(5);
  old.set_suggest_window_shadow_opacity_percent(10);
  old.set_suggest_window_shadow_angle_degrees(45);
  old.set_suggest_window_shadow_distance(6);
  Open(old);
  auto* reset = dialog_->findChild<QPushButton*>("rendererAppearanceResetButton");
  ASSERT_NE(nullptr, reset);
  reset->click();
  EXPECT_EQ(Config::OSHIRUKO_SEED_GREEN,
            Combo("oshirukoThemeSeedComboBox")->currentData().toInt());
  EXPECT_TRUE(Check("oshirukoShowAiLabelCheckBox")->isChecked());
  EXPECT_TRUE(Check("oshirukoShowUsagePanelCheckBox")->isChecked());
  EXPECT_EQ(16, Spin("candidateWindowCornerRadiusSpinBox")->value());
  EXPECT_EQ(100, Spin("candidateWindowOpacityPercentSpinBox")->value());
  EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_AUTO,
            Combo("candidateWindowColorThemeComboBox")->currentData().toInt());

  // The shadows are those of a profile without the fields: the Config
  // defaults, not numbers of this file.
  const Config& defaults = Config::default_instance();
  EXPECT_EQ(8u, defaults.candidate_window_shadow_size());  // elevation 2
  EXPECT_EQ(static_cast<int>(defaults.candidate_window_shadow_size()),
            Spin("candidateWindowShadowSizeSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.candidate_window_shadow_opacity_percent()),
            Spin("candidateWindowShadowOpacityPercentSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.candidate_window_shadow_angle_degrees()),
            Spin("candidateWindowShadowAngleDegreesSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.candidate_window_shadow_distance()),
            Spin("candidateWindowShadowDistanceSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.ruby_window_shadow_size()),
            Spin("rubyWindowShadowSizeSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.ruby_window_shadow_opacity_percent()),
            Spin("rubyWindowShadowOpacityPercentSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.ruby_window_shadow_angle_degrees()),
            Spin("rubyWindowShadowAngleDegreesSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.ruby_window_shadow_distance()),
            Spin("rubyWindowShadowDistanceSpinBox")->value());

  // And what a profile gets after Reset and OK draws like a fresh profile.
  PressOk();
  const Config& saved = server_.last_saved;
  EXPECT_EQ(defaults.candidate_window_shadow_size(),
            saved.candidate_window_shadow_size());
  EXPECT_EQ(defaults.candidate_window_shadow_opacity_percent(),
            saved.candidate_window_shadow_opacity_percent());
  EXPECT_EQ(defaults.candidate_window_shadow_angle_degrees(),
            saved.candidate_window_shadow_angle_degrees());
  EXPECT_EQ(defaults.candidate_window_shadow_distance(),
            saved.candidate_window_shadow_distance());
  // The suggestion window is drawn like the candidate window; Reset leaves
  // the older suggestion fields as they were.
  EXPECT_EQ(5u, saved.suggest_window_shadow_size());
  EXPECT_EQ(6u, saved.suggest_window_shadow_distance());
  EXPECT_EQ(6u, saved.suggest_window_custom_corner_radius());
}

TEST_F(ConfigDialogAppearanceTest, TheSeedDoesNotApplyToTheCustomTheme) {
  Open(Config());
  auto* seed = Combo("oshirukoThemeSeedComboBox");
  EXPECT_TRUE(seed->isEnabled());
  SelectData(Combo("candidateWindowColorThemeComboBox"),
             Config::RENDERER_WINDOW_COLOR_CUSTOM);
  EXPECT_FALSE(seed->isEnabled());
  SelectData(Combo("candidateWindowColorThemeComboBox"),
             Config::RENDERER_WINDOW_COLOR_DARK);
  EXPECT_TRUE(seed->isEnabled());
}

TEST_F(ConfigDialogAppearanceTest, ThePreviewFollowsTheControls) {
  Open(Config());
  auto* theme = Combo("candidateWindowColorThemeComboBox");

  // Light and dark, every seed: the colours of the renderer's own table.
  const struct {
    Config::OshirukoThemeSeed value;
    MaterialSeed seed;
  } seeds[] = {
      {Config::OSHIRUKO_SEED_GREEN, MaterialSeed::kGreen},
      {Config::OSHIRUKO_SEED_TEAL, MaterialSeed::kTeal},
      {Config::OSHIRUKO_SEED_BLUE, MaterialSeed::kBlue},
      {Config::OSHIRUKO_SEED_PURPLE, MaterialSeed::kPurple},
      {Config::OSHIRUKO_SEED_ORANGE, MaterialSeed::kOrange},
  };
  for (const bool dark : {false, true}) {
    SelectData(theme, dark ? Config::RENDERER_WINDOW_COLOR_DARK
                           : Config::RENDERER_WINDOW_COLOR_LIGHT);
    for (const auto& entry : seeds) {
      SelectData(Combo("oshirukoThemeSeedComboBox"), entry.value);
      const auto& scheme = renderer::GetMaterialScheme(entry.seed, dark);
      const auto& look = CandidateLook();
      EXPECT_EQ(dark, look.dark);
      EXPECT_EQ(scheme.secondary_container,
                renderer::MaterialRgb(look.style.focused_background_color()));
      EXPECT_EQ(scheme.primary, renderer::MaterialRgb(look.style.primary_color()));
      EXPECT_EQ(scheme.tertiary_container,
                renderer::MaterialRgb(look.style.ai_label_background_color()));
      EXPECT_EQ(renderer::GetMaterialSurfaces(dark).container,
                renderer::MaterialRgb(
                    look.style.candidate_style().background_color()));
    }
  }

  // Corner radius and opacity, at the Large size, which draws the radius as
  // set.
  SelectData(Combo("oshirukoWindowSizeComboBox"),
             Config::OSHIRUKO_WINDOW_SIZE_LARGE);
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(28);
  Spin("candidateWindowOpacityPercentSpinBox")->setValue(70);
  EXPECT_EQ(28u, CandidateLook().corner_radius);
  EXPECT_EQ(70u, CandidateLook().opacity_percent);
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(4);
  EXPECT_EQ(4u, CandidateLook().corner_radius);

  // The two switches.
  EXPECT_TRUE(CandidateLook().style.show_ai_label());
  EXPECT_TRUE(CandidateLook().style.show_usage_panel());
  Check("oshirukoShowAiLabelCheckBox")->setChecked(false);
  Check("oshirukoShowUsagePanelCheckBox")->setChecked(false);
  EXPECT_FALSE(CandidateLook().style.show_ai_label());
  EXPECT_FALSE(CandidateLook().style.show_usage_panel());
}

TEST_F(ConfigDialogAppearanceTest, ThePreviewUsesTheFontWeightOfTheStyle) {
  Open(Config());
  auto* preview = static_cast<OshirukoWindowPreview*>(
      Find<QWidget>("candidateWindowAppearancePreview"));
  preview->resize(preview->sizeHint());
  const QImage regular = preview->grab().toImage();
  SelectData(Combo("candidateWindowFontWeightComboBox"), 900);
  EXPECT_EQ(900, CandidateLook().style.candidate_style().font_weight());
  const QImage black = preview->grab().toImage();
  EXPECT_NE(regular, black) << "the weight is not drawn";
  // The family of the style is used too: any family of the list but the
  // default one.
  SelectData(Combo("candidateWindowFontWeightComboBox"), 400);
  const QImage before = preview->grab().toImage();
  auto* font = Combo("candidateRubyFontComboBox");
  int other = -1;
  for (int i = 0; i < font->count() && other < 0; ++i) {
    if (!font->itemData(i).toString().isEmpty()) {
      other = i;
    }
  }
  ASSERT_GE(other, 0) << "the font list has only the default";
  font->setCurrentIndex(other);
  EXPECT_EQ(font->itemData(other).toString().toStdString(),
            CandidateLook().style.candidate_style().font_name());
  EXPECT_NE(before, preview->grab().toImage()) << "the family is not drawn";
}

TEST_F(ConfigDialogAppearanceTest, ThePreviewFollowsAPaletteChange) {
  Open(Config());
  auto* preview = static_cast<OshirukoWindowPreview*>(
      Find<QWidget>("candidateWindowAppearancePreview"));
  const renderer::CandidateWindowLook shown = preview->look();
  // Something else is on show, as after the system switched to another theme
  // (AUTO follows it) ...
  renderer::CandidateWindowLook other = shown;
  other.dark = !shown.dark;
  other.corner_radius = shown.corner_radius + 1;
  preview->SetLook(other);
  ASSERT_EQ(other.corner_radius, preview->look().corner_radius);
  // ... and the dialog is told about the palette: it draws the controls again.
  QEvent event(QEvent::PaletteChange);
  QCoreApplication::sendEvent(dialog_.get(), &event);
  EXPECT_EQ(shown.corner_radius, preview->look().corner_radius);
  EXPECT_EQ(shown.dark, preview->look().dark);
}

TEST_F(ConfigDialogAppearanceTest, ThePreviewIsWhatTheRendererDraws) {
  // Whatever the page shows is what the renderer builds from the saved
  // settings, so a change takes effect with the next renderer update and the
  // IME does not need a restart.
  Open(Config());
  const struct {
    Config::RendererWindowColorTheme theme;
    Config::OshirukoThemeSeed seed;
    int radius;
    int opacity;
    bool ai;
    bool usage;
  } cases[] = {
      {Config::RENDERER_WINDOW_COLOR_LIGHT, Config::OSHIRUKO_SEED_TEAL, 12, 90,
       true, true},
      {Config::RENDERER_WINDOW_COLOR_DARK, Config::OSHIRUKO_SEED_ORANGE, 28,
       70, false, true},
      {Config::RENDERER_WINDOW_COLOR_DARK, Config::OSHIRUKO_SEED_PURPLE, 4,
       100, true, false},
  };
  for (const auto& c : cases) {
    SelectData(Combo("candidateWindowColorThemeComboBox"), c.theme);
    SelectData(Combo("oshirukoThemeSeedComboBox"), c.seed);
    Spin("candidateWindowCornerRadiusSpinBox")->setValue(c.radius);
    Spin("candidateWindowOpacityPercentSpinBox")->setValue(c.opacity);
    Check("oshirukoShowAiLabelCheckBox")->setChecked(c.ai);
    Check("oshirukoShowUsagePanelCheckBox")->setChecked(c.usage);
    const renderer::RendererStyle previewed = CandidateLook().style;
    const uint32_t radius = CandidateLook().corner_radius;
    const uint32_t opacity = CandidateLook().opacity_percent;
    PressOk();

    // The renderer process reads the saved profile on its next update.
    ASSERT_TRUE(config::ConfigHandler::SetConfig(server_.last_saved));
    renderer::UpdateRendererStyleFromConfig(renderer::SystemColorTheme::kLight);
    using Type = renderer::RendererStyleHandler::RendererStyleType;
    renderer::RendererStyle drawn;
    ASSERT_TRUE(renderer::RendererStyleHandler::GetRendererStyleForWindowType(
        Type::kCandidate, &drawn));
    EXPECT_EQ(drawn.SerializeAsString(), previewed.SerializeAsString());
    EXPECT_EQ(radius, renderer::RendererStyleHandler::
                          GetCandidateWindowCornerRadius(Type::kCandidate));
    EXPECT_EQ(opacity,
              renderer::RendererStyleHandler::GetCandidateWindowEffectStyle(
                  Type::kCandidate)
                  .opacity_percent);
    // Reopen the dialog on the saved profile for the next case.
    Open(server_.stored);
  }
}

TEST_F(ConfigDialogAppearanceTest, TheCustomPaletteIsPreviewedAndKept) {
  Config config;
  config.set_candidate_window_color_theme(Config::RENDERER_WINDOW_COLOR_CUSTOM);
  auto* palette = config.mutable_candidate_window_custom_color_palette();
  palette->set_background_color(0x102030);
  palette->set_text_color(0xf0e0d0);
  palette->set_selected_background_color(0x405060);
  palette->set_selected_border_color(0x708090);
  Open(config);
  const auto& look = CandidateLook();
  EXPECT_EQ(0x102030u, renderer::MaterialRgb(
                           look.style.candidate_style().background_color()));
  EXPECT_EQ(0x405060u,
            renderer::MaterialRgb(look.style.focused_background_color()));
  EXPECT_EQ(0xf0e0d0u,
            renderer::MaterialRgb(look.style.focused_text_color()));
  // Pressing OK keeps the palette, and the base colour stays absent.
  PressOk();
  ExpectSameAppearance(config, server_.last_saved);
  EXPECT_FALSE(server_.last_saved.has_oshiruko_theme_seed());
}

TEST_F(ConfigDialogAppearanceTest, TheIndicatorColourSwitchIsNotFlippedByOk) {
  // The five colours at their defaults with the switch on, and one colour
  // changed with the switch off: both are kept as they are.
  for (const bool use_custom : {true, false}) {
    Config config;
    auto* status = config.mutable_conversion_status_indicator_style();
    status->set_use_custom_colors(use_custom);
    if (!use_custom) {
      status->set_mozc_color(0x123456);
    }
    Open(config);
    PressOk();
    EXPECT_EQ(use_custom,
              server_.last_saved.conversion_status_indicator_style()
                  .use_custom_colors());
    if (!use_custom) {
      EXPECT_EQ(0x123456u, server_.last_saved.conversion_status_indicator_style()
                               .mozc_color());
    }
  }
}

TEST_F(ConfigDialogAppearanceTest, TheTabIsCalledAppearance) {
  for (const auto& [language, title] :
       {std::pair<const char*, QString>{"en", QStringLiteral("Appearance")},
        {"ja", QString::fromUtf8("外観")}}) {
    Open(Config(), language);
    auto* tabs = Find<QTabWidget>("configDialogTabWidget");
    auto* page = Find<QWidget>("inputAppearanceTab");
    EXPECT_EQ(title, tabs->tabText(tabs->indexOf(page))) << language;
  }
}

// --- English tab -----------------------------------------------------------

// The three fields of the English tab, by number: the name prefix "english_"
// also matches english_input_exceptions of Japanese mode, which the tab must
// leave alone.
bool IsEnglishTabField(const google::protobuf::FieldDescriptor& field) {
  return field.number() == 5150 || field.number() == 5151 ||
         field.number() == 5152;
}

// The fields of the English tab.
Config EnglishFields(const Config& config) {
  Config result = config;
  const google::protobuf::Descriptor* descriptor = Config::descriptor();
  const google::protobuf::Reflection* reflection = Config::GetReflection();
  for (int i = 0; i < descriptor->field_count(); ++i) {
    const google::protobuf::FieldDescriptor* field = descriptor->field(i);
    if (!IsEnglishTabField(*field)) {
      reflection->ClearField(&result, field);
    }
  }
  return result;
}

// |config| without the fields of the tab.
Config WithoutEnglishFields(const Config& config) {
  Config result = config;
  const google::protobuf::Descriptor* descriptor = Config::descriptor();
  const google::protobuf::Reflection* reflection = Config::GetReflection();
  for (int i = 0; i < descriptor->field_count(); ++i) {
    const google::protobuf::FieldDescriptor* field = descriptor->field(i);
    if (IsEnglishTabField(*field)) {
      reflection->ClearField(&result, field);
    }
  }
  return result;
}

#define EXPECT_SAME_ENGLISH_FIELDS(want, got)                              \
  EXPECT_EQ(EnglishFields(want).SerializeAsString(),                       \
            EnglishFields(got).SerializeAsString())                        \
      << "wanted:\n" << EnglishFields(want).DebugString() << "\ngot:\n"    \
      << EnglishFields(got).DebugString()

// A profile that an older version of the tab (or a hand edit) left behind:
// every field set, the list with blank lines, a repeat and a trailing newline.
Config EnglishProfile() {
  Config config;
  config.set_english_suggestions(false);
  config.set_english_learn_words(true);
  config.set_english_direct_input_apps(
      "com.apple.Terminal\n\n  com.example.Editor  \ncom.apple.Terminal\n");
  return config;
}

std::string DefaultApps() {
  return Config::default_instance().english_direct_input_apps();
}

class ConfigDialogEnglishTest : public ConfigDialogAppearanceTest {
 protected:
  QCheckBox* Suggestions() const {
    return Check("englishSuggestionsCheckBox");
  }
  QCheckBox* Learn() const { return Check("englishLearnWordsCheckBox"); }
  QListWidget* AppList() const {
    return Find<QListWidget>("englishDirectInputAppsList");
  }
  QPushButton* Button(const char* name) const {
    return Find<QPushButton>(name);
  }
  QLabel* Message() const { return Find<QLabel>("englishAppsMessageLabel"); }

  QStringList Apps() const {
    QStringList apps;
    for (int i = 0; i < AppList()->count(); ++i) {
      apps << AppList()->item(i)->text();
    }
    return apps;
  }
  static QStringList Split(const std::string& apps) {
    QStringList result;
    for (const QString& line :
         QString::fromStdString(apps).split('\n', Qt::SkipEmptyParts)) {
      result << line.trimmed();
    }
    return result;
  }

  // Presses Add and types |text| into the new row, as the editor does when
  // the user finishes: the row changes, and a refused row goes away.
  void AddApp(const QString& text) {
    Button("englishAddAppButton")->click();
    QListWidgetItem* item = AppList()->item(AppList()->count() - 1);
    ASSERT_NE(nullptr, item);
    item->setText(text);
    QCoreApplication::processEvents();
  }
  void EditApp(int row, const QString& text) {
    AppList()->item(row)->setText(text);
    QCoreApplication::processEvents();
  }

  const Config& Saved() const { return server_.last_saved; }
};

TEST_F(ConfigDialogEnglishTest, TheTabFollowsTheAppearanceTab) {
  for (const auto& [language, title] :
       {std::pair<const char*, QString>{"en", QStringLiteral("English")},
        {"ja", QString::fromUtf8("英語")}}) {
    Open(Config(), language);
    auto* tabs = Find<QTabWidget>("configDialogTabWidget");
    const int appearance = tabs->indexOf(Find<QWidget>("inputAppearanceTab"));
    const int english = tabs->indexOf(Find<QWidget>("englishTab"));
    EXPECT_EQ(appearance + 1, english) << language;
    EXPECT_EQ(title, tabs->tabText(english)) << language;
  }
}

TEST_F(ConfigDialogEnglishTest, AFreshProfileShowsTheDefaults) {
  Open(Config());
  EXPECT_TRUE(Suggestions()->isChecked());
  EXPECT_FALSE(Learn()->isChecked());
  EXPECT_EQ(Split(DefaultApps()), Apps());
  EXPECT_EQ(9, Apps().size());
  EXPECT_TRUE(Find<QWidget>("englishDetailsWidget")->isEnabled());
  EXPECT_TRUE(Message()->isHidden());
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
}

TEST_F(ConfigDialogEnglishTest, TheControlsShowTheStoredSettings) {
  Open(EnglishProfile());
  EXPECT_FALSE(Suggestions()->isChecked());
  EXPECT_TRUE(Learn()->isChecked());
  // Blank lines, the repeat and the spaces are not shown.
  EXPECT_EQ((QStringList{"com.apple.Terminal", "com.example.Editor"}), Apps());
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
}

TEST_F(ConfigDialogEnglishTest, OkOnAnEmptyProfileWritesNothingOfTheTab) {
  Open(Config());
  PressOk();
  const Config empty;
  EXPECT_SAME_ENGLISH_FIELDS(empty, Saved());
  EXPECT_FALSE(Saved().has_english_suggestions());
  EXPECT_FALSE(Saved().has_english_direct_input_apps());
  EXPECT_FALSE(Saved().has_english_learn_words());
  // The whole message: saving the result again changes nothing.
  const std::string first = Saved().SerializeAsString();
  Open(Saved());
  PressOk();
  EXPECT_EQ(first, Saved().SerializeAsString());
}

TEST_F(ConfigDialogEnglishTest, OkOnAnOldProfileKeepsItAsItIs) {
  const Config original = EnglishProfile();
  Open(original);
  PressOk();
  // The raw text of the list stays, with its blank lines and its repeat.
  EXPECT_SAME_ENGLISH_FIELDS(original, Saved());
  EXPECT_EQ(original.english_direct_input_apps(),
            Saved().english_direct_input_apps());
  const std::string first = Saved().SerializeAsString();
  Open(Saved());
  PressOk();
  EXPECT_EQ(first, Saved().SerializeAsString());
}

TEST_F(ConfigDialogEnglishTest, OkKeepsEachOldProfileAsItIs) {
  // Profiles with one field, or one the default value written out.
  std::vector<Config> profiles;
  {
    Config config;
    config.set_english_suggestions(true);
    profiles.push_back(config);
  }
  {
    Config config;
    config.set_english_learn_words(false);
    profiles.push_back(config);
  }
  {
    Config config;
    config.set_english_direct_input_apps(DefaultApps() + "\n");
    profiles.push_back(config);
  }
  {
    Config config;
    config.set_english_direct_input_apps("");  // an empty list on purpose
    profiles.push_back(config);
  }
  {
    // Fields of other tabs set, the English ones absent.
    Config config = OldProfile();
    config.set_incognito_mode(true);
    profiles.push_back(config);
  }
  profiles.push_back(EnglishProfile());
  for (const Config& profile : profiles) {
    SCOPED_TRACE(profile.DebugString());
    // What the other tabs write for this profile, without the English fields.
    Open(WithoutEnglishFields(profile));
    PressOk();
    Config want = Saved();
    ASSERT_EQ(WithoutEnglishFields(want).SerializeAsString(),
              want.SerializeAsString());
    // The whole message with the tab is that, plus the stored English
    // fields, byte for byte: the tab adds, drops and changes nothing else.
    want.MergeFrom(EnglishFields(profile));
    Open(profile);
    PressOk();
    EXPECT_EQ(want.SerializeAsString(), Saved().SerializeAsString())
        << "wanted:\n" << want.DebugString() << "\ngot:\n"
        << Saved().DebugString();
    EXPECT_SAME_ENGLISH_FIELDS(profile, Saved());
    const std::string first = Saved().SerializeAsString();
    Open(Saved());
    PressOk();
    EXPECT_EQ(first, Saved().SerializeAsString());
  }
}

TEST_F(ConfigDialogEnglishTest, AChangeAndItsUndoIsNoChange) {
  Open(Config());
  Suggestions()->setChecked(false);
  EXPECT_TRUE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  Suggestions()->setChecked(true);
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_FALSE(Saved().has_english_suggestions());
}

TEST_F(ConfigDialogEnglishTest, AChangedControlWritesOnlyItsOwnField) {
  {
    SCOPED_TRACE("suggestions");
    Open(Config());
    Suggestions()->setChecked(false);
    PressOk();
    Config want;
    want.set_english_suggestions(false);
    EXPECT_SAME_ENGLISH_FIELDS(want, Saved());
  }
  {
    SCOPED_TRACE("learn");
    Open(Config());
    Learn()->setChecked(true);
    PressOk();
    Config want;
    want.set_english_learn_words(true);
    EXPECT_SAME_ENGLISH_FIELDS(want, Saved());
  }
  {
    SCOPED_TRACE("list");
    Open(Config());
    AddApp("com.example.Editor");
    PressOk();
    Config want;
    want.set_english_direct_input_apps(DefaultApps() + "\ncom.example.Editor");
    EXPECT_SAME_ENGLISH_FIELDS(want, Saved());
  }
  {
    SCOPED_TRACE("the other two keep their stored values");
    Open(EnglishProfile());
    Learn()->setChecked(false);
    PressOk();
    Config want = EnglishProfile();
    want.set_english_learn_words(false);
    EXPECT_SAME_ENGLISH_FIELDS(want, Saved());
  }
}

TEST_F(ConfigDialogEnglishTest, AppsAreAddedAndTrimmed) {
  Open(Config());
  AddApp("  com.example.Editor \t");
  ASSERT_EQ(10, Apps().size());
  EXPECT_EQ("com.example.Editor", Apps().last());
  EXPECT_TRUE(Message()->isHidden());
  PressOk();
  EXPECT_EQ(Split(DefaultApps() + "\ncom.example.Editor"),
            Split(Saved().english_direct_input_apps()));
  // No blank line, no spaces in the stored text.
  EXPECT_EQ(DefaultApps() + "\ncom.example.Editor",
            Saved().english_direct_input_apps());
}

TEST_F(ConfigDialogEnglishTest, EmptyAndWhitespaceEntriesAreRefused) {
  Open(Config());
  for (const char* text : {"", " ", "   \t  "}) {
    SCOPED_TRACE(text);
    AddApp(text);
    EXPECT_EQ(9, Apps().size());
    EXPECT_FALSE(Message()->isHidden());
  }
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_FALSE(Saved().has_english_direct_input_apps());
}

TEST_F(ConfigDialogEnglishTest, DuplicatesAreRefused) {
  Open(Config());
  AddApp("com.apple.Terminal");
  EXPECT_EQ(9, Apps().size());
  EXPECT_FALSE(Message()->isHidden());
  // Also with spaces around it.
  AddApp("  com.microsoft.VSCode ");
  EXPECT_EQ(9, Apps().size());
  // A valid one hides the message again.
  AddApp("com.example.Editor");
  EXPECT_EQ(10, Apps().size());
  EXPECT_TRUE(Message()->isHidden());
  // And a second one of that.
  AddApp("com.example.Editor");
  EXPECT_EQ(10, Apps().size());
}

TEST_F(ConfigDialogEnglishTest, AnEditedRowThatIsRefusedGoesBack) {
  Open(Config());
  const QStringList before = Apps();
  EditApp(1, "com.apple.Terminal");  // the first row's identifier
  EXPECT_EQ(before, Apps());
  EXPECT_FALSE(Message()->isHidden());
  EditApp(1, "   ");
  EXPECT_EQ(before, Apps());
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  // A good edit is kept, and written.
  EditApp(1, " com.example.Terminal2 ");
  EXPECT_EQ("com.example.Terminal2", Apps()[1]);
  EXPECT_TRUE(Message()->isHidden());
  PressOk();
  QStringList want = before;
  want[1] = "com.example.Terminal2";
  EXPECT_EQ(want, Split(Saved().english_direct_input_apps()));
  // Back to the old text: the same as the default, so the same list.
  Open(Saved());
  EditApp(1, before[1]);
  EXPECT_EQ(before, Apps());
}

TEST_F(ConfigDialogEnglishTest, ARowBeingTypedIsNotPartOfTheSetting) {
  Open(Config());
  Button("englishAddAppButton")->click();  // an empty row, in the editor
  ASSERT_EQ(10, AppList()->count());
  PressOk();
  EXPECT_FALSE(Saved().has_english_direct_input_apps());
}

// Closing the dialog while an app name is being typed: the editor commits its
// text while the dialog deletes its children, and the list emits itemChanged.
// The dialog's own handler must not run any more then (it did, on a dialog
// that was half gone, and the settings crashed).
TEST_F(ConfigDialogEnglishTest, ClosingWhileAnAppIsBeingEditedRunsNothingOfTheDialog) {
  for (const bool new_row : {false, true}) {
    SCOPED_TRACE(new_row ? "a new row" : "an existing row");
    Open(Config());
    dialog_->show();
    dialog_->activateWindow();
    Find<QTabWidget>("configDialogTabWidget")
        ->setCurrentWidget(Find<QWidget>("englishTab"));
    QCoreApplication::processEvents();
    QListWidgetItem* item = nullptr;
    if (new_row) {
      Button("englishAddAppButton")->click();
      item = AppList()->item(AppList()->count() - 1);
    } else {
      item = AppList()->item(1);
      AppList()->setCurrentItem(item);
      AppList()->editItem(item);
    }
    QCoreApplication::processEvents();
    auto* editor = qobject_cast<QLineEdit*>(
        AppList()->indexWidget(AppList()->indexFromItem(item)));
    ASSERT_NE(nullptr, editor) << "no editor open";
    editor->setFocus();
    editor->setText(QStringLiteral("com.example.Typed"));
    QCoreApplication::processEvents();
    ASSERT_EQ(editor, QApplication::focusWidget());

    // A watcher of the list that is not part of the dialog. It runs after the
    // dialog's own handler, which marks an accepted row with its text.
    int commits = 0;
    bool handled_by_dialog = false;
    QObject watcher;
    QObject::connect(AppList(), &QListWidget::itemChanged, &watcher,
                     [&](QListWidgetItem* changed) {
                       ++commits;
                       handled_by_dialog |=
                           changed->data(Qt::UserRole).toString() ==
                           QStringLiteral("com.example.Typed");
                     });
    dialog_.reset();
    EXPECT_GT(commits, 0)
        << "the editor did not commit while the dialog closed, so this test "
           "shows nothing";
    EXPECT_FALSE(handled_by_dialog);
  }
}

TEST_F(ConfigDialogEnglishTest, RemoveTakesTheSelectedRows) {
  Open(Config());
  auto* remove = Button("englishRemoveAppButton");
  EXPECT_FALSE(remove->isEnabled());
  AppList()->item(0)->setSelected(true);
  AppList()->item(2)->setSelected(true);
  EXPECT_TRUE(remove->isEnabled());
  const QStringList before = Apps();
  remove->click();
  QStringList want = before;
  want.removeAt(2);
  want.removeAt(0);
  EXPECT_EQ(want, Apps());
  EXPECT_FALSE(remove->isEnabled());
  EXPECT_TRUE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_EQ(want, Split(Saved().english_direct_input_apps()));
}

TEST_F(ConfigDialogEnglishTest, AnEmptyListIsKept) {
  Open(Config());
  AppList()->selectAll();
  Button("englishRemoveAppButton")->click();
  EXPECT_EQ(0, AppList()->count());
  PressOk();
  // Written as an empty list, which is not the default list.
  ASSERT_TRUE(Saved().has_english_direct_input_apps());
  EXPECT_EQ("", Saved().english_direct_input_apps());
  // And an empty list stays empty.
  const std::string first = Saved().SerializeAsString();
  Open(Saved());
  EXPECT_EQ(0, AppList()->count());
  PressOk();
  EXPECT_EQ(first, Saved().SerializeAsString());
}

TEST_F(ConfigDialogEnglishTest, RestoreDefaultsBringsBackTheDefaultList) {
  Config old;
  old.set_english_learn_words(true);
  old.set_english_direct_input_apps("com.apple.Terminal\ncom.example.Editor");
  Open(old);
  ASSERT_EQ(2, Apps().size());
  Button("englishRestoreAppsButton")->click();
  EXPECT_EQ(Split(DefaultApps()), Apps());
  // Only the list; the switches are as they were.
  EXPECT_TRUE(Suggestions()->isChecked());
  EXPECT_TRUE(Learn()->isChecked());
  EXPECT_TRUE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_EQ(DefaultApps(), Saved().english_direct_input_apps());
  EXPECT_TRUE(Saved().english_learn_words());
  EXPECT_FALSE(Saved().has_english_suggestions());
}

TEST_F(ConfigDialogEnglishTest, RestoreDefaultsOnTheDefaultsIsNoChange) {
  Open(Config());
  Button("englishRestoreAppsButton")->click();
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_FALSE(Saved().has_english_direct_input_apps());
}

TEST_F(ConfigDialogEnglishTest, TheListAndTheLearningFollowTheSwitch) {
  Open(Config());
  auto* details = Find<QWidget>("englishDetailsWidget");
  Suggestions()->setChecked(false);
  EXPECT_FALSE(details->isEnabled());
  EXPECT_FALSE(AppList()->isEnabled());
  EXPECT_FALSE(Learn()->isEnabled());
  EXPECT_FALSE(Button("englishAddAppButton")->isEnabled());
  EXPECT_FALSE(Button("englishRestoreAppsButton")->isEnabled());
  // The switch itself and the Reset button stay usable.
  EXPECT_TRUE(Suggestions()->isEnabled());
  EXPECT_TRUE(Button("englishResetButton")->isEnabled());
  Suggestions()->setChecked(true);
  EXPECT_TRUE(details->isEnabled());
  EXPECT_TRUE(Learn()->isEnabled());
  // A profile saved with the switch off opens with them grey.
  Open(EnglishProfile());
  EXPECT_FALSE(Find<QWidget>("englishDetailsWidget")->isEnabled());
  // The values behind the grey controls are kept.
  EXPECT_TRUE(Learn()->isChecked());
  PressOk();
  EXPECT_TRUE(Saved().english_learn_words());
}

TEST_F(ConfigDialogEnglishTest, ResetReturnsTheTabToAFreshProfile) {
  Config old = EnglishProfile();
  old.set_english_direct_input_apps("com.example.Editor");
  Open(old);
  Button("englishResetButton")->click();
  EXPECT_TRUE(Suggestions()->isChecked());
  EXPECT_FALSE(Learn()->isChecked());
  EXPECT_EQ(Split(DefaultApps()), Apps());
  EXPECT_TRUE(Find<QWidget>("englishDetailsWidget")->isEnabled());
  EXPECT_TRUE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  const Config& defaults = Config::default_instance();
  EXPECT_EQ(defaults.english_suggestions(), Saved().english_suggestions());
  EXPECT_EQ(defaults.english_learn_words(), Saved().english_learn_words());
  EXPECT_EQ(defaults.english_direct_input_apps(),
            Saved().english_direct_input_apps());
}

TEST_F(ConfigDialogEnglishTest, ResetOnAFreshProfileIsNoChange) {
  Open(Config());
  Button("englishResetButton")->click();
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_SAME_ENGLISH_FIELDS(Config(), Saved());
}

TEST_F(ConfigDialogEnglishTest, TheTabWritesNothingOutsideItsFields) {
  // Changing every control of the tab changes the English fields only: the
  // rest of the message is what an unchanged OK gives.
  Open(Config());
  PressOk();
  Config baseline = Saved();
  Open(Config());
  AddApp("com.example.Editor");
  Suggestions()->setChecked(false);
  Learn()->setChecked(true);
  PressOk();
  Config got = Saved();
  Config want = baseline;
  want.set_english_suggestions(false);
  want.set_english_learn_words(true);
  want.set_english_direct_input_apps(DefaultApps() + "\ncom.example.Editor");
  EXPECT_EQ(want.SerializeAsString(), got.SerializeAsString())
      << "wanted:\n" << want.DebugString() << "\ngot:\n" << got.DebugString();
}

TEST_F(ConfigDialogEnglishTest, TheTabLeavesTheJapaneseEnglishExceptionsAlone) {
  Config config;
  auto* exception = config.add_english_input_exceptions();
  exception->set_input("abc");
  exception->set_preferred("ABC");
  config.set_enable_english_input_exceptions(true);
  Open(config);
  Suggestions()->setChecked(false);
  PressOk();
  EXPECT_EQ(config.english_input_exceptions_size(),
            Saved().english_input_exceptions_size());
  EXPECT_TRUE(Saved().enable_english_input_exceptions());
  ASSERT_EQ(1, Saved().english_input_exceptions_size());
  EXPECT_EQ("abc", Saved().english_input_exceptions(0).input());
  // And the tab's own field list is the three of the tab.
  EXPECT_FALSE(IsEnglishTabField(
      *Config::descriptor()->FindFieldByName("english_input_exceptions")));
}

// A new row that is refused is removed by a queued call. Whatever happens to
// the list before that call runs must not matter: it used to hold a pointer to
// the row, which is gone after a rebuild of the list.
TEST_F(ConfigDialogEnglishTest, ARefusedRowIsRemovedSafelyAfterTheListChanged) {
  enum class Then { kRestoreDefaults, kReset, kRemoveAll, kRemoveTheRow };
  for (const Then then : {Then::kRestoreDefaults, Then::kReset,
                          Then::kRemoveAll, Then::kRemoveTheRow}) {
    SCOPED_TRACE(static_cast<int>(then));
    Open(Config());
    Button("englishAddAppButton")->click();
    QListWidgetItem* item = AppList()->item(AppList()->count() - 1);
    ASSERT_NE(nullptr, item);
    item->setText("   ");  // refused: the removal is queued, not yet run
    switch (then) {
      case Then::kRestoreDefaults:
        Button("englishRestoreAppsButton")->click();
        break;
      case Then::kReset:
        Button("englishResetButton")->click();
        break;
      case Then::kRemoveAll:
        AppList()->selectAll();
        Button("englishRemoveAppButton")->click();
        break;
      case Then::kRemoveTheRow:
        AppList()->clearSelection();
        AppList()->item(AppList()->count() - 1)->setSelected(true);
        Button("englishRemoveAppButton")->click();
        break;
    }
    QCoreApplication::processEvents();  // the queued call runs here
    QCoreApplication::processEvents();
    if (then == Then::kRemoveAll) {
      EXPECT_EQ(0, Apps().size());
    } else {
      EXPECT_EQ(Split(DefaultApps()), Apps());
    }
    // The dialog still works.
    PressOk();
  }
}

TEST_F(ConfigDialogEnglishTest, TheListIsGoneBeforeTheQueuedCallRuns) {
  // The whole dialog goes while a removal is queued.
  Open(Config());
  Button("englishAddAppButton")->click();
  AppList()->item(AppList()->count() - 1)->setText(" ");
  dialog_.reset();
  QCoreApplication::processEvents();
}

TEST_F(ConfigDialogEnglishTest, EscapeInTheEditorOfANewRowLeavesNoRow) {
  Open(Config());
  auto* tabs = Find<QTabWidget>("configDialogTabWidget");
  tabs->setCurrentIndex(tabs->indexOf(Find<QWidget>("englishTab")));
  dialog_->show();
  QCoreApplication::processEvents();
  for (int round = 0; round < 3; ++round) {
    Button("englishAddAppButton")->click();
    QCoreApplication::processEvents();
    ASSERT_EQ(10, AppList()->count()) << round;
    auto* editor = AppList()->findChild<QLineEdit*>();
    ASSERT_NE(nullptr, editor) << "no editor on the new row";
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(editor, &press);
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    EXPECT_EQ(9, AppList()->count()) << "a blank row stayed, round " << round;
  }
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_FALSE(Saved().has_english_direct_input_apps());
}

TEST_F(ConfigDialogEnglishTest, AddingAgainKeepsTheRowBeingTyped) {
  Open(Config());
  auto* tabs = Find<QTabWidget>("configDialogTabWidget");
  tabs->setCurrentIndex(tabs->indexOf(Find<QWidget>("englishTab")));
  dialog_->show();
  QCoreApplication::processEvents();
  Button("englishAddAppButton")->click();
  Button("englishAddAppButton")->click();
  QCoreApplication::processEvents();
  QCoreApplication::processEvents();
  // The first, empty row is gone; the second is the one being typed.
  ASSERT_EQ(10, AppList()->count());
  EXPECT_NE(nullptr, AppList()->findChild<QLineEdit*>());
  AppList()->item(9)->setText("com.example.Editor");
  QCoreApplication::processEvents();
  EXPECT_EQ("com.example.Editor", Apps().last());
}

TEST_F(ConfigDialogEnglishTest, RemoveFollowsTheSelectionAfterARebuild) {
  for (const char* button : {"englishRestoreAppsButton", "englishResetButton"}) {
    SCOPED_TRACE(button);
    Open(Config());
    AppList()->item(0)->setSelected(true);
    ASSERT_TRUE(Button("englishRemoveAppButton")->isEnabled());
    Button(button)->click();
    EXPECT_TRUE(AppList()->selectedItems().isEmpty());
    EXPECT_FALSE(Button("englishRemoveAppButton")->isEnabled());
  }
}

TEST_F(ConfigDialogEnglishTest, ApplyAfterAnUnrelatedChangeKeepsTheTab) {
  // A change on another tab, with the tab untouched: Apply writes that change
  // and none of the tab's fields, whatever the profile had.
  for (const Config& profile : {Config(), EnglishProfile()}) {
    SCOPED_TRACE(profile.DebugString());
    Open(profile);
    Check("incognitoModeCheckBox")->setChecked(true);
    auto* apply = Buttons()->button(QDialogButtonBox::Apply);
    ASSERT_TRUE(apply->isEnabled());
    const int before = server_.save_count;
    apply->click();
    ASSERT_EQ(before + 1, server_.save_count);
    EXPECT_TRUE(Saved().incognito_mode());
    EXPECT_SAME_ENGLISH_FIELDS(profile, Saved());
    EXPECT_FALSE(apply->isEnabled());
    // The dialog stays open and is usable: the tab still shows the profile.
    EXPECT_EQ(profile.english_suggestions(), Suggestions()->isChecked());
    EXPECT_EQ(profile.english_learn_words(), Learn()->isChecked());
    // A change of the tab after that is written, alone.
    Learn()->setChecked(!profile.english_learn_words());
    ASSERT_TRUE(apply->isEnabled());
    apply->click();
    Config want = profile;
    want.set_english_learn_words(!profile.english_learn_words());
    EXPECT_SAME_ENGLISH_FIELDS(want, Saved());
    EXPECT_TRUE(Saved().incognito_mode());
  }
}

TEST_F(ConfigDialogEnglishTest, TheDialogWideResetReturnsTheTab) {
  Open(EnglishProfile());
  // The question box of the reset is answered from the event loop it starts.
  QTimer::singleShot(100, [] {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
      if (auto* box = qobject_cast<QMessageBox*>(widget)) {
        box->button(QMessageBox::Ok)->click();
      }
    }
  });
  Button("resetToDefaultsButton")->click();
  EXPECT_TRUE(Suggestions()->isChecked());
  EXPECT_FALSE(Learn()->isChecked());
  EXPECT_EQ(Split(DefaultApps()), Apps());
  EXPECT_TRUE(Find<QWidget>("englishDetailsWidget")->isEnabled());
  EXPECT_FALSE(Button("englishRemoveAppButton")->isEnabled());
  EXPECT_TRUE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  // What a profile without the settings gives, and nothing written for it.
  EXPECT_FALSE(Saved().has_english_suggestions());
  EXPECT_FALSE(Saved().has_english_learn_words());
  EXPECT_FALSE(Saved().has_english_direct_input_apps());
}

TEST_F(ConfigDialogEnglishTest, TheTextIsInBothLanguages) {
  struct Text {
    const char* name;
    const char* english;
    const char* japanese;
  };
  const Text texts[] = {
      {"englishSuggestionsCheckBox", "English suggestions", "英語の候補"},
      {"englishLearnWordsCheckBox", "Learn my words", "自分の単語を学習する"},
      {"englishAddAppButton", "Add", "追加"},
      {"englishRemoveAppButton", "Remove", "削除"},
      {"englishRestoreAppsButton", "Restore defaults", "初期値に戻す"},
      {"englishResetButton", "Reset", "初期化"},
  };
  for (const char* language : {"en", "ja"}) {
    Open(Config(), language);
    for (const Text& text : texts) {
      const QString want = QString::fromUtf8(
          std::string(language) == "en" ? text.english : text.japanese);
      auto* button = dialog_->findChild<QAbstractButton*>(text.name);
      ASSERT_NE(nullptr, button) << text.name;
      EXPECT_EQ(want, button->text()) << language << " " << text.name;
    }
    // Every label of the tab is translated: no English text in Japanese,
    // no Japanese text in English.
    for (QLabel* label : Find<QWidget>("englishTab")->findChildren<QLabel*>()) {
      const QString shown = label->text();
      bool has_japanese = false;
      for (const QChar c : shown) {
        has_japanese |= c.unicode() >= 0x3040;
      }
      EXPECT_EQ(std::string(language) == "ja", has_japanese)
          << language << ": " << shown.toStdString();
    }
  }
}

// Whether the text of the widgets of |tab| is cut off: a label shorter than
// its wrapped text, or a button or check box narrower than its text.
std::vector<std::string> CutOffText(QWidget* tab) {
  std::vector<std::string> cut;
  for (QWidget* widget : tab->findChildren<QWidget*>()) {
    if (!widget->isVisibleTo(tab)) continue;
    const QString name = widget->objectName();
    if (auto* label = qobject_cast<QLabel*>(widget)) {
      if (label->text().isEmpty()) continue;
      const int width = label->width();
      const int needed = label->hasHeightForWidth()
                             ? label->heightForWidth(width)
                             : label->sizeHint().height();
      if (label->height() < needed ||
          (!label->wordWrap() && width < label->sizeHint().width())) {
        cut.push_back("label " + label->text().toStdString());
      }
    } else if (auto* button = qobject_cast<QAbstractButton*>(widget)) {
      if (widget->width() < widget->sizeHint().width()) {
        cut.push_back("button " + button->text().toStdString());
      }
    }
  }
  return cut;
}

TEST_F(ConfigDialogEnglishTest, NothingIsCutOffAtTheMinimumSize) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(Config(), language);
    auto* tabs = Find<QTabWidget>("configDialogTabWidget");
    tabs->setCurrentIndex(tabs->indexOf(Find<QWidget>("englishTab")));
    dialog_->show();
    QCoreApplication::processEvents();
    dialog_->resize(dialog_->minimumSizeHint());
    QCoreApplication::processEvents();
    auto* area = Find<QScrollArea>("englishScrollArea");
    EXPECT_FALSE(area->horizontalScrollBar()->isVisible())
        << "the tab needs a horizontal scroll bar at "
        << dialog_->width() << " px";
    EXPECT_TRUE(CutOffText(Find<QWidget>("englishTab")).empty())
        << dialog_->width() << " px";
    // The same with the longest content: the list message shown.
    Message()->show();
    QCoreApplication::processEvents();
    EXPECT_TRUE(CutOffText(Find<QWidget>("englishTab")).empty());
    dialog_->hide();
  }
}

// --- nothing that was not changed is written (every page) ------------------

// The fields |message| has, nested ones as "parent.child".
std::vector<std::string> FieldsOf(const google::protobuf::Message& message,
                                  const std::string& prefix = "") {
  std::vector<const google::protobuf::FieldDescriptor*> fields;
  message.GetReflection()->ListFields(message, &fields);
  std::vector<std::string> names;
  for (const auto* field : fields) {
    const std::string name = prefix + std::string(field->name());
    if (!field->is_repeated() &&
        field->cpp_type() ==
            google::protobuf::FieldDescriptor::CPPTYPE_MESSAGE) {
      for (const std::string& nested : FieldsOf(
               message.GetReflection()->GetMessage(message, field),
               name + ".")) {
        names.push_back(nested);
      }
    } else {
      names.push_back(name);
    }
  }
  return names;
}

// OK on a profile without any field writes no field: on the General page too
// (it wrote verbose_level, incognito_mode, presentation_mode, preedit_method,
// custom_keymap_table, punctuation_method and symbol_method, and more).
TEST_F(ConfigDialogAppearanceTest, OkOnAnEmptyProfileWritesNothing) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(Config(), language);
    PressOk();
    EXPECT_EQ(std::vector<std::string>(), FieldsOf(server_.last_saved));
  }
}

// A profile as the converter gives it, and one with only the seven fields at
// their defaults: OK stores each exactly as it was.
TEST_F(ConfigDialogAppearanceTest, OkKeepsAProfileAsItIs) {
  Config seven;
  seven.set_verbose_level(0);
  seven.set_incognito_mode(false);
  seven.set_presentation_mode(false);
  seven.set_preedit_method(Config::ROMAN);
  seven.set_custom_keymap_table("");
  seven.set_punctuation_method(Config::TOUTEN_KUTEN);
  seven.set_symbol_method(Config::CORNER_BRACKET_MIDDLE_DOT);
  for (const Config& profile :
       {seven, config::ConfigHandler::GetProductDefaultConfig()}) {
    Open(profile);
    PressOk();
    EXPECT_EQ(FieldsOf(profile), FieldsOf(server_.last_saved));
    EXPECT_EQ(profile.SerializeAsString(),
              server_.last_saved.SerializeAsString());
  }
}

// A changed control writes only its own field; a change and its undo writes
// nothing.
TEST_F(ConfigDialogAppearanceTest, AChangedGeneralControlWritesOnlyItsField) {
  Open(Config());
  Combo("punctuationsSettingComboBox")->setCurrentIndex(1);
  PressOk();
  EXPECT_EQ(std::vector<std::string>({"punctuation_method"}),
            FieldsOf(server_.last_saved));
  EXPECT_EQ(1, server_.last_saved.punctuation_method());

  Open(Config());
  Check("incognitoModeCheckBox")->setChecked(true);
  Check("presentationModeCheckBox")->setChecked(true);
  PressOk();
  EXPECT_EQ(std::vector<std::string>({"incognito_mode", "presentation_mode"}),
            FieldsOf(server_.last_saved));

  Open(Config());
  Check("incognitoModeCheckBox")->setChecked(true);
  Check("incognitoModeCheckBox")->setChecked(false);
  Combo("symbolsSettingComboBox")->setCurrentIndex(2);
  Combo("symbolsSettingComboBox")->setCurrentIndex(0);
  PressOk();
  EXPECT_EQ(std::vector<std::string>(), FieldsOf(server_.last_saved));
}

// --- the window shown while typing -------------------------------------------

// Japanese suggestions and predictions, and every list of English mode, are
// drawn in the suggestion window. It is drawn exactly like the conversion
// window: the section at the top of the page sets both, and the suggestion
// window has no settings of its own.

int ComboData(QComboBox* combo) { return combo->currentData().toInt(); }

QSlider* SliderWithRange(QWidget* root, int minimum, int maximum) {
  for (QSlider* slider : root->findChildren<QSlider*>()) {
    if (slider->minimum() == minimum && slider->maximum() == maximum) {
      return slider;
    }
  }
  return nullptr;
}

// The suggest_window_* fields of |config|, which older versions wrote.
Config SuggestionFields(const Config& config) {
  Config result = config;
  const google::protobuf::Descriptor* descriptor = Config::descriptor();
  const google::protobuf::Reflection* reflection = Config::GetReflection();
  for (int i = 0; i < descriptor->field_count(); ++i) {
    const google::protobuf::FieldDescriptor* field = descriptor->field(i);
    if (std::string(field->name()).rfind("suggest_window_", 0) != 0) {
      reflection->ClearField(&result, field);
    }
  }
  return result;
}

// A profile from an older version with a suggestion window unlike the
// candidate window in every field the old suggestion tab had.
Config StaleSuggestionProfile() {
  Config config;
  config.set_candidate_window_color_theme(Config::RENDERER_WINDOW_COLOR_LIGHT);
  config.set_suggest_window_color_theme(Config::RENDERER_WINDOW_COLOR_CUSTOM);
  config.mutable_suggest_window_custom_color_palette()->set_background_color(
      0xff0000);
  config.set_suggest_window_custom_corner_radius(5);
  config.set_suggest_window_opacity_percent(72);
  config.set_suggest_window_size_percent(150);
  config.set_suggest_window_font_weight(900);
  config.set_suggest_window_font_name("Some Other Font");
  config.set_suggest_window_shadow_size(0);
  config.set_suggest_window_shadow_opacity_percent(90);
  config.set_suggest_window_shadow_angle_degrees(270);
  config.set_suggest_window_shadow_distance(30);
  return config;
}

TEST_F(ConfigDialogAppearanceTest, TheSuggestionWindowHasNoSettingsOfItsOwn) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(StaleSuggestionProfile(), language);
    dialog_->show();
    QCoreApplication::processEvents();
    for (QTabWidget* tabs : dialog_->findChildren<QTabWidget*>()) {
      for (int i = 0; i < tabs->count(); ++i) {
        const QString title = tabs->tabText(i);
        EXPECT_NE(QStringLiteral("Suggestion window"), title);
        EXPECT_NE(QString::fromUtf8("サジェストウィンドウ"), title);
      }
    }
    for (const char* name :
         {"suggestWindowColorThemeComboBox", "suggestWindowCornerRadiusSpinBox",
          "suggestWindowOpacityPercentSpinBox",
          "suggestWindowSizePercentSpinBox", "suggestWindowFontNameComboBox",
          "suggestWindowFontWeightComboBox", "suggestWindowShadowSizeSpinBox",
          "suggestWindowAppearanceTab"}) {
      QWidget* widget = Find<QWidget>(name);
      ASSERT_NE(nullptr, widget);
      EXPECT_FALSE(widget->isVisibleTo(dialog_.get())) << name;
    }
    // One preview, at the top of the page.
    // The preview class has no Q_OBJECT, so findChildren cannot look it up.
    int previews = 0;
    for (QWidget* child : dialog_->findChildren<QWidget*>()) {
      if (dynamic_cast<OshirukoWindowPreview*>(child) != nullptr) ++previews;
    }
    EXPECT_EQ(1, previews);
    dialog_->hide();
  }
}

TEST_F(ConfigDialogAppearanceTest, OkKeepsTheOldSuggestionFieldsAsTheyAre) {
  const Config profile = StaleSuggestionProfile();
  Open(profile);
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_SAME_PAGE_FIELDS(profile, server_.last_saved);

  // A change at the top writes the candidate fields only.
  Open(profile);
  SelectData(Combo("candidateWindowColorThemeComboBox"),
             Config::RENDERER_WINDOW_COLOR_DARK);
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(24);
  Spin("candidateWindowOpacityPercentSpinBox")->setValue(80);
  PressOk();
  const Config& saved = server_.last_saved;
  EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_DARK,
            saved.candidate_window_color_theme());
  EXPECT_EQ(24u, saved.candidate_window_custom_corner_radius());
  EXPECT_EQ(80u, saved.candidate_window_opacity_percent());
  EXPECT_EQ(SuggestionFields(profile).SerializeAsString(),
            SuggestionFields(saved).SerializeAsString());

  // So does the Reset button of the page.
  Open(profile);
  Find<QPushButton>("rendererAppearanceResetButton")->click();
  PressOk();
  EXPECT_EQ(SuggestionFields(profile).SerializeAsString(),
            SuggestionFields(server_.last_saved).SerializeAsString());
}

TEST_F(ConfigDialogAppearanceTest, TheOldSuggestionFieldsChangeNothingDrawn) {
  const Config stale = StaleSuggestionProfile();
  // The same profile without the suggestion fields.
  Config clean;
  clean.set_candidate_window_color_theme(Config::RENDERER_WINDOW_COLOR_LIGHT);
  for (const renderer::SystemColorTheme system :
       {renderer::SystemColorTheme::kLight, renderer::SystemColorTheme::kDark}) {
    const renderer::CandidateWindowLook a =
        renderer::BuildCandidateWindowLook(stale, system);
    const renderer::CandidateWindowLook b =
        renderer::BuildCandidateWindowLook(clean, system);
    EXPECT_EQ(b.style.SerializeAsString(), a.style.SerializeAsString());
    EXPECT_EQ(b.corner_radius, a.corner_radius);
    EXPECT_EQ(b.opacity_percent, a.opacity_percent);
  }
}

// A settings server that keeps the settings in the profile's config file, as
// the converter does, and leaves this process's ConfigHandler alone. This
// process then plays a renderer that was started before the change: it still
// holds the old settings in memory.
class FileClient : public client::ClientMock {
 public:
  static Config Read() {
    Config config;
    std::unique_ptr<std::istream> stream = ConfigFileStream::OpenReadBinary(
        config::ConfigHandler::GetConfigFileNameForTesting());
    if (stream != nullptr) {
      config.ParseFromIstream(stream.get());
    }
    return config;
  }
  static bool Write(const Config& config) {
    return ConfigFileStream::AtomicUpdate(
        config::ConfigHandler::GetConfigFileNameForTesting(),
        config.SerializeAsString());
  }

  bool CheckVersionOrRestartServer() override { return true; }
  bool GetConfig(Config* config) override {
    *config = Read();
    return true;
  }
  commands::Output::ConfigUpdateResult CompareAndSetConfig(
      const Config& expected, const Config& config,
      Config* committed) override {
    if (Read().SerializeAsString() != expected.SerializeAsString()) {
      return commands::Output::CONFIG_UPDATE_CONFLICT;
    }
    if (!Write(config)) {
      return commands::Output::CONFIG_UPDATE_FAILED;
    }
    *committed = config;
    return commands::Output::CONFIG_UPDATE_SUCCESS;
  }
};

class FileClientFactory : public client::ClientFactoryInterface {
 public:
  std::unique_ptr<client::ClientInterface> NewClient() override {
    return std::make_unique<FileClient>();
  }
};

TEST_F(ConfigDialogAppearanceTest, ARunningRendererDrawsTheSavedLook) {
  using Handler = renderer::RendererStyleHandler;
  using Type = Handler::RendererStyleType;
  ASSERT_TRUE(FileClient::Write(Config()));
  config::ConfigHandler::Reload();
  renderer::UpdateRendererStyleFromConfig(renderer::SystemColorTheme::kLight);
  // 16 at the Medium size.
  ASSERT_EQ(13u, Handler::GetCandidateWindowCornerRadius(Type::kSuggestion));

  FileClientFactory file_factory;
  client::ClientFactory::SetClientFactory(&file_factory);
  Open(Config());
  SelectData(Combo("candidateWindowColorThemeComboBox"),
             Config::RENDERER_WINDOW_COLOR_DARK);
  SelectData(Combo("oshirukoThemeSeedComboBox"), Config::OSHIRUKO_SEED_PURPLE);
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(24);
  Spin("candidateWindowOpacityPercentSpinBox")->setValue(80);
  Check("oshirukoShowAiLabelCheckBox")->setChecked(false);
  Check("oshirukoShowUsagePanelCheckBox")->setChecked(false);
  Buttons()->button(QDialogButtonBox::Ok)->click();
  dialog_.reset();
  client::ClientFactory::SetClientFactory(factory_.get());

  // The file has the new settings; this process still has the old ones.
  const Config saved = FileClient::Read();
  EXPECT_EQ(24u, saved.candidate_window_custom_corner_radius());
  EXPECT_EQ(Config::OSHIRUKO_SEED_PURPLE, saved.oshiruko_theme_seed());
  EXPECT_FALSE(
      config::ConfigHandler::GetSharedConfig()->has_oshiruko_theme_seed());

  // The renderer's next update reads the file again and draws the new look in
  // both windows: the conversion window and the one shown while typing.
  renderer::UpdateRendererStyleFromConfig(renderer::SystemColorTheme::kLight);
  const renderer::CandidateWindowLook want = renderer::BuildCandidateWindowLook(
      *config::ConfigHandler::GetSharedConfig(),
      renderer::SystemColorTheme::kLight);
  EXPECT_TRUE(want.dark);
  for (const Type type : {Type::kCandidate, Type::kSuggestion}) {
    SCOPED_TRACE(type == Type::kSuggestion ? "suggestion" : "candidate");
    EXPECT_EQ(19u, Handler::GetCandidateWindowCornerRadius(type));  // 24
    EXPECT_EQ(80u, Handler::GetCandidateWindowEffectStyle(type).opacity_percent);
    renderer::RendererStyle drawn;
    ASSERT_TRUE(Handler::GetRendererStyleForWindowType(type, &drawn));
    EXPECT_EQ(want.style.SerializeAsString(), drawn.SerializeAsString());
    EXPECT_FALSE(drawn.show_ai_label());
    EXPECT_FALSE(drawn.show_usage_panel());
  }

  // Leave the defaults behind for the other tests.
  ASSERT_TRUE(FileClient::Write(Config()));
  config::ConfigHandler::Reload();
  renderer::UpdateRendererStyleFromConfig(renderer::SystemColorTheme::kLight);
}

// The converter's own settings store, with its checks and normalization, in
// the temporary profile: what the page saves is what the converter keeps, and
// what the dialog shows the next time it opens.
class ConverterClient : public client::ClientMock {
 public:
  bool CheckVersionOrRestartServer() override { return true; }
  bool GetConfig(Config* config) override {
    *config = config::ConfigHandler::GetCopiedConfig();
    return true;
  }
  commands::Output::ConfigUpdateResult CompareAndSetConfig(
      const Config& expected, const Config& config,
      Config* committed) override {
    switch (config::ConfigHandler::CompareAndSetConfig(expected, config,
                                                       committed)) {
      case config::ConfigHandler::UpdateResult::kSuccess:
        return commands::Output::CONFIG_UPDATE_SUCCESS;
      case config::ConfigHandler::UpdateResult::kConflict:
        return commands::Output::CONFIG_UPDATE_CONFLICT;
      case config::ConfigHandler::UpdateResult::kFailure:
        return commands::Output::CONFIG_UPDATE_FAILED;
    }
    return commands::Output::CONFIG_UPDATE_FAILED;
  }
};

class ConverterClientFactory : public client::ClientFactoryInterface {
 public:
  std::unique_ptr<client::ClientInterface> NewClient() override {
    return std::make_unique<ConverterClient>();
  }
};

TEST_F(ConfigDialogAppearanceTest, TheConverterKeepsWhatThePageSaves) {
  ASSERT_TRUE(FileClient::Write(Config()));
  config::ConfigHandler::Reload();
  ConverterClientFactory converter_factory;
  client::ClientFactory::SetClientFactory(&converter_factory);
  Open(Config());
  SelectData(Combo("candidateWindowColorThemeComboBox"),
             Config::RENDERER_WINDOW_COLOR_LIGHT);
  SelectData(Combo("oshirukoThemeSeedComboBox"), Config::OSHIRUKO_SEED_TEAL);
  Spin("candidateWindowCornerRadiusSpinBox")->setValue(6);
  Spin("candidateWindowOpacityPercentSpinBox")->setValue(85);
  Check("oshirukoShowAiLabelCheckBox")->setChecked(false);
  Check("oshirukoShowUsagePanelCheckBox")->setChecked(false);
  // Apply, then OK: the second save starts from the first one's result.
  Buttons()->button(QDialogButtonBox::Apply)->click();
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  Spin("candidateWindowShadowSizeSpinBox")->setValue(10);
  Buttons()->button(QDialogButtonBox::Ok)->click();
  EXPECT_FALSE(dialog_->isVisible());

  // Read back from the file, as after a restart of the converter.
  config::ConfigHandler::Reload();
  const Config stored = config::ConfigHandler::GetCopiedConfig();
  EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_LIGHT,
            stored.candidate_window_color_theme());
  EXPECT_EQ(Config::OSHIRUKO_SEED_TEAL, stored.oshiruko_theme_seed());
  EXPECT_EQ(6u, stored.candidate_window_custom_corner_radius());
  EXPECT_EQ(10u, stored.candidate_window_shadow_size());
  EXPECT_EQ(85u, stored.candidate_window_opacity_percent());
  EXPECT_FALSE(stored.has_suggest_window_custom_corner_radius());
  EXPECT_FALSE(stored.oshiruko_show_ai_label());
  EXPECT_FALSE(stored.oshiruko_show_usage_panel());

  // The next time the dialog opens it shows them.
  Open(Config());
  EXPECT_EQ(Config::RENDERER_WINDOW_COLOR_LIGHT,
            ComboData(Combo("candidateWindowColorThemeComboBox")));
  EXPECT_EQ(Config::OSHIRUKO_SEED_TEAL,
            ComboData(Combo("oshirukoThemeSeedComboBox")));
  EXPECT_EQ(6, Spin("candidateWindowCornerRadiusSpinBox")->value());
  EXPECT_EQ(10, Spin("candidateWindowShadowSizeSpinBox")->value());
  EXPECT_EQ(85, Spin("candidateWindowOpacityPercentSpinBox")->value());
  EXPECT_FALSE(Check("oshirukoShowAiLabelCheckBox")->isChecked());
  EXPECT_FALSE(Check("oshirukoShowUsagePanelCheckBox")->isChecked());
  // And OK without a change is no conflict and changes nothing.
  Buttons()->button(QDialogButtonBox::Ok)->click();
  EXPECT_FALSE(dialog_->isVisible());
  EXPECT_EQ(stored.SerializeAsString(),
            config::ConfigHandler::GetCopiedConfig().SerializeAsString());

  dialog_.reset();
  client::ClientFactory::SetClientFactory(factory_.get());
  ASSERT_TRUE(FileClient::Write(Config()));
  config::ConfigHandler::Reload();
}

// OK without a change, through the converter's own store, on a fresh profile
// and on a minimal one with a field of three pages: config1.db holds exactly
// the fields it held before (it used to get 91). The store's own metadata in
// general_config is not counted.
TEST_F(ConfigDialogAppearanceTest, OkWithoutAChangeAddsNoFieldToTheFile) {
  Config minimal;
  minimal.set_punctuation_method(Config::COMMA_PERIOD);  // General
  minimal.set_oshiruko_theme_seed(Config::OSHIRUKO_SEED_TEAL);  // Appearance
  minimal.set_english_suggestions(false);  // English
  // The two input switches that exclude each other. OK used to add the other
  // one's fields, and with them the whole profile as the converter fills it.
  Config direct_commit;
  direct_commit.set_use_direct_commit(true);
  Config direct_commit_keys = direct_commit;
  direct_commit_keys.set_direct_commit_key(Config::DIRECT_COMMIT_KUTEN);
  Config auto_conversion;
  auto_conversion.set_use_auto_conversion(true);
  Config auto_conversion_keys = auto_conversion;
  auto_conversion_keys.set_auto_conversion_key(
      Config::AUTO_CONVERSION_KUTEN);
  ConverterClientFactory converter_factory;
  client::ClientFactory::SetClientFactory(&converter_factory);
  for (const Config& profile :
       {Config(), minimal, direct_commit, direct_commit_keys, auto_conversion,
        auto_conversion_keys}) {
    for (const char* language : {"en", "ja"}) {
      SCOPED_TRACE(profile.ShortDebugString() + ", " + language);
      ASSERT_TRUE(FileClient::Write(profile));
      config::ConfigHandler::Reload();
      Open(Config(), language);
      Buttons()->button(QDialogButtonBox::Ok)->click();
      EXPECT_FALSE(dialog_->isVisible());

      Config stored = FileClient::Read();
      if (stored.has_general_config()) {
        config::GeneralConfig* general = stored.mutable_general_config();
        general->clear_config_version();
        general->clear_last_modified_time();
        general->clear_last_modified_product_version();
        general->clear_platform();
        if (general->ByteSizeLong() == 0) stored.clear_general_config();
      }
      EXPECT_EQ(FieldsOf(profile).size(), FieldsOf(stored).size());
      EXPECT_EQ(FieldsOf(profile), FieldsOf(stored));
      EXPECT_EQ(profile.SerializeAsString(), stored.SerializeAsString());
      dialog_.reset();
    }
  }
  client::ClientFactory::SetClientFactory(factory_.get());
  ASSERT_TRUE(FileClient::Write(Config()));
  config::ConfigHandler::Reload();
}

// --- wheel and trackpad scrolling ------------------------------------------

// Counts the wheel events the application delivers and stops a gesture that
// keeps coming back. The dialog used to forward a wheel event from a scroll
// bar to that scroll bar's own scroll area, which handed it back to the scroll
// bar, until the stack ran out (a crash on two-finger scrolling). Installed
// after the dialog's filter, this one runs first.
class WheelCounter : public QObject {
 public:
  static constexpr int kLimit = 64;
  WheelCounter() { qApp->installEventFilter(this); }
  ~WheelCounter() override { qApp->removeEventFilter(this); }
  void Reset() { count_ = 0; }
  int count() const { return count_; }

 protected:
  bool eventFilter(QObject*, QEvent* event) override {
    return event->type() == QEvent::Wheel && ++count_ > kLimit;
  }

 private:
  int count_ = 0;
};

void SendWheel(QWidget* target, Qt::ScrollPhase phase, QPoint pixel,
               QPoint angle) {
  const QPointF local = QRectF(target->rect()).center();
  QWheelEvent event(local, target->mapToGlobal(local), pixel, angle,
                    Qt::NoButton, Qt::NoModifier, phase, false);
  QCoreApplication::sendEvent(target, &event);
}

// One gesture downwards (|sign| -1) or upwards (+1): a mouse-wheel notch, or a
// two-finger trackpad swipe with its phases and momentum.
void Scroll(QWidget* target, bool trackpad, int sign = -1) {
  if (!trackpad) {
    SendWheel(target, Qt::NoScrollPhase, QPoint(), QPoint(0, 120 * sign));
    return;
  }
  SendWheel(target, Qt::ScrollBegin, QPoint(), QPoint());
  for (int i = 0; i < 3; ++i) {
    SendWheel(target, Qt::ScrollUpdate, QPoint(0, 40 * sign),
              QPoint(0, 120 * sign));
  }
  for (int i = 0; i < 2; ++i) {
    SendWheel(target, Qt::ScrollMomentum, QPoint(0, 20 * sign),
              QPoint(0, 60 * sign));
  }
  SendWheel(target, Qt::ScrollEnd, QPoint(), QPoint());
}

class ConfigDialogWheelTest : public ConfigDialogAppearanceTest {
 protected:
  // The dialog on screen (offscreen platform), short enough that the long
  // pages scroll.
  void OpenShown() {
    Open(Config());
    dialog_->show();
    dialog_->resize(dialog_->minimumSizeHint().width(), 420);
    QCoreApplication::processEvents();
    counter_ = std::make_unique<WheelCounter>();
  }
  void TearDown() override {
    counter_.reset();
    ConfigDialogAppearanceTest::TearDown();
  }
  QTabWidget* Tabs() const { return Find<QTabWidget>("configDialogTabWidget"); }
  QScrollBar* PageBar(const char* area) const {
    return Find<QScrollArea>(area)->verticalScrollBar();
  }
  // Sends a gesture and checks that it did not keep coming back.
  void ScrollChecked(QWidget* target, bool trackpad, int sign = -1) {
    counter_->Reset();
    Scroll(target, trackpad, sign);
    EXPECT_LE(counter_->count(), WheelCounter::kLimit)
        << "the wheel event re-entered itself on "
        << target->metaObject()->className() << " "
        << target->objectName().toStdString();
  }

  std::unique_ptr<WheelCounter> counter_;
};

TEST_F(ConfigDialogWheelTest, EveryScrollBarAndScrollAreaOnEveryPage) {
  OpenShown();
  QTabWidget* tabs = Tabs();
  for (int page = 0; page < tabs->count(); ++page) {
    tabs->setCurrentIndex(page);
    QCoreApplication::processEvents();
    SCOPED_TRACE(tabs->tabText(page).toStdString());
    for (const bool trackpad : {false, true}) {
      SCOPED_TRACE(trackpad ? "trackpad" : "mouse wheel");
      for (QScrollBar* bar : tabs->widget(page)->findChildren<QScrollBar*>()) {
        ScrollChecked(bar, trackpad);
        ScrollChecked(bar, trackpad, +1);
      }
      for (QAbstractScrollArea* area :
           tabs->widget(page)->findChildren<QAbstractScrollArea*>()) {
        // Where the crash reports start: the wheel reaches the viewport.
        ScrollChecked(area->viewport(), trackpad);
        ScrollChecked(area->viewport(), trackpad, +1);
      }
    }
  }
}

TEST_F(ConfigDialogWheelTest, TheScrollBarOfAPageStillScrolls) {
  OpenShown();
  Tabs()->setCurrentWidget(Find<QWidget>("inputAppearanceTab"));
  QCoreApplication::processEvents();
  QScrollBar* bar = PageBar("inputAppearanceScrollArea");
  ASSERT_GT(bar->maximum(), 0);
  for (const bool trackpad : {false, true}) {
    bar->setValue(0);
    ScrollChecked(bar, trackpad);
    EXPECT_GT(bar->value(), 0) << (trackpad ? "trackpad" : "mouse wheel");
    const int scrolled = bar->value();
    bar->setValue(0);
    ScrollChecked(Find<QScrollArea>("inputAppearanceScrollArea")->viewport(),
                  trackpad);
    EXPECT_EQ(scrolled, bar->value());
  }
}

TEST_F(ConfigDialogWheelTest, ControlsKeepTheirValueAndThePageScrolls) {
  OpenShown();
  QTabWidget* tabs = Tabs();
  int checked = 0;
  for (int page = 0; page < tabs->count(); ++page) {
    tabs->setCurrentIndex(page);
    QCoreApplication::processEvents();
    SCOPED_TRACE(tabs->tabText(page).toStdString());
    QWidget* tab = tabs->widget(page);
    std::vector<QWidget*> controls;
    for (QComboBox* combo : tab->findChildren<QComboBox*>()) {
      controls.push_back(combo);
    }
    for (QAbstractSpinBox* spin : tab->findChildren<QAbstractSpinBox*>()) {
      controls.push_back(spin);
    }
    for (QAbstractSlider* slider : tab->findChildren<QAbstractSlider*>()) {
      if (qobject_cast<QScrollBar*>(slider) == nullptr) {
        controls.push_back(slider);
      }
    }
    const auto value_of = [](QWidget* control) -> QString {
      if (auto* combo = qobject_cast<QComboBox*>(control)) {
        return QString::number(combo->currentIndex());
      }
      if (auto* spin = qobject_cast<QAbstractSpinBox*>(control)) {
        return spin->text();
      }
      return QString::number(qobject_cast<QAbstractSlider*>(control)->value());
    };
    for (QWidget* control : controls) {
      for (const bool trackpad : {false, true}) {
        for (const int sign : {-1, +1}) {
          const QString before = value_of(control);
          ScrollChecked(control, trackpad, sign);
          EXPECT_EQ(before.toStdString(), value_of(control).toStdString())
              << control->metaObject()->className() << " "
              << control->objectName().toStdString();
          ++checked;
        }
      }
    }
  }
  EXPECT_GT(checked, 100);

  // On the Appearance page the gesture scrolls the page instead: over the
  // base colour, over the opacity slider and over the radius number box.
  Tabs()->setCurrentWidget(Find<QWidget>("inputAppearanceTab"));
  QCoreApplication::processEvents();
  QScrollBar* bar = PageBar("inputAppearanceScrollArea");
  ASSERT_GT(bar->maximum(), 0);
  QWidget* section = Find<QWidget>("oshirukoAppearanceSection");
  for (QWidget* control :
       {static_cast<QWidget*>(Combo("oshirukoThemeSeedComboBox")),
        static_cast<QWidget*>(SliderWithRange(section, 70, 100)),
        static_cast<QWidget*>(Spin("candidateWindowCornerRadiusSpinBox"))}) {
    ASSERT_NE(nullptr, control);
    for (const bool trackpad : {false, true}) {
      bar->setValue(0);
      ScrollChecked(control, trackpad);
      EXPECT_GT(bar->value(), 0) << control->metaObject()->className();
    }
  }
}

TEST_F(ConfigDialogWheelTest, ControlsInsideAListOnAPageScrollTheList) {
  OpenShown();
  // A table of controls inside the Appearance page: a scroll area inside the
  // page's scroll area, like the editors item views create.
  auto* table = new QTableWidget(40, 3);
  table->setFixedHeight(160);
  std::vector<QComboBox*> combos;
  std::vector<QSpinBox*> spins;
  std::vector<QSlider*> sliders;
  for (int row = 0; row < table->rowCount(); ++row) {
    auto* combo = new QComboBox;
    combo->addItems({QStringLiteral("a"), QStringLiteral("b"),
                     QStringLiteral("c")});
    combo->setCurrentIndex(1);
    auto* spin = new QSpinBox;
    spin->setValue(5);
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setValue(50);
    table->setCellWidget(row, 0, combo);
    table->setCellWidget(row, 1, spin);
    table->setCellWidget(row, 2, slider);
    combos.push_back(combo);
    spins.push_back(spin);
    sliders.push_back(slider);
  }
  Find<QWidget>("inputAppearanceScrollAreaWidgetContents")
      ->layout()
      ->addWidget(table);
  Tabs()->setCurrentWidget(Find<QWidget>("inputAppearanceTab"));
  QCoreApplication::processEvents();
  QScrollBar* page_bar = PageBar("inputAppearanceScrollArea");
  QScrollBar* list_bar = table->verticalScrollBar();
  ASSERT_GT(list_bar->maximum(), 0);
  ASSERT_GT(page_bar->maximum(), 0);

  for (const bool trackpad : {false, true}) {
    SCOPED_TRACE(trackpad ? "trackpad" : "mouse wheel");
    for (QWidget* control : {static_cast<QWidget*>(combos[0]),
                             static_cast<QWidget*>(spins[0]),
                             static_cast<QWidget*>(sliders[0])}) {
      // The list scrolls, the page does not, the control keeps its value.
      list_bar->setValue(0);
      page_bar->setValue(0);
      ScrollChecked(control, trackpad);
      EXPECT_GT(list_bar->value(), 0) << control->metaObject()->className();
      EXPECT_EQ(0, page_bar->value());
    }
    // At the end of the list, the page takes the gesture over.
    list_bar->setValue(list_bar->maximum());
    page_bar->setValue(0);
    ScrollChecked(combos.back(), trackpad);
    EXPECT_EQ(list_bar->maximum(), list_bar->value());
    EXPECT_GT(page_bar->value(), 0);
    // The list's own scroll bar and viewport scroll it too.
    list_bar->setValue(0);
    ScrollChecked(list_bar, trackpad);
    EXPECT_GT(list_bar->value(), 0);
    list_bar->setValue(0);
    ScrollChecked(table->viewport(), trackpad);
    EXPECT_GT(list_bar->value(), 0);
  }
  for (int row = 0; row < table->rowCount(); ++row) {
    EXPECT_EQ(1, combos[row]->currentIndex());
    EXPECT_EQ(5, spins[row]->value());
    EXPECT_EQ(50, sliders[row]->value());
  }
}

// --- snapshots -------------------------------------------------------------

struct Variant {
  const char* name;
  Config::RendererWindowColorTheme theme;
  Config::OshirukoThemeSeed seed;
  int radius;
  int opacity;
  bool ai;
  bool usage;
  bool dark_chrome;
};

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
    palette.setColor(QPalette::Mid, QColor(0x5a, 0x5e, 0x58));
    palette.setColor(QPalette::Highlight, QColor(0x3b, 0x4b, 0x38));
    palette.setColor(QPalette::HighlightedText, QColor(0xd5, 0xe8, 0xcf));
    palette.setColor(QPalette::PlaceholderText, QColor(0x8c, 0x93, 0x88));
    // Greyed-out controls (a switch that is off) read as such.
    for (const QPalette::ColorRole role :
         {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
      palette.setColor(QPalette::Disabled, role, QColor(0x7a, 0x80, 0x76));
    }
    qApp->setPalette(palette);
  } else {
    qApp->setPalette(QPalette());
  }
}

TEST_F(ConfigDialogAppearanceTest, Snapshots) {
  const char* dir = getenv("OSHIRUKO_SNAPSHOT_DIR");
  if (dir == nullptr || *dir == '\0') {
    GTEST_SKIP() << "OSHIRUKO_SNAPSHOT_DIR is not set";
  }
  QDir().mkpath(QString::fromUtf8(dir));
  const Variant variants[] = {
      {"light", Config::RENDERER_WINDOW_COLOR_LIGHT,
       Config::OSHIRUKO_SEED_GREEN, 16, 100, true, true, false},
      {"dark", Config::RENDERER_WINDOW_COLOR_DARK, Config::OSHIRUKO_SEED_GREEN,
       16, 100, true, true, true},
      {"custom-palette", Config::RENDERER_WINDOW_COLOR_CUSTOM,
       Config::OSHIRUKO_SEED_GREEN, 16, 100, true, true, false},
      {"orange-light-radius4", Config::RENDERER_WINDOW_COLOR_LIGHT,
       Config::OSHIRUKO_SEED_ORANGE, 4, 100, true, true, false},
      {"purple-dark-radius28-opacity70", Config::RENDERER_WINDOW_COLOR_DARK,
       Config::OSHIRUKO_SEED_PURPLE, 28, 70, true, true, true},
      {"teal-light-no-ai-no-usage", Config::RENDERER_WINDOW_COLOR_LIGHT,
       Config::OSHIRUKO_SEED_TEAL, 16, 100, false, false, false},
  };
  for (const char* language : {"en", "ja"}) {
    for (const Variant& v : variants) {
      SetDarkChrome(v.dark_chrome);
      Config config;
      config.set_candidate_window_color_theme(v.theme);
      config.set_oshiruko_theme_seed(v.seed);
      config.set_candidate_window_custom_corner_radius(v.radius);
      config.set_candidate_window_opacity_percent(v.opacity);
      config.set_oshiruko_show_ai_label(v.ai);
      config.set_oshiruko_show_usage_panel(v.usage);
      if (v.theme == Config::RENDERER_WINDOW_COLOR_CUSTOM) {
        auto* palette = config.mutable_candidate_window_custom_color_palette();
        palette->set_background_color(0xfff4e0);
        palette->set_text_color(0x3a2a10);
        palette->set_selected_background_color(0xffd9a0);
        palette->set_selected_border_color(0xb26a00);
        palette->set_border_color(0xd9b98a);
        palette->set_shortcut_text_color(0x7a5a2a);
        palette->set_description_text_color(0x7a5a2a);
        palette->set_footer_text_color(0x7a5a2a);
      }
      Open(config, language);
      auto* tabs = Find<QTabWidget>("configDialogTabWidget");
      tabs->setCurrentIndex(tabs->indexOf(Find<QWidget>("inputAppearanceTab")));
      dialog_->resize(760, 940);
      dialog_->show();
      QCoreApplication::processEvents();

      const QString base = QStringLiteral("%1/appearance-%2-%3")
                               .arg(QString::fromUtf8(dir))
                               .arg(language)
                               .arg(v.name);
      // The whole dialog, as a user sees it.
      EXPECT_TRUE(dialog_->grab().save(base + QStringLiteral("-dialog.png")));
      // The section with the preview and its controls.
      auto* section = Find<QWidget>("oshirukoAppearanceSection");
      EXPECT_TRUE(section->grab().save(base + QStringLiteral(".png")));
      dialog_->hide();
    }
  }
  SetDarkChrome(false);
}

TEST_F(ConfigDialogEnglishTest, Snapshots) {
  const char* dir = getenv("OSHIRUKO_SNAPSHOT_DIR");
  if (dir == nullptr || *dir == '\0') {
    GTEST_SKIP() << "OSHIRUKO_SNAPSHOT_DIR is not set";
  }
  QDir().mkpath(QString::fromUtf8(dir));
  struct Variant {
    const char* name;
    bool dark;
    bool suggestions_off;
    bool minimum_size;
  };
  const Variant variants[] = {
      {"light", false, false, false},
      {"dark", true, false, false},
      {"light-suggestions-off", false, true, false},
      {"dark-suggestions-off", true, true, false},
      {"light-minimum-size", false, false, true},
      {"dark-minimum-size", true, false, true},
  };
  for (const char* language : {"en", "ja"}) {
    for (const Variant& v : variants) {
      SetDarkChrome(v.dark);
      Config config;
      if (v.suggestions_off) {
        config.set_english_suggestions(false);
        config.set_english_learn_words(true);
      }
      Open(config, language);
      auto* tabs = Find<QTabWidget>("configDialogTabWidget");
      tabs->setCurrentIndex(tabs->indexOf(Find<QWidget>("englishTab")));
      if (v.minimum_size) {
        dialog_->resize(dialog_->minimumSizeHint());
      } else {
        dialog_->resize(620, 640);
      }
      dialog_->show();
      QCoreApplication::processEvents();
      const QString file = QStringLiteral("%1/english-%2-%3.png")
                               .arg(QString::fromUtf8(dir))
                               .arg(language)
                               .arg(v.name);
      EXPECT_TRUE(dialog_->grab().save(file)) << file.toStdString();
      dialog_->hide();
    }
  }
  SetDarkChrome(false);
}

// かな pressed twice (macOS) stores only use_live_conversion with the real
// config code; the converter then hands the dialog its config, and the
// ライブ変換 switch shows the new value. With OSHIRUKO_SNAPSHOT_DIR set, the
// tab is drawn to PNG files (light and dark, English and Japanese).
TEST_F(ConfigDialogAppearanceTest, LiveConversionAfterKanaTwice) {
  // A sparse stored profile without the field (live conversion on by default).
  Config sparse;
  sparse.set_use_emoji_conversion(false);
  sparse.set_candidate_window_custom_corner_radius(12);
  ASSERT_TRUE(ConfigFileStream::AtomicUpdate(
      config::ConfigHandler::GetConfigFileNameForTesting(),
      sparse.SerializeAsString()));
  config::ConfigHandler::Reload();
  ASSERT_TRUE(config::ConfigHandler::GetSharedConfig()->use_live_conversion());

  const char* dir = getenv("OSHIRUKO_SNAPSHOT_DIR");
  const bool snapshots = dir != nullptr && *dir != '\0';
  if (snapshots) {
    QDir().mkpath(QString::fromUtf8(dir));
  }
  for (const bool on : {false, true}) {
    // What the input method sends after the second press.
    Config field;
    field.set_use_live_conversion(on);
    Config committed;
    ASSERT_EQ(config::ConfigHandler::CompareAndUpdateStoredFields(
                  *config::ConfigHandler::GetSharedConfig(), field, &committed),
              config::ConfigHandler::UpdateResult::kSuccess);
    EXPECT_EQ(committed.use_live_conversion(), on);
    // Only the one field was added to the stored file.
    std::unique_ptr<std::istream> is(ConfigFileStream::OpenReadBinary(
        config::ConfigHandler::GetConfigFileNameForTesting()));
    ASSERT_NE(is, nullptr);
    Config stored;
    ASSERT_TRUE(stored.ParseFromIstream(is.get()));
    Config expected = sparse;
    expected.set_use_live_conversion(on);
    EXPECT_EQ(stored.SerializeAsString(), expected.SerializeAsString());

    for (const char* language : {"en", "ja"}) {
      for (const bool dark : {false, true}) {
        if (!snapshots && (dark || std::string(language) == "ja")) {
          continue;
        }
        SetDarkChrome(dark);
        Open(*config::ConfigHandler::GetSharedConfig(), language);
        EXPECT_EQ(Check("liveConversionCheckBox")->isChecked(), on);
        if (snapshots) {
          auto* tabs = Find<QTabWidget>("configDialogTabWidget");
          tabs->setCurrentIndex(tabs->indexOf(Find<QWidget>("inputsupport_tab")));
          dialog_->resize(760, 940);
          dialog_->show();
          auto* check = Check("liveConversionCheckBox");
          auto* area = Find<QScrollArea>("inputSupportScrollArea");
          area->ensureWidgetVisible(check);
          QCoreApplication::processEvents();
          const QString file = QStringLiteral("%1/settings-%2-%3-live-%4.png")
                                   .arg(QString::fromUtf8(dir))
                                   .arg(language)
                                   .arg(dark ? "dark" : "light")
                                   .arg(on ? "on" : "off");
          EXPECT_TRUE(dialog_->grab().save(file)) << file.toStdString();
          dialog_->hide();
        }
      }
    }
  }
  SetDarkChrome(false);
}

// BUG-15: EditUserDictionary() must report an error when LaunchTool fails.
TEST_F(ConfigDialogAppearanceTest, EditUserDictionaryReportsLaunchFailure) {
  Open(Config());
  dialog_->show();
  QCoreApplication::processEvents();

  server_.launch_tool_result = false;
  int warnings = 0;
  QTimer::singleShot(0, [&]() {
    if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
      ++warnings;
      box->accept();
    }
  });
  ASSERT_TRUE(QMetaObject::invokeMethod(dialog_.get(), "EditUserDictionary",
                                        Qt::DirectConnection));
  QCoreApplication::processEvents();

  EXPECT_EQ(server_.launch_tool_count, 1);
  EXPECT_EQ(server_.last_tool_mode, "dictionary_tool");
  EXPECT_EQ(warnings, 1);
  dialog_->hide();
}

// BUG-15: ClearUserHistory / ClearUserPrediction / ClearUnusedUserPrediction
// must check CheckVersionOrRestartServer() before calling Clear* and show an
// error dialog when it fails.
TEST_F(ConfigDialogAppearanceTest, ClearHistoryChecksServerVersionBeforeClear) {
  Open(Config());
  dialog_->show();
  QCoreApplication::processEvents();

  server_.check_version_result = false;
  for (const char* slot :
       {"ClearUserHistory", "ClearUserPrediction", "ClearUnusedUserPrediction"}) {
    int critical_boxes = 0;
    QTimer driver;
    driver.setInterval(10);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
      auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget());
      if (box == nullptr) return;
      if (box->icon() == QMessageBox::Question) {
        if (auto* ok = box->button(QMessageBox::Ok)) {
          ok->click();
        } else {
          box->accept();
        }
      } else if (box->icon() == QMessageBox::Critical) {
        ++critical_boxes;
        box->accept();
      }
    });
    driver.start();
    ASSERT_TRUE(
        QMetaObject::invokeMethod(dialog_.get(), slot, Qt::DirectConnection));
    driver.stop();
    QCoreApplication::processEvents();
    EXPECT_EQ(critical_boxes, 1) << "Missing critical error dialog for " << slot;
  }

  EXPECT_EQ(server_.clear_history_count, 0);
  EXPECT_EQ(server_.clear_prediction_count, 0);
  EXPECT_EQ(server_.clear_unused_prediction_count, 0);
  dialog_->hide();
}

class TestTableEditorDialog : public GenericTableEditorDialog {
 public:
  explicit TestTableEditorDialog(size_t max_entries)
      : GenericTableEditorDialog(nullptr, 2), max_entries_(max_entries) {}

  void CallInsertItem() { InsertItem(); }
  void CallContextMenu(const QPoint& pos) { OnContextMenuRequested(pos); }
  QTableWidget* Table() { return mutable_table_widget(); }

 protected:
  QLatin1String GetDefaultFilename() const override {
    return QLatin1String("test.txt");
  }
  bool LoadFromStream(std::istream*) override { return true; }
  bool Update() override { return true; }
  size_t max_entry_size() const override { return max_entries_; }

 private:
  size_t max_entries_;
};

// BUG-15: GenericTableEditorDialog::InsertItem() must enforce max_entry_size()
// just like AddNewItem().
TEST_F(ConfigDialogAppearanceTest, GenericTableEditorInsertItemEnforcesMaxCap) {
  TestTableEditorDialog editor(/*max_entries=*/2);
  editor.show();
  QTableWidget* table = editor.Table();
  table->setRowCount(2);
  for (int r = 0; r < 2; ++r) {
    table->setItem(r, 0, new QTableWidgetItem(QString("k%1").arg(r)));
    table->setItem(r, 1, new QTableWidgetItem(QString("v%1").arg(r)));
  }
  table->setCurrentCell(0, 0);
  QCoreApplication::processEvents();

  int warnings = 0;
  QTimer::singleShot(0, [&]() {
    if (auto* box = qobject_cast<QMessageBox*>(qApp->activeModalWidget())) {
      ++warnings;
      box->accept();
    }
  });
  editor.CallInsertItem();
  QCoreApplication::processEvents();

  EXPECT_EQ(warnings, 1);
  EXPECT_EQ(table->rowCount(), 2);
  editor.close();
}

// BUG-15: GenericTableEditorDialog::OnContextMenuRequested() must not leak a
// QMenu child on every right-click.
TEST_F(ConfigDialogAppearanceTest, GenericTableEditorContextMenuDoesNotLeak) {
  TestTableEditorDialog editor(/*max_entries=*/10);
  editor.resize(400, 300);
  editor.show();
  QTableWidget* table = editor.Table();
  table->setRowCount(1);
  table->setItem(0, 0, new QTableWidgetItem(QStringLiteral("k0")));
  table->setItem(0, 1, new QTableWidgetItem(QStringLiteral("v0")));
  QCoreApplication::processEvents();

  const int initial_menus = editor.findChildren<QMenu*>().size();
  const QPoint pt = table->visualItemRect(table->item(0, 0)).center();
  for (int i = 0; i < 3; ++i) {
    QTimer::singleShot(0, []() {
      if (QWidget* popup = qApp->activePopupWidget()) {
        popup->close();
      }
    });
    editor.CallContextMenu(pt);
    QCoreApplication::processEvents();
  }

  EXPECT_EQ(editor.findChildren<QMenu*>().size(), initial_menus);
  editor.close();
}

// The Fullwidth/Halfwidth table is a part of the Apply decision like every
// other control.
TEST_F(ConfigDialogAppearanceTest, EditingTheCharacterFormTableEnablesApply) {
  Open(Config());
  auto* table = Find<QTableWidget>("characterFormEditor");
  ASSERT_NE(nullptr, table);
  QPushButton* apply = Buttons()->button(QDialogButtonBox::Apply);
  ASSERT_FALSE(apply->isEnabled());

  QTableWidgetItem* item = table->item(0, 2);
  ASSERT_NE(nullptr, item);
  const QString before = item->text();
  const QString other = before == QStringLiteral("Halfwidth")
                            ? QStringLiteral("Fullwidth")
                            : QStringLiteral("Halfwidth");
  // The way the dropdown delegate stores a choice.
  table->model()->setData(table->model()->index(0, 2), other, Qt::EditRole);
  QCoreApplication::processEvents();
  EXPECT_TRUE(apply->isEnabled());

  // Putting the old value back is no change any more.
  table->model()->setData(table->model()->index(0, 2), before, Qt::EditRole);
  QCoreApplication::processEvents();
  EXPECT_FALSE(apply->isEnabled());
}

// With OSHIRUKO_SNAPSHOT_DIR set, draws the Apply button before and after a
// change in the Fullwidth/Halfwidth table.
TEST_F(ConfigDialogAppearanceTest, CharacterFormSnapshots) {
  const char* dir = getenv("OSHIRUKO_SNAPSHOT_DIR");
  if (dir == nullptr || *dir == '\0') {
    GTEST_SKIP() << "OSHIRUKO_SNAPSHOT_DIR is not set";
  }
  QDir().mkpath(QString::fromUtf8(dir));
  Open(Config());
  auto* table = Find<QTableWidget>("characterFormEditor");
  ASSERT_NE(nullptr, table);
  auto* tabs = Find<QTabWidget>("configDialogTabWidget");
  for (int i = 0; i < tabs->count(); ++i) {
    if (tabs->widget(i)->isAncestorOf(table)) {
      tabs->setCurrentIndex(i);
    }
  }
  dialog_->resize(700, 700);
  dialog_->show();
  QCoreApplication::processEvents();
  for (QWidget* w = table->parentWidget(); w != nullptr; w = w->parentWidget()) {
    if (auto* area = qobject_cast<QScrollArea*>(w)) {
      area->ensureWidgetVisible(table);
      break;
    }
  }
  QCoreApplication::processEvents();
  const auto save = [&](const char* name) {
    const QString file =
        QStringLiteral("%1/%2.png").arg(QString::fromUtf8(dir)).arg(name);
    EXPECT_TRUE(dialog_->grab().save(file)) << file.toStdString();
  };
  save("character-form-1-before");
  QTableWidgetItem* item = table->item(0, 2);
  const QString other = item->text() == QStringLiteral("Halfwidth")
                            ? QStringLiteral("Fullwidth")
                            : QStringLiteral("Halfwidth");
  table->model()->setData(table->model()->index(0, 2), other, Qt::EditRole);
  QCoreApplication::processEvents();
  save("character-form-2-after-edit");
  dialog_->hide();
}


// --- the dialog's size, tab order and smaller controls ----------------------

// Shows the dialog and lets it lay itself out.
void ShowAndSettle(QDialog* dialog) {
  dialog->show();
  dialog->activateWindow();
  QApplication::processEvents();
}

// Every tab is visible in the tab bar, in English and in Japanese: no scroll
// arrows, the last tab (Misc) inside the bar. The English labels used to push
// Misc behind two arrows.
TEST_F(ConfigDialogAppearanceTest, EveryTabIsVisibleInTheTabBar) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(Config(), language);
    ShowAndSettle(dialog_.get());
    QTabWidget* tabs = Find<QTabWidget>("configDialogTabWidget");
    QTabBar* bar = tabs->tabBar();
    ASSERT_GT(bar->count(), 0);
    EXPECT_LE(bar->tabRect(bar->count() - 1).right(), bar->width() - 1);
    EXPECT_LE(bar->sizeHint().width(), bar->width());
    for (int i = 0; i < bar->count(); ++i) {
      EXPECT_TRUE(bar->rect().contains(bar->tabRect(i))) << i;
    }
  }
}

// No page of the dialog needs a horizontal scroll bar: each one fits the
// width of the dialog as it opens, in English and in Japanese. The English
// Advanced page was cut off on the right.
TEST_F(ConfigDialogAppearanceTest, NoPageNeedsAHorizontalScrollBar) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(Config(), language);
    ShowAndSettle(dialog_.get());
    QTabWidget* tabs = Find<QTabWidget>("configDialogTabWidget");
    for (int i = 0; i < tabs->count(); ++i) {
      tabs->setCurrentIndex(i);
      QApplication::processEvents();
      int areas = 0;
      for (QScrollArea* area :
           tabs->widget(i)->findChildren<QScrollArea*>()) {
        if (!area->isVisible()) continue;
        ++areas;
        EXPECT_EQ(0, area->horizontalScrollBar()->maximum())
            << tabs->widget(i)->objectName().toStdString() << " "
            << area->objectName().toStdString();
      }
      EXPECT_GT(areas, 0) << i;
    }
  }
}

// Tab walks the General page from top to bottom, every control once.
TEST_F(ConfigDialogAppearanceTest, TabWalksTheGeneralPageTopToBottom) {
  const std::vector<std::string> want = {
      "inputModeComboBox",          "punctuationsSettingComboBox",
      "symbolsSettingComboBox",     "yenSignComboBox",
      "spaceCharacterFormComboBox", "selectionShortcutModeComboBox",
      "numpadCharacterFormComboBox", "keymapSettingComboBox",
      "editKeymapButton",           "romanTablePresetComboBox",
      "editRomanTableButton"};
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(Config(), language);
    ShowAndSettle(dialog_.get());
    QTabWidget* tabs = Find<QTabWidget>("configDialogTabWidget");
    QWidget* page = Find<QWidget>("basicTab");
    tabs->setCurrentWidget(page);
    QApplication::processEvents();
    // The controls of the page in the order Tab reaches them.
    std::vector<std::string> got;
    QWidget* start = tabs->tabBar();
    for (QWidget* w = start->nextInFocusChain(); w != start;
         w = w->nextInFocusChain()) {
      if (page->isAncestorOf(w) && w->isVisible() && w->isEnabled() &&
          (w->focusPolicy() & Qt::TabFocus) &&
          qobject_cast<QScrollArea*>(w) == nullptr) {
        got.push_back(w->objectName().toStdString());
      }
    }
    EXPECT_EQ(want, got);
    // And they are where the order says: each one lower, or on the same row
    // and further right.
    for (size_t i = 1; i < want.size(); ++i) {
      const QPoint a =
          Find<QWidget>(want[i - 1].c_str())->mapTo(page, QPoint(0, 0));
      const QPoint b = Find<QWidget>(want[i].c_str())->mapTo(page, QPoint(0, 0));
      EXPECT_TRUE(b.y() > a.y() + 4 || (std::abs(b.y() - a.y()) <= 4 &&
                                        b.x() > a.x()))
          << want[i - 1] << " then " << want[i];
    }
  }
}

// A click on the text under Secret mode toggles it once; another button or a
// disabled checkbox does nothing. The text used to toggle twice per click
// (no change).
TEST_F(ConfigDialogAppearanceTest, ClickingTheSecretModeTextTogglesItOnce) {
  Open(Config());
  ShowAndSettle(dialog_.get());
  Find<QTabWidget>("configDialogTabWidget")
      ->setCurrentWidget(Find<QWidget>("privacyTab"));
  QApplication::processEvents();
  QLabel* text = Find<QLabel>("incognitoModeMessage");
  QCheckBox* box = Check("incognitoModeCheckBox");
  const auto click = [text](Qt::MouseButton button) {
    const QPointF at = QPointF(text->rect().center());
    const QPointF global = QPointF(text->mapToGlobal(text->rect().center()));
    QMouseEvent press(QEvent::MouseButtonPress, at, global, button, button,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(text, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, global, button,
                        Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(text, &release);
  };
  ASSERT_FALSE(box->isChecked());
  click(Qt::LeftButton);
  EXPECT_TRUE(box->isChecked());
  click(Qt::LeftButton);
  EXPECT_FALSE(box->isChecked());
  click(Qt::RightButton);
  EXPECT_FALSE(box->isChecked());
  box->setEnabled(false);
  click(Qt::LeftButton);
  EXPECT_FALSE(box->isChecked());
}

// The feedback manager (Advanced, Manage...) shows the auto-block and reading
// length rules as they are on the page, also before Apply.
TEST_F(ConfigDialogAppearanceTest, TheFeedbackManagerShowsTheRulesOnThePage) {
  struct Expected {
    const char* language;
    const char* rules_marker;
    const char* auto_block;
    const char* length;
  };
  for (const Expected& expected :
       {Expected{"en", "auto-block", "at 4 or more rejections and 60 % or more",
                 "from 5 characters"},
        Expected{"ja", "自動ブロック", "最低拒否 4 回 / 60 %",
                 "5 文字以上"}}) {
    Config stored;
    stored.set_use_zenz_feedback_recording(true);
    stored.set_use_zenz_feedback_reuse(true);
    stored.set_use_zenz_auto_block_rejected_correction(true);
    stored.set_zenz_auto_block_reject_threshold(1);
    stored.set_zenz_auto_block_minimum_reject_percentage(80);
    stored.set_use_zenz_feedback_min_key_length(true);
    stored.set_zenz_feedback_min_key_length(7);
    Open(stored, expected.language);
    ShowAndSettle(dialog_.get());
    QSpinBox* threshold = Spin("zenzFeedbackAutoBlockRejectThresholdSpinBox");
    QSpinBox* percentage =
        Spin("zenzFeedbackAutoBlockMinimumRejectPercentageSpinBox");
    QSpinBox* length = Spin("zenzFeedbackMinKeyLengthSpinBox");
    threshold->setValue(4);
    percentage->setValue(60);
    length->setValue(5);
    ASSERT_EQ(4, threshold->value());
    ASSERT_EQ(60, percentage->value());
    ASSERT_EQ(5, length->value());

    QString footer;
    const QString marker = QString::fromUtf8(expected.rules_marker);
    QTimer::singleShot(0, [&footer, &marker] {
      QWidget* manager = QApplication::activeModalWidget();
      ASSERT_NE(nullptr, manager);
      for (QLabel* label : manager->findChildren<QLabel*>()) {
        if (label->text().contains(marker)) {
          footer = label->text();
        }
      }
      static_cast<QDialog*>(manager)->reject();
    });
    QPushButton* manage = Find<QPushButton>("editZenzFeedbackButton");
    ASSERT_TRUE(manage->isEnabled());
    manage->click();
    EXPECT_TRUE(footer.contains(QString::fromUtf8(expected.auto_block)))
        << expected.language << ": " << footer.toStdString();
    EXPECT_TRUE(footer.contains(QString::fromUtf8(expected.length)))
        << expected.language << ": " << footer.toStdString();
    // Nothing was saved by opening it.
    EXPECT_EQ(0, server_.save_count) << expected.language;
  }
}

// The window size: Medium on an untouched profile, which OK leaves
// unstored; each size is saved, shown again, and previewed as the renderer
// draws it.
TEST_F(ConfigDialogAppearanceTest, WindowSizeIsMediumOnAnUntouchedProfile) {
  for (const char* language : {"en", "ja"}) {
    Open(Config(), language);
    QComboBox* size = Combo("oshirukoWindowSizeComboBox");
    ASSERT_NE(nullptr, size);
    EXPECT_EQ(Config::OSHIRUKO_WINDOW_SIZE_MEDIUM, size->currentData().toInt());
    EXPECT_EQ(80u, CandidateLook().style.size_percent());
    // The label and the three sizes, in this language.
    const bool ja = std::string(language) == "ja";
    bool labelled = false;
    for (const QLabel* label :
         Find<QWidget>("oshirukoAppearanceSection")->findChildren<QLabel*>()) {
      labelled |= label->text() == (ja ? QString::fromUtf8("サイズ")
                                       : QStringLiteral("Size"));
    }
    EXPECT_TRUE(labelled) << language;
    ASSERT_EQ(3, size->count());
    EXPECT_EQ(ja ? QString::fromUtf8("小") : QStringLiteral("Small"),
              size->itemText(0));
    EXPECT_EQ(ja ? QString::fromUtf8("中") : QStringLiteral("Medium"),
              size->itemText(1));
    EXPECT_EQ(ja ? QString::fromUtf8("大") : QStringLiteral("Large"),
              size->itemText(2));
    EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
    PressOk();
    EXPECT_FALSE(server_.last_saved.has_oshiruko_window_size()) << language;
  }
}

TEST_F(ConfigDialogAppearanceTest, WindowSizeRoundTripsAndThePreviewFollows) {
  for (const Config::OshirukoWindowSize value :
       {Config::OSHIRUKO_WINDOW_SIZE_SMALL, Config::OSHIRUKO_WINDOW_SIZE_LARGE,
        Config::OSHIRUKO_WINDOW_SIZE_MEDIUM}) {
    Config stored;
    // From another size, so every choice is a change.
    stored.set_oshiruko_window_size(value == Config::OSHIRUKO_WINDOW_SIZE_LARGE
                                        ? Config::OSHIRUKO_WINDOW_SIZE_SMALL
                                        : Config::OSHIRUKO_WINDOW_SIZE_LARGE);
    Open(stored);
    SelectData(Combo("oshirukoWindowSizeComboBox"), value);
    EXPECT_TRUE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
    const renderer::CandidateWindowLook previewed = CandidateLook();
    PressOk();
    const Config saved = server_.last_saved;
    EXPECT_TRUE(saved.has_oshiruko_window_size()) << value;
    EXPECT_EQ(value, saved.oshiruko_window_size());
    const renderer::CandidateWindowLook drawn =
        renderer::BuildCandidateWindowLook(saved,
                                           renderer::GetSystemColorTheme());
    EXPECT_EQ(drawn.style.SerializeAsString(),
              previewed.style.SerializeAsString())
        << value;
    EXPECT_EQ(drawn.corner_radius, previewed.corner_radius) << value;
    Open(saved);
    EXPECT_EQ(value, Combo("oshirukoWindowSizeComboBox")->currentData().toInt());
  }
  // Reset brings Medium back.
  Config large;
  large.set_oshiruko_window_size(Config::OSHIRUKO_WINDOW_SIZE_LARGE);
  Open(large);
  Find<QPushButton>("rendererAppearanceResetButton")->click();
  EXPECT_EQ(Config::OSHIRUKO_WINDOW_SIZE_MEDIUM,
            Combo("oshirukoWindowSizeComboBox")->currentData().toInt());
}

// The preview is smaller at a smaller size, as the window is.
TEST_F(ConfigDialogAppearanceTest, ThePreviewChangesSizeWithTheWindow) {
  Open(Config());
  auto* preview = static_cast<OshirukoWindowPreview*>(
      Find<QWidget>("candidateWindowAppearancePreview"));
  QComboBox* size = Combo("oshirukoWindowSizeComboBox");
  SelectData(size, Config::OSHIRUKO_WINDOW_SIZE_SMALL);
  const uint32_t small = preview->look().style.size_percent();
  const double small_font =
      preview->look().style.candidate_style().font_size();
  SelectData(size, Config::OSHIRUKO_WINDOW_SIZE_LARGE);
  const uint32_t large = preview->look().style.size_percent();
  EXPECT_EQ(64u, small);
  EXPECT_EQ(100u, large);
  EXPECT_LT(small_font, preview->look().style.candidate_style().font_size());
}

}  // namespace
}  // namespace gui
}  // namespace mozc

namespace mozc {
namespace gui {
namespace {

// --- every visible string is in the UI language ---------------------------

// Text that stays Japanese in the English UI: sample input and readings that
// show what the user types, and names of data.
QStringList JapaneseAllowedInTheEnglishUi() {
  return {
      // The name of the user dictionary that keeps hidden candidates.
      "非表示候補",
      // Readings in the examples of the external dictionary help.
      "どるえん", "きょうのてんき", "きょうのにゅーす", "きょうのよてい",
      "ぎっと", "めーる", "せいひんいちらん", "せいひんえー", "せいひんびー",
      "せいひん", "ざいこあり"};
}

// Text that stays in Latin letters in the Japanese UI: the file name of the
// test's own dictionary, shown as a placeholder.
QStringList LatinAllowedInTheJapaneseUi() { return {"words.tsv"}; }

std::string Join(const std::vector<std::string>& lines) {
  std::string joined;
  for (const std::string& line : lines) {
    joined += "\n  " + line;
  }
  return joined;
}

// Clicks |button_name| in |owner| and checks the window it opens. Then, in
// that window, clicks each button of |inner| in turn and checks the window
// each one opens. Every window is closed again. Returns the problems, with
// the window title in front.
std::vector<std::string> CheckWindowsOpenedBy(
    QWidget* owner, const char* button_name, bool japanese_ui,
    const std::vector<const char*>& inner = {}) {
  std::vector<std::string> problems;
  auto* button = owner->findChild<QAbstractButton*>(button_name);
  if (button == nullptr) {
    return {std::string("no button ") + button_name};
  }
  const auto add = [&problems, japanese_ui](const QWidget* window) {
    for (const std::string& line : FindTextInTheWrongLanguage(
             window, japanese_ui,
             japanese_ui ? LatinAllowedInTheJapaneseUi()
                         : JapaneseAllowedInTheEnglishUi())) {
      problems.push_back("[" + window->windowTitle().toStdString() + "] " +
                         line);
    }
  };
  bool opened = false;
  QTimer::singleShot(0, [&] {
    auto* window = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (window == nullptr || window == owner) {
      return;
    }
    opened = true;
    QApplication::processEvents();
    add(window);
    // Rows to work on, for buttons that need a selection.
    for (QTableWidget* table : window->findChildren<QTableWidget*>()) {
      if (table->rowCount() > 0) {
        table->selectRow(0);
      }
    }
    for (const char* name : inner) {
      auto* inner_button = window->findChild<QAbstractButton*>(name);
      if (inner_button == nullptr || !inner_button->isEnabled()) {
        problems.push_back(std::string("no usable button ") + name);
        continue;
      }
      bool inner_opened = false;
      QTimer::singleShot(0, [&] {
        auto* inner_window =
            qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (inner_window == nullptr || inner_window == window) {
          return;
        }
        inner_opened = true;
        QApplication::processEvents();
        add(inner_window);
        inner_window->reject();
      });
      inner_button->click();
      if (!inner_opened) {
        problems.push_back(std::string("nothing opened by ") + name);
      }
    }
    window->reject();
  });
  button->click();
  if (!opened) {
    problems.push_back(std::string("nothing opened by ") + button_name);
  }
  return problems;
}

// Japanese in the English UI, or English in the Japanese UI, on any page of
// the settings or in a window opened from them, fails here. Untranslated
// labels of the .ui file and strings outside tr() used to show up this way.
TEST_F(ConfigDialogAppearanceTest, EveryVisibleTextIsInTheUiLanguage) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    const bool ja = std::string(language) == "ja";
    Config config;
    // Turn on what enables the buttons below, and give the external
    // dictionary list a row.
    config.set_use_zenz_feedback_recording(true);
    config.set_use_zenz_feedback_reuse(true);
    config.set_enable_external_dictionary(true);
    config.add_external_dictionary_paths("/nonexistent/words.tsv");
    Open(config, language);
    ShowAndSettle(dialog_.get());

    EXPECT_EQ(std::vector<std::string>(),
              FindTextInTheWrongLanguage(
                  dialog_.get(), ja,
                  ja ? LatinAllowedInTheJapaneseUi()
                     : JapaneseAllowedInTheEnglishUi()))
        << "settings";
    const struct {
      const char* button;
      std::vector<const char*> inner;
    } kWindows[] = {
        {"externalDictionariesButton",
         {"externalDictionaryHelpButton", "externalDictionaryEditButton"}},
        {"editZenzFeedbackButton", {"zenzFeedbackDetailsButton"}},
        {"editEnglishExceptionsButton", {"englishDictionaryDetailsButton"}},
        {"editKeymapButton", {}},
        {"editRomanTableButton", {}},
    };
    for (const auto& window : kWindows) {
      const std::vector<std::string> problems =
          CheckWindowsOpenedBy(dialog_.get(), window.button, ja, window.inner);
      EXPECT_TRUE(problems.empty()) << window.button << ":" << Join(problems);
    }
    EXPECT_EQ(0, server_.save_count);
  }
}

// Wrapped labels of |window| that are shorter than their text, or that run
// into the widget below them in the same layout.
std::vector<std::string> CutTextIn(QWidget* window) {
  std::vector<std::string> problems;
  for (QLabel* label : window->findChildren<QLabel*>()) {
    if (!label->isVisibleTo(window) || !label->wordWrap() ||
        label->text().isEmpty()) {
      continue;
    }
    const std::string name =
        label->text().left(24).toStdString() + " (" +
        std::to_string(window->width()) + "x" +
        std::to_string(window->height()) + ")";
    const int needed = label->heightForWidth(label->width());
    if (label->height() < needed) {
      problems.push_back(name + ": " + std::to_string(label->height()) +
                         " px for " + std::to_string(needed));
    }
    QWidget* parent = label->parentWidget();
    if (parent == nullptr || parent->layout() == nullptr) {
      continue;
    }
    const int index = parent->layout()->indexOf(label);
    if (index < 0 || index + 1 >= parent->layout()->count()) {
      continue;
    }
    const QWidget* next = parent->layout()->itemAt(index + 1)->widget();
    if (next != nullptr && next->isVisibleTo(window) &&
        next->geometry().top() < label->geometry().top() + needed) {
      problems.push_back(name + ": runs into the widget below");
    }
  }
  return problems;
}

// About the English Spelling Dictionary shows all of its text at the size it
// opens with and when it is made smaller: the explanation ran into the line
// below it.
TEST_F(ConfigDialogAppearanceTest, AboutTheEnglishDictionaryShowsAllItsText) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(Config(), language);
    ShowAndSettle(dialog_.get());
    std::vector<std::string> problems;
    bool checked = false;
    // The English dictionary window, then its About window.
    QTimer::singleShot(0, [&] {
      auto* editor = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      ASSERT_NE(nullptr, editor);
      auto* details =
          editor->findChild<QAbstractButton*>("englishDictionaryDetailsButton");
      ASSERT_NE(nullptr, details);
      QTimer::singleShot(0, [&] {
        auto* about =
            qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(nullptr, about);
        ASSERT_NE(editor, about);
        QApplication::processEvents();
        // At the size it opens with, nothing needs scrolling.
        for (QScrollArea* area : about->findChildren<QScrollArea*>()) {
          EXPECT_EQ(0, area->verticalScrollBar()->maximum())
              << about->width() << "x" << about->height();
        }
        for (const QSize size : {about->size(), QSize(640, 460)}) {
          about->resize(size);
          QApplication::processEvents();
          for (const std::string& problem : CutTextIn(about)) {
            problems.push_back(problem);
          }
        }
        checked = true;
        about->reject();
      });
      details->click();
      editor->reject();
    });
    Find<QAbstractButton>("editEnglishExceptionsButton")->click();
    EXPECT_TRUE(checked);
    EXPECT_EQ(std::vector<std::string>(), problems);
  }
}

// The fourth column of the Romaji table editor keeps its own header: a later
// line used to put "Partial match" back over it.
TEST_F(ConfigDialogAppearanceTest, RomanTableEditorHeadersAreInTheUiLanguage) {
  for (const char* language : {"en", "ja"}) {
    SCOPED_TRACE(language);
    Open(Config(), language);
    RomanTableEditorDialog editor(dialog_.get());
    auto* table = editor.findChild<QTableWidget*>();
    ASSERT_NE(nullptr, table);
    ASSERT_EQ(4, table->columnCount());
    QStringList headers;
    for (int i = 0; i < table->columnCount(); ++i) {
      headers << table->horizontalHeaderItem(i)->text();
    }
    EXPECT_EQ(std::string(language) == "ja"
                  ? QStringList({QStringLiteral("入力"), QStringLiteral("出力"),
                                 QStringLiteral("次の入力"),
                                 QStringLiteral("途中一致でも表示")})
                  : QStringList({QStringLiteral("Input"),
                                 QStringLiteral("Output"),
                                 QStringLiteral("Next input"),
                                 QStringLiteral("Show early")}),
              headers);
  }
}

}  // namespace
}  // namespace gui
}  // namespace mozc
