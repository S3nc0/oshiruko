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

class ConfigDialogAppearanceTest : public testing::TestWithTempUserProfile {
 protected:
  static void SetUpTestSuite() {
    setenv("QT_QPA_PLATFORM", "offscreen", 1);
    InitConfigDialogResources();
    app_ = GuiUtil::InitQt(g_argc, g_argv);
  }
  static void TearDownTestSuite() { app_.reset(); }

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
  static std::unique_ptr<QApplication> app_;
};

std::unique_ptr<QApplication> ConfigDialogAppearanceTest::app_;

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

}  // namespace
}  // namespace gui
}  // namespace mozc
