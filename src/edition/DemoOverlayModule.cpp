#ifdef JANGBAEK_DEMO_BUILD

#include "edition/DemoOverlayModule.h"
#include "core/GameManager.h"
#include "core/Version.h"
#include "managers/AudioManager.h"
#include "managers/DataManager.h"
#include "managers/ResourceManager.h"
#include "managers/UIManager.h"
#include <algorithm>
#include <string>

DemoOverlayModule& DemoOverlayModule::Get() {
    static DemoOverlayModule s_instance;
    return s_instance;
}

namespace {

bool DrawDemoBtn(Rectangle rect, const std::string& label, Color bg, Color hoverBg, float fontSize = 14.0f) {
    Vector2 mp = GetMousePosition();
    bool hover = CheckCollisionPointRec(mp, rect);
    DrawRectangleRounded(Rectangle{rect.x + 1.5f, rect.y + 2.0f, rect.width, rect.height}, 0.18f, 6, Color{30, 22, 14, 70});
    DrawRectangleRounded(rect, 0.18f, 6, hover ? hoverBg : bg);
    DrawRectangleRoundedLinesEx(rect, 0.18f, 6, 1.4f, Color{72, 52, 32, 235});
    const auto& res = GameManager::Get().Resources();
    res.DrawTextKRFit(label, rect.x + 6.0f, rect.y + (rect.height - fontSize) * 0.5f,
                      std::max(16.0f, rect.width - 12.0f), fontSize, Color{252, 246, 234, 255}, 10.0f, 1);
    bool clicked = hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (clicked) {
        GameManager::Get().Audio().PlaySfx("sfx_ui_click");
    }
    return clicked;
}

} // namespace

void DemoOverlayModule::HandleHotkeys(GameManager& gm) {
    if (gm.IsHeadless()) return;
    if (m_guideOpen && IsKeyPressed(KEY_ESCAPE)) {
        m_guideOpen = false;
        return;
    }
    if (gm.UI().IsNameInputFocused() || gm.UI().IsSettingsOpen()) return;
    if (IsKeyPressed(KEY_H)) {
        m_guideOpen = !m_guideOpen;
    }
}

void DemoOverlayModule::RenderTitleBanner(GameManager& gm) {
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const float sw = static_cast<float>(gm.GetScreenWidthPx());

    // Top-left Demo Edition notice banner + Guide/Roadmap launcher button
    const float bannerW = std::min(680.0f, sw - 48.0f);
    Rectangle banner{24.0f, 16.0f, bannerW, 44.0f};
    DrawRectangleRounded(Rectangle{banner.x + 2.0f, banner.y + 3.0f, banner.width, banner.height}, 0.16f, 6, Color{28, 20, 12, 85});
    DrawRectangleRounded(banner, 0.16f, 6, Color{246, 237, 216, 236});
    DrawRectangleRoundedLinesEx(banner, 0.16f, 6, 1.8f, Color{168, 52, 42, 230});

    // Red Joseon seal badge: DEMO
    Rectangle seal{banner.x + 10.0f, banner.y + 8.0f, 76.0f, 28.0f};
    DrawRectangleRounded(seal, 0.22f, 4, Color{168, 46, 38, 255});
    res.DrawTextKRFit(data.GetText("demo.badge"), seal.x + 4.0f, seal.y + 6.0f, seal.width - 8.0f, 13.5f,
                      Color{254, 248, 238, 255}, 10.0f, 1);

    const float btnW = 176.0f;
    res.DrawTextKRFit(data.GetText("demo.title_banner_msg"),
                      seal.x + seal.width + 10.0f, banner.y + 13.0f,
                      std::max(120.0f, banner.width - seal.width - btnW - 36.0f),
                      13.5f, Color{48, 36, 24, 255}, 10.0f, 0);

    Rectangle guideBtn{banner.x + banner.width - btnW - 8.0f, banner.y + 7.0f, btnW, 30.0f};
    if (!m_guideOpen && DrawDemoBtn(guideBtn, data.GetText("demo.btn_open_guide"),
                                    Color{46, 74, 114, 245}, Color{68, 102, 152, 252}, 13.0f)) {
        m_guideOpen = true;
    }
}

void DemoOverlayModule::RenderHudBadge(GameManager& gm) {
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const float sw = static_cast<float>(gm.GetScreenWidthPx());

    std::string label = data.FormatText("demo.hud_pill_fmt", {JangbaekVersion::kClientVersion});
    const float w = std::min(286.0f, std::max(180.0f, res.MeasureTextKR(label, 12.5f) + 26.0f));
    Rectangle pill{sw * 0.5f - w * 0.5f, 8.0f, w, 26.0f};

    Vector2 mp = GetMousePosition();
    bool hover = !m_guideOpen && CheckCollisionPointRec(mp, pill);
    DrawRectangleRounded(pill, 0.28f, 6, hover ? Color{178, 56, 44, 232} : Color{42, 32, 24, 205});
    DrawRectangleRoundedLinesEx(pill, 0.28f, 6, 1.3f, Color{226, 186, 112, 225});
    res.DrawTextKRFit(label, pill.x + 8.0f, pill.y + 6.0f, pill.width - 16.0f, 12.5f,
                      Color{252, 244, 224, 255}, 10.0f, 1);

    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        gm.Audio().PlaySfx("sfx_ui_click");
        m_guideOpen = true;
    }
}

void DemoOverlayModule::RenderStatsExtraHint(GameManager& gm, Rectangle panel) const {
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    Rectangle strip{panel.x + 22.0f, panel.y + panel.height - 44.0f, std::max(180.0f, panel.width - 168.0f), 32.0f};
    DrawRectangleRounded(strip, 0.16f, 4, Color{238, 228, 204, 242});
    DrawRectangleRoundedLinesEx(strip, 0.16f, 4, 1.2f, Color{168, 52, 42, 205});
    res.DrawTextKRFit(data.GetText("demo.stats_spoiler_hint"),
                      strip.x + 10.0f, strip.y + 9.0f, strip.width - 20.0f, 11.5f,
                      Color{116, 36, 28, 255}, 9.0f, 0);
}

void DemoOverlayModule::RenderSkillExtraHint(GameManager& gm, Rectangle panel) const {
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    // Subtle top-right Demo tip strip inside Skill Book footer (between page info and close button)
    Rectangle strip{panel.x + 258.0f, panel.y + panel.height - 46.0f, std::max(180.0f, panel.width - 404.0f), 32.0f};
    DrawRectangleRounded(strip, 0.16f, 4, Color{238, 228, 204, 240});
    DrawRectangleRoundedLinesEx(strip, 0.16f, 4, 1.2f, Color{46, 74, 114, 210});
    res.DrawTextKRFit(data.GetText("demo.skill_spoiler_hint"),
                      strip.x + 8.0f, strip.y + 9.0f, strip.width - 16.0f, 11.5f,
                      Color{36, 58, 96, 255}, 9.0f, 0);
}

void DemoOverlayModule::RenderVictoryDemoCard(GameManager& gm, Rectangle card) const {
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    Rectangle note{card.x + 28.0f, card.y + 266.0f, card.width - 56.0f, 48.0f};
    DrawRectangleRounded(note, 0.14f, 4, Color{238, 228, 204, 242});
    DrawRectangleRoundedLinesEx(note, 0.14f, 4, 1.3f, Color{168, 52, 42, 215});
    res.DrawTextKRWrapped(data.GetText("demo.victory_roadmap_note"),
                          Rectangle{note.x + 10.0f, note.y + 6.0f, note.width - 20.0f, note.height - 10.0f},
                          12.0f, Color{96, 34, 26, 255}, 1.22f);
}

void DemoOverlayModule::RenderGuideModal(GameManager& gm) {
    if (!m_guideOpen) return;
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const float sw = static_cast<float>(gm.GetScreenWidthPx());
    const float sh = static_cast<float>(gm.GetScreenHeightPx());

    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), Color{20, 16, 12, 168});

    const float pw = std::min(720.0f, sw - 48.0f);
    const float ph = std::min(556.0f, sh - 44.0f);
    Rectangle panel{sw * 0.5f - pw * 0.5f, sh * 0.5f - ph * 0.5f, pw, ph};

    // Joseon Hanji Scroll Frame
    DrawRectangleRounded(Rectangle{panel.x + 4.0f, panel.y + 5.0f, panel.width, panel.height}, 0.04f, 8, Color{16, 12, 8, 120});
    DrawRectangleRounded(panel, 0.04f, 8, Color{244, 236, 218, 252});
    DrawRectangleRoundedLinesEx(panel, 0.04f, 8, 2.4f, Color{132, 92, 52, 245});
    DrawRectangleLinesEx(Rectangle{panel.x + 6.0f, panel.y + 6.0f, panel.width - 12.0f, panel.height - 12.0f},
                         1.0f, Color{176, 148, 108, 180});

    // Header + DEMO badge + Close
    Rectangle seal{panel.x + 20.0f, panel.y + 16.0f, 76.0f, 26.0f};
    DrawRectangleRounded(seal, 0.22f, 4, Color{168, 46, 38, 255});
    res.DrawTextKRFit(data.GetText("demo.badge"), seal.x + 4.0f, seal.y + 5.0f, seal.width - 8.0f, 13.0f,
                      Color{254, 248, 238, 255}, 10.0f, 1);
    res.DrawTextKRFit(data.GetText("demo.modal_title"), seal.x + seal.width + 12.0f, panel.y + 17.0f,
                      panel.width - 180.0f, 19.0f, Color{42, 30, 18, 255}, 13.0f, 0);

    if (DrawDemoBtn(Rectangle{panel.x + panel.width - 96.0f, panel.y + 14.0f, 76.0f, 28.0f},
                    data.GetText("ui.btn_close"), Color{148, 52, 42, 245}, Color{186, 68, 54, 252}, 13.0f)) {
        m_guideOpen = false;
        return;
    }

    res.DrawTextKRFit(data.GetText("demo.modal_subtitle"), panel.x + 22.0f, panel.y + 48.0f,
                      panel.width - 44.0f, 12.5f, Color{112, 86, 56, 255}, 10.0f, 0);

    // 2 Tabs: [Hidden Mechanics Guide] | [Future Development Roadmap]
    const float tabY = panel.y + 72.0f;
    const float tabGap = 10.0f;
    const float tabW = (panel.width - 44.0f - tabGap) * 0.5f;
    Color t0Bg = (m_guideTab == 0) ? Color{46, 74, 114, 250} : Color{128, 102, 72, 235};
    Color t0Hv = (m_guideTab == 0) ? Color{64, 98, 148, 255} : Color{154, 124, 88, 245};
    Color t1Bg = (m_guideTab == 1) ? Color{46, 74, 114, 250} : Color{128, 102, 72, 235};
    Color t1Hv = (m_guideTab == 1) ? Color{64, 98, 148, 255} : Color{154, 124, 88, 245};

    if (DrawDemoBtn(Rectangle{panel.x + 22.0f, tabY, tabW, 34.0f}, data.GetText("demo.tab_guide"), t0Bg, t0Hv, 14.0f)) {
        m_guideTab = 0;
    }
    if (DrawDemoBtn(Rectangle{panel.x + 22.0f + tabW + tabGap, tabY, tabW, 34.0f}, data.GetText("demo.tab_roadmap"), t1Bg, t1Hv, 14.0f)) {
        m_guideTab = 1;
    }

    float y = tabY + 46.0f;
    const float cardX = panel.x + 22.0f;
    const float cardW = panel.width - 44.0f;

    if (m_guideTab == 0) {
        // Tab 0: 4 Hidden Mechanic Deep-Dive Cards (intentionally hidden in Release Edition)
        struct GuideCard { const char* titleKey; const char* bodyKey; Color accent; };
        const GuideCard cards[4] = {
            {"demo.guide_1_title", "demo.guide_1_body", Color{46, 74, 114, 255}},
            {"demo.guide_2_title", "demo.guide_2_body", Color{156, 48, 38, 255}},
            {"demo.guide_3_title", "demo.guide_3_body", Color{42, 116, 94, 255}},
            {"demo.guide_4_title", "demo.guide_4_body", Color{138, 88, 38, 255}},
        };
        const float cardH = 88.0f;
        const float gap = 8.0f;
        for (int i = 0; i < 4; ++i) {
            Rectangle c{cardX, y, cardW, cardH};
            DrawRectangleRounded(c, 0.12f, 4, Color{250, 244, 230, 246});
            DrawRectangleRoundedLinesEx(c, 0.12f, 4, 1.3f, Color{176, 148, 108, 220});
            DrawRectangleRec(Rectangle{c.x + 2.0f, c.y + 8.0f, 4.0f, c.height - 16.0f}, cards[i].accent);
            res.DrawTextKRFit(data.GetText(cards[i].titleKey), c.x + 14.0f, c.y + 8.0f, c.width - 24.0f, 14.0f, cards[i].accent, 11.0f, 0);
            res.DrawTextKRWrapped(data.GetText(cards[i].bodyKey),
                                  Rectangle{c.x + 14.0f, c.y + 29.0f, c.width - 24.0f, c.height - 34.0f},
                                  12.0f, Color{52, 42, 30, 255}, 1.26f);
            y += cardH + gap;
        }
    } else {
        // Tab 1: 5 Future Development Roadmap Cards
        const char* roadTitles[5] = {
            "demo.roadmap_1_title", "demo.roadmap_2_title", "demo.roadmap_3_title",
            "demo.roadmap_4_title", "demo.roadmap_5_title"
        };
        const char* roadBodies[5] = {
            "demo.roadmap_1_body", "demo.roadmap_2_body", "demo.roadmap_3_body",
            "demo.roadmap_4_body", "demo.roadmap_5_body"
        };
        const float cardH = 68.0f;
        const float gap = 8.0f;
        for (int i = 0; i < 5; ++i) {
            Rectangle c{cardX, y, cardW, cardH};
            DrawRectangleRounded(c, 0.12f, 4, Color{250, 244, 230, 246});
            DrawRectangleRoundedLinesEx(c, 0.12f, 4, 1.3f, Color{176, 148, 108, 220});
            Color accent = (i == 4) ? Color{156, 48, 38, 255} : Color{42, 102, 92, 255};
            DrawRectangleRec(Rectangle{c.x + 2.0f, c.y + 8.0f, 4.0f, c.height - 16.0f}, accent);
            res.DrawTextKRFit(data.GetText(roadTitles[i]), c.x + 14.0f, c.y + 7.0f, c.width - 24.0f, 13.5f, accent, 10.5f, 0);
            res.DrawTextKRWrapped(data.GetText(roadBodies[i]),
                                  Rectangle{c.x + 14.0f, c.y + 26.0f, c.width - 24.0f, c.height - 30.0f},
                                  11.8f, Color{52, 42, 30, 255}, 1.24f);
            y += cardH + gap;
        }
    }

    // Footer tip
    res.DrawTextKRFit(data.GetText("demo.modal_footer"), panel.x + 22.0f, panel.y + panel.height - 30.0f,
                      panel.width - 44.0f, 12.0f, Color{118, 92, 62, 255}, 10.0f, 1);
}

#endif // JANGBAEK_DEMO_BUILD
