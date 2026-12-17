// Runtime theme switching: AppConfig::high_contrast selects the startup
// theme, Application::set_theme() swaps themes after construction, and the
// swap requests a redraw through the root_.invalidate wiring (init()).
// Construction-only cases need no window; the invalidate-wiring case opens
// a small window briefly (same pattern as test_integration.cpp).
#include "mgui/app/application.hpp"

#include <gtest/gtest.h>

using namespace mgui;
using namespace mgui::widgets;

namespace {

bool same_color(render::Color a, render::Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool same_theme(const Theme& a, const Theme& b) {
    return same_color(a.background, b.background) &&
           same_color(a.panel, b.panel) && same_color(a.text, b.text) &&
           same_color(a.accent, b.accent) && same_color(a.control_bg, b.control_bg) &&
           same_color(a.caret, b.caret) && same_color(a.focus_ring, b.focus_ring);
}

} // namespace

// ---------------------------------------------------------------------------
// (1) Startup theme selection: no regression of the existing light_theme
//     behavior; the default remains dark.
// ---------------------------------------------------------------------------

TEST(ThemeRuntimeTest, DefaultConfigSelectsDarkTheme) {
    AppConfig cfg; // defaults: light_theme = false, high_contrast = false
    EXPECT_FALSE(cfg.light_theme);
    EXPECT_FALSE(cfg.high_contrast);

    Application app(cfg);
    EXPECT_TRUE(same_theme(app.theme(), Theme::dark()));
}

TEST(ThemeRuntimeTest, LightThemeConfigStillSelectsLightTheme) {
    AppConfig cfg;
    cfg.light_theme = true;

    Application app(cfg);
    EXPECT_TRUE(same_theme(app.theme(), Theme::light()));
    EXPECT_FALSE(same_theme(app.theme(), Theme::dark()));
}

// ---------------------------------------------------------------------------
// (3) set_theme(Theme::high_contrast()) takes effect and high_contrast is
//     distinguishable from light/dark on the key color fields.
// ---------------------------------------------------------------------------

TEST(ThemeRuntimeTest, SetThemeHighContrastAppliesAndDiffersFromLightDark) {
    Application app; // default dark
    ASSERT_TRUE(same_theme(app.theme(), Theme::dark()));

    app.set_theme(Theme::high_contrast());

    // The accessor now reports the high-contrast theme.
    EXPECT_TRUE(same_theme(app.theme(), Theme::high_contrast()));

    // Key color fields: high_contrast is identifiable against both themes.
    const Theme hc = Theme::high_contrast();
    const Theme dark = Theme::dark();
    const Theme light = Theme::light();
    EXPECT_TRUE(same_color(hc.background, render::Color{0, 0, 0, 255}));
    EXPECT_TRUE(same_color(hc.text, render::Color{255, 255, 255, 255}));
    EXPECT_FALSE(same_color(hc.background, dark.background));
    EXPECT_FALSE(same_color(hc.background, light.background));
    EXPECT_FALSE(same_color(hc.text, dark.text));
    EXPECT_FALSE(same_color(hc.text, light.text));
    EXPECT_FALSE(same_color(hc.accent, dark.accent));
    EXPECT_FALSE(same_color(hc.accent, light.accent));
    EXPECT_FALSE(same_theme(app.theme(), dark));
    EXPECT_FALSE(same_theme(app.theme(), light));
}

TEST(ThemeRuntimeTest, SetThemeLightFromDarkAppliesLightFields) {
    Application app; // default dark
    ASSERT_TRUE(same_theme(app.theme(), Theme::dark()));

    app.set_theme(Theme::light());

    EXPECT_TRUE(same_theme(app.theme(), Theme::light()));
    EXPECT_TRUE(same_color(app.theme().background, render::Color{243, 243, 245, 255}));
    EXPECT_TRUE(same_color(app.theme().text, render::Color{32, 33, 36, 255}));
    // Swap back: the accessor tracks every set_theme call.
    app.set_theme(Theme::dark());
    EXPECT_TRUE(same_theme(app.theme(), Theme::dark()));
}

// ---------------------------------------------------------------------------
// (2) set_theme() requests a redraw through the root_.invalidate wiring
//     installed by init() (application.cpp), so the next frame rebuilds
//     with the new theme.
// ---------------------------------------------------------------------------

TEST(ThemeRuntimeTest, SetThemeRequestsInvalidateThroughRootWiring) {
    AppConfig cfg;
    cfg.title = L"MGUI theme runtime test";
    cfg.width = 320;
    cfg.height = 240;
    cfg.vsync = false;

    Application app(cfg);
    if (!app.init()) {
        GTEST_SKIP() << "window/OpenGL initialization failed on this machine";
    }

    // Wrap the wiring init() installed (root_.invalidate -> invalidate())
    // with a counter; the original path still runs.
    auto original = app.root().invalidate;
    ASSERT_TRUE(original != nullptr) << "init() must wire root_.invalidate";
    int invalidate_calls = 0;
    app.root().invalidate = [&] {
        ++invalidate_calls;
        if (original) original();
    };

    EXPECT_EQ(invalidate_calls, 0);
    app.set_theme(Theme::light());
    EXPECT_EQ(invalidate_calls, 1) << "set_theme must request one redraw";
    EXPECT_TRUE(same_theme(app.theme(), Theme::light()));

    app.set_theme(Theme::high_contrast());
    EXPECT_EQ(invalidate_calls, 2);
    EXPECT_TRUE(same_theme(app.theme(), Theme::high_contrast()));

    // Restore the wiring before shutdown.
    app.root().invalidate = original;
    app.stop();
}

// set_theme() before init() must not crash: root_.invalidate is unset then,
// and the fallback dirty flag still schedules a frame.
TEST(ThemeRuntimeTest, SetThemeBeforeInitFallsBackToDirectInvalidate) {
    Application app;
    app.set_theme(Theme::light());
    EXPECT_TRUE(same_theme(app.theme(), Theme::light()));
    app.set_theme(Theme::high_contrast());
    EXPECT_TRUE(same_theme(app.theme(), Theme::high_contrast()));
}

// ---------------------------------------------------------------------------
// (4) AppConfig::high_contrast selects the high-contrast theme at startup
//     and takes precedence over light_theme.
// ---------------------------------------------------------------------------

TEST(ThemeRuntimeTest, HighContrastConfigSelectsHighContrastTheme) {
    AppConfig cfg;
    cfg.high_contrast = true;

    Application app(cfg);
    EXPECT_TRUE(same_theme(app.theme(), Theme::high_contrast()));
    EXPECT_FALSE(same_theme(app.theme(), Theme::dark()));
    EXPECT_FALSE(same_theme(app.theme(), Theme::light()));
}

TEST(ThemeRuntimeTest, HighContrastTakesPrecedenceOverLightTheme) {
    AppConfig cfg;
    cfg.light_theme = true;
    cfg.high_contrast = true;

    Application app(cfg);
    EXPECT_TRUE(same_theme(app.theme(), Theme::high_contrast()));
}