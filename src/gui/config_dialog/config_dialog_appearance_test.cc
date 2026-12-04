// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Tests of the Appearance page of the settings dialog. They open the real
// dialog offscreen (Qt's "offscreen" platform) with a fake settings server and
// a temporary profile: no window is shown, the user's settings are never read
// or written, and nothing is installed.
//
// With OSHIRUKO_SNAPSHOT_DIR set, the last test also draws the page to PNG
// files (light and dark, English and Japanese).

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
#include <QMessageBox>
#include <QTimer>
#include <QScrollBar>
#include <QLocale>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStyleHints>
#include <QTabWidget>
#include <QTranslator>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "client/client.h"
#include "client/client_interface.h"
#include "client/client_mock.h"
#include "config/config_handler.h"
#include "gui/base/util.h"
#include "gui/config_dialog/config_dialog.h"
#include "gui/config_dialog/oshiruko_window_preview.h"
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
};

class FakeClient : public client::ClientMock {
 public:
  explicit FakeClient(FakeServer* server) : server_(server) {}
  bool CheckVersionOrRestartServer() override { return true; }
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
    translators_.clear();
    // Strings without a translation follow the system language (the older
    // parts of the page): make that the language asked for.
    QLocale::setDefault(QLocale(std::string(language) == "ja"
                                    ? QLocale::Japanese
                                    : QLocale::English));
    server_.stored = config;
    for (const char* name : {"config_dialog", "keymap"}) {
      auto translator = std::make_unique<QTranslator>();
      if (translator->load(QString(":/%1_%2.qm").arg(name).arg(language))) {
        qApp->installTranslator(translator.get());
        translators_.push_back(std::move(translator));
      }
    }
    dialog_ = std::make_unique<ConfigDialog>();
  }

  ~ConfigDialogAppearanceTest() override {
    for (auto& translator : translators_) {
      qApp->removeTranslator(translator.get());
    }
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
  std::unique_ptr<ConfigDialog> dialog_;
  std::vector<std::unique_ptr<QTranslator>> translators_;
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
                  server_.last_saved, renderer::SystemColorTheme::kLight, false)
                  .dark);
}

TEST_F(ConfigDialogAppearanceTest, TheLimitsAreThoseOfTheRenderer) {
  Open(Config());
  for (const char* name : {"candidateWindowCornerRadiusSpinBox",
                           "suggestWindowCornerRadiusSpinBox"}) {
    EXPECT_EQ(4, Spin(name)->minimum()) << name;
    EXPECT_EQ(28, Spin(name)->maximum()) << name;
    EXPECT_EQ(16, Spin(name)->value()) << name;
  }
  for (const char* name : {"candidateWindowOpacityPercentSpinBox",
                           "suggestWindowOpacityPercentSpinBox"}) {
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
      {"suggestWindowShadowAngleDegreesSpinBox", 180,
       [](Config* c) { c->set_suggest_window_shadow_angle_degrees(180); }},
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
  EXPECT_EQ(28, Spin("suggestWindowCornerRadiusSpinBox")->value());
  EXPECT_EQ(70, Spin("candidateWindowOpacityPercentSpinBox")->value());
  EXPECT_EQ(70, Spin("suggestWindowOpacityPercentSpinBox")->value());
  // ... and OK without a change does not turn that into the stored value.
  EXPECT_FALSE(Buttons()->button(QDialogButtonBox::Apply)->isEnabled());
  PressOk();
  EXPECT_EQ(2u, server_.last_saved.candidate_window_custom_corner_radius());
  EXPECT_EQ(40u, server_.last_saved.suggest_window_custom_corner_radius());
  EXPECT_EQ(30u, server_.last_saved.candidate_window_opacity_percent());
  EXPECT_EQ(55u, server_.last_saved.suggest_window_opacity_percent());

  // The renderer still draws these inside the limits.
  const Config& saved = server_.last_saved;
  EXPECT_EQ(4u, renderer::BuildCandidateWindowLook(
                    saved, renderer::SystemColorTheme::kLight, false)
                    .corner_radius);
  EXPECT_EQ(70u, renderer::BuildCandidateWindowLook(
                     saved, renderer::SystemColorTheme::kLight, false)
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
  EXPECT_EQ(16, Spin("suggestWindowCornerRadiusSpinBox")->value());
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
  EXPECT_EQ(static_cast<int>(defaults.suggest_window_shadow_size()),
            Spin("suggestWindowShadowSizeSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.suggest_window_shadow_opacity_percent()),
            Spin("suggestWindowShadowOpacityPercentSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.suggest_window_shadow_angle_degrees()),
            Spin("suggestWindowShadowAngleDegreesSpinBox")->value());
  EXPECT_EQ(static_cast<int>(defaults.suggest_window_shadow_distance()),
            Spin("suggestWindowShadowDistanceSpinBox")->value());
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
  EXPECT_EQ(defaults.suggest_window_shadow_size(),
            saved.suggest_window_shadow_size());
  EXPECT_EQ(defaults.suggest_window_shadow_distance(),
            saved.suggest_window_shadow_distance());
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

  // Corner radius and opacity.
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


}  // namespace
}  // namespace gui
}  // namespace mozc
