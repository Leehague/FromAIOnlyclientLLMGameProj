#pragma once

#include "raylib.h"

class GameManager;

// Completely isolated Demo Edition overlay & guide module (src/edition/).
// Compiled and linked ONLY when JANGBAEK_DEMO_BUILD=1 (Demo build edition).
// In Admin and Release editions, this header collapses to a zero-overhead inline no-op stub
// so zero demo messages, spoiler guides, or roadmap UI exist in Release binaries.
#ifdef JANGBAEK_DEMO_BUILD

class DemoOverlayModule {
public:
    static DemoOverlayModule& Get();

    DemoOverlayModule(const DemoOverlayModule&) = delete;
    DemoOverlayModule& operator=(const DemoOverlayModule&) = delete;

    bool IsGuideOpen() const { return m_guideOpen; }
    void SetGuideOpen(bool open) { m_guideOpen = open; }
    void ToggleGuide() { m_guideOpen = !m_guideOpen; }
    bool IsBlockingGameplayInput() const { return m_guideOpen; }

    void HandleHotkeys(GameManager& gm);
    void RenderTitleBanner(GameManager& gm);
    void RenderHudBadge(GameManager& gm);
    void RenderStatsExtraHint(GameManager& gm, Rectangle panel) const;
    void RenderSkillExtraHint(GameManager& gm, Rectangle panel) const;
    void RenderVictoryDemoCard(GameManager& gm, Rectangle card) const;
    void RenderGuideModal(GameManager& gm);

private:
    DemoOverlayModule() = default;

    bool m_guideOpen = false;
    int m_guideTab = 0; // 0=Hidden Mechanics Guide, 1=Future Development Roadmap
};

#else

class DemoOverlayModule {
public:
    static DemoOverlayModule& Get() {
        static DemoOverlayModule s_stub;
        return s_stub;
    }

    constexpr bool IsGuideOpen() const { return false; }
    void SetGuideOpen(bool) {}
    void ToggleGuide() {}
    constexpr bool IsBlockingGameplayInput() const { return false; }

    void HandleHotkeys(GameManager&) {}
    void RenderTitleBanner(GameManager&) {}
    void RenderHudBadge(GameManager&) {}
    void RenderStatsExtraHint(GameManager&, Rectangle) const {}
    void RenderSkillExtraHint(GameManager&, Rectangle) const {}
    void RenderVictoryDemoCard(GameManager&, Rectangle) const {}
    void RenderGuideModal(GameManager&) {}
};

#endif
