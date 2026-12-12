#include "dev/SmokeTestRunner.h"
#include "dev/AdminToolModule.h"
#include "core/GameManager.h"
#include "core/CryptoAEAD.h"
#include "core/AssetPack.h"
#include "core/PatchClient.h"
#include "managers/DataManager.h"
#include "managers/ResourceManager.h"
#include "managers/AudioManager.h"
#include "managers/MapManager.h"
#include "managers/EconomyManager.h"
#include "managers/QuestManager.h"
#include "managers/EntityManager.h"
#include "managers/CombatManager.h"
#include "managers/SkillManager.h"
#include "managers/InputManager.h"
#include "managers/SaveManager.h"
#include "managers/UIManager.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

int SmokeTestRunner::Run(GameManager& gm) {
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(gm.GetScreenWidthPx(), gm.GetScreenHeightPx(), "SmokeTest");
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);

    if (!gm.InitForExternalRunner(false, true)) {
        gm.ShutdownExternalRunner();
        CloseWindow();
        return 1;
    }

    gm.SetShouldQuit(false);
    int exitCode = ExecuteVerificationSuite(gm);

    gm.ShutdownExternalRunner();
    CloseWindow();
    return exitCode;
}

int SmokeTestRunner::ExecuteVerificationSuite(GameManager& gm) {
    std::cout << "=== [SmokeTest] Running Automated Verification ===\n";
    gm.Save().SetAutoSaveEnabled(false);

    // 1. Verify DataManager loaded all JSON specs including string table & UI layout
    if (gm.Data().GetStringCount() < 60 ||
        gm.Data().GetUILayout().lobby.elements.size() < 5 ||
        gm.Data().GetUILayout().hudWidgets.size() < 11 ||
        gm.Data().GetTileCount() < 16 ||
        gm.Data().GetItemCount() < 9 ||
        gm.Data().GetMonsterCount() < 3 ||
        gm.Data().GetBossCount() < 1 ||
        gm.Data().GetNpcCount() < 3 ||
        gm.Data().GetQuestCount() < 3 ||
        gm.Data().GetMapCount() < 3) {
        std::cerr << "[SmokeTest] FAIL: Missing JSON spec records!\n";
        return 1;
    }

    // 2. Verify ResourceManager loaded all mapped textures without fallback
    if (gm.Resources().GetMissingTextureCount() > 0 || gm.Resources().GetLoadedTextureCount() < 30) {
        std::cerr << "[SmokeTest] FAIL: Missing art assets (" << gm.Resources().GetMissingTextureCount()
                  << " missing, " << gm.Resources().GetLoadedTextureCount() << " loaded)\n";
        return 2;
    }

    // 3. Start game and test initial start map (map_hanyang) + 8-direction movement + quests + combat + shop
    gm.StartNewGame();
    if (gm.Map().GetCurrentMapId() != gm.Data().GetPlayerSpec().startMap ||
        gm.Map().GetCurrentMapId() != "map_hanyang") {
        std::cerr << "[SmokeTest] FAIL: Initial map is not start_map (map_hanyang), got "
                  << gm.Map().GetCurrentMapId() << "\n";
        return 3;
    }

    // Test 8-direction conversion
    const float dirs[8][2] = {
        {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
        {0, -1}, {1, -1}, {1, 0}, {1, 1}
    };
    for (int i = 0; i < 8; ++i) {
        Direction8 d = VectorToDirection8(dirs[i][0], dirs[i][1], Direction8::Down);
        if (static_cast<int>(d) != i) {
            std::cerr << "[SmokeTest] FAIL: Direction8 mismatch at index " << i << "\n";
            return 4;
        }
    }

    // Test Economy (buy potion)
    int goldBefore = gm.Economy().GetGold();
    if (!gm.Economy().BuyItem("potion_hp") || gm.Economy().GetGold() >= goldBefore) {
        std::cerr << "[SmokeTest] FAIL: Shop purchase failed\n";
        return 5;
    }

    // Test Quest Accept & Progress (data-driven required_count from quests.json)
    gm.Quests().AcceptQuest("q1_slime_hunt");
    if (gm.Quests().GetQuestStatus("q1_slime_hunt") != QuestStatus::Active) {
        std::cerr << "[SmokeTest] FAIL: Quest accept failed\n";
        return 6;
    }
    int q1Req = 4;
    if (const QuestSpec* q1Spec = gm.Data().GetQuestSpec("q1_slime_hunt");
        q1Spec && !q1Spec->objectives.empty()) {
        q1Req = std::max(1, q1Spec->objectives[0].requiredCount);
    }
    for (int i = 0; i < q1Req; ++i) gm.Quests().NotifyTargetKilled("slime");
    if (gm.Quests().GetQuestStatus("q1_slime_hunt") != QuestStatus::ReadyToTurnIn) {
        std::cerr << "[SmokeTest] FAIL: Quest progression failed\n";
        return 7;
    }

    // Test map loading: field & A* routing across river bridge
    if (!gm.ChangeMap("field", 3, 11) || gm.Entities().GetMonsters().empty()) {
        std::cerr << "[SmokeTest] FAIL: Field map or monster spawn failed\n";
        return 8;
    }
    {
        Vector2 westBank = gm.Map().TileToWorldCenter(8, 14);
        Vector2 eastBank = gm.Map().TileToWorldCenter(22, 14);
        auto riverPath = gm.Map().FindPath(westBank, eastBank, 13.0f);
        if (riverPath.empty()) {
            std::cerr << "[SmokeTest] FAIL: A* failed to route across field river bridge\n";
            return 10;
        }
        for (const auto& wp : riverPath) {
            if (!gm.Map().IsCircleWalkable(wp, 10.0f)) {
                std::cerr << "[SmokeTest] FAIL: A* field path crossed unwalkable tile\n";
                return 11;
            }
        }
        std::cout << "[SmokeTest] A* field river-bridge path verified (" << riverPath.size() << " waypoints)\n";
    }
    for (int f = 0; f < 15; ++f) {
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();
    }

    // Test boss_room & A* routing around obsidian pillar with boss clearance
    if (!gm.ChangeMap("boss_room", 11, 14) || !gm.Entities().GetBoss().active) {
        std::cerr << "[SmokeTest] FAIL: Boss room map or boss spawn failed\n";
        return 9;
    }
    {
        Vector2 northOfPillar = gm.Map().TileToWorldCenter(7, 4);
        Vector2 southOfPillar = gm.Map().TileToWorldCenter(7, 9);
        auto pillarPath = gm.Map().FindPath(northOfPillar, southOfPillar, gm.Entities().GetBoss().radius);
        if (pillarPath.empty()) {
            std::cerr << "[SmokeTest] FAIL: A* failed to route boss around pillar\n";
            return 12;
        }
        std::cout << "[SmokeTest] A* boss pillar-detour path verified (" << pillarPath.size() << " waypoints)\n";
    }
    for (int f = 0; f < 15; ++f) {
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();
    }

    // Test SaveManager Memento / Snapshot round-trip (including custom player name) on isolated test slot 99
    {
        constexpr int kTestSlot = 99;
        gm.Save().DeleteSave(kTestSlot);
        gm.StartNewGame("TestKnight");
        gm.ChangeMap("field", 6, 11, false);
        gm.Economy().AddGold(250);
        gm.Economy().BuyItem("sword_iron");
        gm.Entities().GainExp(120);
        gm.Quests().AcceptQuest("q1_slime_hunt");
        for (int i = 0; i < q1Req; ++i) gm.Quests().NotifyTargetKilled("slime");

        // Verify completing first boss quest q3_dokkaebi_king does NOT trigger GameScreen::Victory
        gm.Quests().CompleteQuest("q1_slime_hunt");
        gm.Quests().AcceptQuest("q2_ruin_patrol");
        for (int i = 0; i < 3; ++i) gm.Quests().NotifyTargetKilled("goblin");
        for (int i = 0; i < 2; ++i) gm.Quests().NotifyTargetKilled("skeleton");
        gm.Quests().CompleteQuest("q2_ruin_patrol");
        gm.Quests().AcceptQuest("q3_dokkaebi_king");
        gm.Quests().NotifyTargetKilled("dokkaebi_king");
        gm.Quests().CompleteQuest("q3_dokkaebi_king");
        if (gm.GetScreen() == GameScreen::Victory) {
            std::cerr << "[SmokeTest] FAIL: Completing q3_dokkaebi_king should not show Victory screen\n";
            return 17;
        }
        std::cout << "[SmokeTest] First boss quest completion without Victory screen verified\n";

        int expectedGold = gm.Economy().GetGold();
        int expectedLevel = gm.Entities().GetPlayer().level;
        std::string expectedWeapon = gm.Economy().GetEquippedWeaponId();

        if (!gm.Save().SaveGame(kTestSlot, true) || !gm.Save().HasSaveFile(kTestSlot)) {
            std::cerr << "[SmokeTest] FAIL: SaveManager::SaveGame failed\n";
            return 13;
        }
        // Reset state back to fresh new game
        gm.StartNewGame("OtherName");
        if (gm.Map().GetCurrentMapId() != gm.Data().GetPlayerSpec().startMap || gm.Economy().GetGold() == expectedGold) {
            std::cerr << "[SmokeTest] FAIL: State reset before LoadGame check failed\n";
            gm.Save().DeleteSave(kTestSlot);
            return 14;
        }
        // Restore from Memento snapshot
        if (!gm.ContinueSavedGame(kTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveManager::LoadGame failed\n";
            gm.Save().DeleteSave(kTestSlot);
            return 15;
        }
        bool restoredOk = (gm.Map().GetCurrentMapId() == "field") &&
                          (gm.Entities().GetPlayer().name == "TestKnight") &&
                          (gm.Economy().GetGold() == expectedGold) &&
                          (gm.Economy().GetEquippedWeaponId() == expectedWeapon) &&
                          (gm.Entities().GetPlayer().level == expectedLevel) &&
                          (gm.Quests().GetQuestStatus("q3_dokkaebi_king") == QuestStatus::Completed);
        gm.Save().DeleteSave(kTestSlot);
        if (!restoredOk) {
            std::cerr << "[SmokeTest] FAIL: SaveManager restored state mismatch\n";
            return 16;
        }
        std::cout << "[SmokeTest] SaveManager Memento JSON save/load & custom player name verified\n";
    }

    // Test InputManager custom keybinding rebind, conflict swap, and persistence on isolated temp file
    {
        std::string tmpKb = (fs::path(gm.GetBasePath()) / "saves" / "keybindings_smoketest.json").string();
        int origAttack = gm.Input().GetPrimaryKey(InputAction::Attack);
        int origSkill1 = gm.Input().GetPrimaryKey(InputAction::Skill1);
        int origSkill10 = gm.Input().GetPrimaryKey(InputAction::Skill10);
        if (origSkill1 != KEY_ONE || origSkill10 != KEY_ZERO) {
            std::cerr << "[SmokeTest] FAIL: Default skill_1..skill_10 keybinding mismatch\n";
            return 18;
        }
        // Rebind Attack to Skill1's key -> should swap automatically
        gm.Input().SetPrimaryKey(InputAction::Attack, origSkill1, false);
        if (gm.Input().GetPrimaryKey(InputAction::Attack) != origSkill1 ||
            gm.Input().GetPrimaryKey(InputAction::Skill1) != origAttack) {
            std::cerr << "[SmokeTest] FAIL: InputManager conflict swap failed\n";
            return 18;
        }
        if (!gm.Input().SaveUserBindings(tmpKb)) {
            std::cerr << "[SmokeTest] FAIL: InputManager save failed\n";
            return 19;
        }
        gm.Input().ResetToDefaults(false);
        if (!gm.Input().LoadUserBindings(tmpKb) ||
            gm.Input().GetPrimaryKey(InputAction::Attack) != origSkill1) {
            std::error_code ec;
            fs::remove(tmpKb, ec);
            std::cerr << "[SmokeTest] FAIL: InputManager load failed\n";
            return 20;
        }
        gm.Input().ResetToDefaults(false);
        std::error_code ec;
        fs::remove(tmpKb, ec);

        // Verify IME disassociation state during gameplay (prevents Korean IME VK_PROCESSKEY swallowing WASD/K/Q)
        gm.Input().SyncImeForTextInput(true);
        bool imeOnOk = gm.Input().IsTextInputModeActive();
        gm.UpdateFrame(1.0f / 60.0f); // Playing screen must auto-disable text IME
        bool imeOffOk = !gm.Input().IsTextInputModeActive();
        if (!imeOnOk || !imeOffOk) {
            std::cerr << "[SmokeTest] FAIL: InputManager IME auto-disassociation during gameplay failed\n";
            return 20;
        }
        std::cout << "[SmokeTest] InputManager custom keybinding rebind/swap/save/load & Win32 IME guard verified\n";
    }

    // Test Composable Skill System, Resource Costs (MP/Energy/HP), Expandable Slots (3 -> 10), and Save round-trip
    {
        constexpr int kSkillTestSlot = 98;
        gm.Save().DeleteSave(kSkillTestSlot);
        gm.StartNewGame("SkillTester");

        if (gm.Data().GetSkillCount() < 5 ||
            gm.Skills().GetUnlockedSlotCount() != 3 ||
            gm.Skills().GetMaxSlotCount() != 10) {
            std::cerr << "[SmokeTest] FAIL: SkillManager initial slot config mismatch\n";
            return 23;
        }

        // Expand slots from 3 all the way to 10 (max) and verify cap
        gm.Economy().AddGold(2000);
        for (int s = 3; s < 10; ++s) {
            if (!gm.Skills().ExpandEquipSlot(true, false)) {
                std::cerr << "[SmokeTest] FAIL: ExpandEquipSlot failed at slot " << s << "\n";
                return 24;
            }
        }
        if (gm.Skills().GetUnlockedSlotCount() != 10 || gm.Skills().ExpandEquipSlot(true, false)) {
            std::cerr << "[SmokeTest] FAIL: Max 10 skill slot cap verification failed\n";
            return 25;
        }

        // Equip thunder_stomp into slot 3 (index 3) and cast MP/Energy skills
        if (!gm.Skills().EquipSkill(3, "thunder_stomp", false) ||
            gm.Skills().GetEquippedSkillId(3) != "thunder_stomp") {
            std::cerr << "[SmokeTest] FAIL: EquipSkill into expanded slot failed\n";
            return 26;
        }

        float mpBefore = gm.Entities().GetPlayer().mp;
        float enBefore = gm.Entities().GetPlayer().energy;
        // Slot 0 (whirlwind_slash, Martial) consumes MP (내공); Slot 1 (aegis_heal, Dosul) consumes Energy (기력)
        if (!gm.Skills().TryCastSlot(0) || gm.Entities().GetPlayer().mp >= mpBefore) {
            std::cerr << "[SmokeTest] FAIL: Martial MP skill cast or cost deduction failed\n";
            return 27;
        }
        if (!gm.Skills().TryCastSlot(1) ||
            gm.Entities().GetPlayer().energy >= enBefore ||
            gm.Entities().GetPlayer().status.shieldHp <= 0) {
            std::cerr << "[SmokeTest] FAIL: Dosul Energy shield/heal skill cast failed\n";
            return 28;
        }

        // Test insufficient Energy rejection for Dosul slot 2 (ember_bolt)
        gm.Entities().GetPlayerMutable().energy = 0.0f;
        if (gm.Skills().TryCastSlot(2)) {
            std::cerr << "[SmokeTest] FAIL: Dosul cast succeeded with 0 Energy\n";
            return 29;
        }

        // Test shield absorption on DamagePlayer (disable evasion momentarily for deterministic verification)
        int hpBeforeHit = gm.Entities().GetPlayer().hp;
        int shBeforeHit = gm.Entities().GetPlayer().status.shieldHp;
        gm.Entities().GetPlayerMutable().evasionPct = 0.0f;
        gm.Combat().DamagePlayer(20, gm.Entities().GetPlayer().pos);
        gm.Entities().RecalculatePlayerStats();
        if (gm.Entities().GetPlayer().status.shieldHp >= shBeforeHit || gm.Entities().GetPlayer().hp < hpBeforeHit) {
            std::cerr << "[SmokeTest] FAIL: Shield failed to absorb incoming damage\n";
            return 30;
        }

        // Test Martial/Dosul school classification & Always-on / Conditional Passive Skills
        {
            const SkillSpec* skMartial = gm.Data().GetSkillSpec("whirlwind_slash");
            const SkillSpec* skDosul = gm.Data().GetSkillSpec("aegis_heal");
            const SkillSpec* skAlways = gm.Data().GetSkillSpec("iron_sword_mind");
            const SkillSpec* skLowHp = gm.Data().GetSkillSpec("talisman_aegis");
            const SkillSpec* skOnKill = gm.Data().GetSkillSpec("tiger_blood_surge");
            if (!skMartial || skMartial->school != SkillSchool::Martial || skMartial->kind != SkillKind::Active ||
                !skDosul || skDosul->school != SkillSchool::Dosul || skDosul->kind != SkillKind::Active ||
                !skAlways || skAlways->kind != SkillKind::Passive || skAlways->passiveTrigger != PassiveTrigger::Always ||
                !skLowHp || skLowHp->kind != SkillKind::Passive || skLowHp->passiveTrigger != PassiveTrigger::OnLowHp ||
                !skOnKill || skOnKill->kind != SkillKind::Passive || skOnKill->passiveTrigger != PassiveTrigger::OnKill) {
                std::cerr << "[SmokeTest] FAIL: Skill school/kind/passive_trigger metadata mismatch\n";
                return 53;
            }
            // Passives must never occupy active cast slots
            if (gm.Skills().EquipSkill(0, "iron_sword_mind", false)) {
                std::cerr << "[SmokeTest] FAIL: Passive skill was wrongly equipped into an active slot\n";
                return 54;
            }
            // Always-on Lv.1 passives (iron_sword_mind + blue_cloud_breath) apply bonus stats automatically
            auto pBonus = gm.Skills().GetPassiveBonusStats();
            const auto& pRef = gm.Entities().GetPlayer();
            if (pBonus["atk"] < 4.0f || pBonus["int"] < 3.0f || pRef.armorPen < 2 || pRef.totalInt <= pRef.baseInt) {
                std::cerr << "[SmokeTest] FAIL: Always-on passive bonus stats not applied\n";
                return 55;
            }
            // Level up to Lv.2 -> unlock conditional passives (tiger_blood_surge & talisman_aegis)
            gm.Entities().GainExp(120);
            if (!gm.Skills().IsPassiveActive("tiger_blood_surge") || !gm.Skills().IsPassiveActive("talisman_aegis")) {
                std::cerr << "[SmokeTest] FAIL: Level 2 conditional passives did not unlock\n";
                return 56;
            }
            // Conditional OnLowHp passive triggers shield & starts internal cooldown
            auto& pMut = gm.Entities().GetPlayerMutable();
            pMut.status.Clear();
            pMut.hp = std::max(1, static_cast<int>(pMut.maxHp * 0.30f));
            int lowProcs = gm.Skills().TriggerPassiveEvent(PassiveTrigger::OnLowHp, pMut.pos);
            if (lowProcs < 1 || pMut.status.shieldHp < 70 || gm.Skills().GetPassiveCooldown("talisman_aegis") <= 0.0f) {
                std::cerr << "[SmokeTest] FAIL: OnLowHp conditional passive failed to trigger\n";
                return 57;
            }
            // Must not double-trigger while on internal cooldown
            if (gm.Skills().TriggerPassiveEvent(PassiveTrigger::OnLowHp, pMut.pos) != 0) {
                std::cerr << "[SmokeTest] FAIL: Conditional passive bypassed internal cooldown\n";
                return 58;
            }
            // Conditional OnKill Martial passive restores MP (내공) & grants combat buff
            pMut.mp = 10.0f;
            int killProcs = gm.Skills().TriggerPassiveEvent(PassiveTrigger::OnKill, pMut.pos);
            if (killProcs < 1 || pMut.mp <= 10.0f || pMut.status.atkBuffMult < 1.15f) {
                std::cerr << "[SmokeTest] FAIL: OnKill conditional passive failed to trigger\n";
                return 59;
            }
            std::cout << "[SmokeTest] Martial/Dosul schools & Always-On / Conditional Passive Skills verified\n";
        }

        // Test SaveManager round-trip for expanded skill slots & equipped skills
        if (!gm.Save().SaveGame(kSkillTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame for skill state failed\n";
            return 31;
        }
        gm.StartNewGame("ResetTester");
        if (gm.Skills().GetUnlockedSlotCount() != 3) {
            gm.Save().DeleteSave(kSkillTestSlot);
            std::cerr << "[SmokeTest] FAIL: SkillManager did not reset to 3 slots\n";
            return 32;
        }
        if (!gm.ContinueSavedGame(kSkillTestSlot, true) ||
            gm.Skills().GetUnlockedSlotCount() != 10 ||
            gm.Skills().GetEquippedSkillId(3) != "thunder_stomp") {
            gm.Save().DeleteSave(kSkillTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore expanded skill slots\n";
            return 33;
        }
        gm.Save().DeleteSave(kSkillTestSlot);
        std::cout << "[SmokeTest] Composable SkillManager (MP/Energy/HP costs, 3->10 slots, shield/effects, save/load) verified\n";
    }

    // Test 4 Primary Stats (STR/AGI/INT/LUK), Level-up Stat Points, Quest & Special Equipment Additional Stats, and Save/Load
    {
        constexpr int kStatTestSlot = 97;
        gm.Save().DeleteSave(kStatTestSlot);
        gm.StartNewGame("StatHero");

        const auto& p = gm.Entities().GetPlayer();
        if (p.baseStr != 5 || p.baseAgi != 5 || p.baseInt != 5 || p.baseLuk != 5 || p.statPoints != 3) {
            std::cerr << "[SmokeTest] FAIL: Initial primary stats or stat points mismatch\n";
            return 34;
        }
        int atkBefore = p.atk;
        int mpBefore = p.maxMp;
        float critBefore = p.critChancePct;
        if (!gm.Entities().AllocateStatPoint(PrimaryStat::Strength) ||
            !gm.Entities().AllocateStatPoint(PrimaryStat::Intelligence) ||
            !gm.Entities().AllocateStatPoint(PrimaryStat::Luck)) {
            std::cerr << "[SmokeTest] FAIL: AllocateStatPoint failed\n";
            return 35;
        }
        if (p.atk <= atkBefore || p.maxMp <= mpBefore || p.critChancePct <= critBefore || p.statPoints != 0) {
            std::cerr << "[SmokeTest] FAIL: Primary stat scaling mismatch\n";
            return 36;
        }

        // Level-up grants stat points
        gm.Entities().GainExp(120);
        if (p.level < 2 || p.statPoints < 5) {
            std::cerr << "[SmokeTest] FAIL: Level-up did not grant stat points\n";
            return 37;
        }

        // Quest completion grants permanent additional stats (q1 -> evasion +3%, gold_bonus +5%, stat_points +2)
        float evBefore = p.evasionPct;
        gm.Quests().AcceptQuest("q1_slime_hunt");
        for (int i = 0; i < q1Req; ++i) gm.Quests().NotifyTargetKilled("slime");
        gm.Quests().CompleteQuest("q1_slime_hunt");
        if (p.evasionPct <= evBefore || p.permanentBonusStats.find("evasion") == p.permanentBonusStats.end()) {
            std::cerr << "[SmokeTest] FAIL: Quest permanent bonus stats were not granted\n";
            return 38;
        }

        // Special equipment (sword_ember) & passive relic (sansin_jade) grant additional stats
        gm.Economy().AddItem("sword_ember", 1);
        gm.Economy().UseOrEquipItem("sword_ember");
        gm.Economy().AddItem("sansin_jade", 1);
        if (p.lifestealPct <= 0.0f || p.armorPen <= 0 || p.totalStr <= p.baseStr || p.totalLuk <= p.baseLuk) {
            std::cerr << "[SmokeTest] FAIL: Special equipment / relic bonus stats not applied\n";
            return 39;
        }

        // SaveManager round-trip preserves base stats, stat points, and permanent quest bonus stats
        int expectedStr = p.baseStr;
        int expectedPts = p.statPoints;
        float expectedLifesteal = p.lifestealPct;
        if (!gm.Save().SaveGame(kStatTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame for stat state failed\n";
            return 40;
        }
        gm.StartNewGame("FreshReset");
        if (!gm.ContinueSavedGame(kStatTestSlot, true) ||
            gm.Entities().GetPlayer().baseStr != expectedStr ||
            gm.Entities().GetPlayer().statPoints != expectedPts ||
            gm.Entities().GetPlayer().lifestealPct != expectedLifesteal) {
            gm.Save().DeleteSave(kStatTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore primary/bonus stats\n";
            return 41;
        }
        gm.Save().DeleteSave(kStatTestSlot);
        std::cout << "[SmokeTest] Primary Stats (STR/AGI/INT/LUK), Level-up Points, Quest/Gear Additional Stats & Save/Load verified\n";
    }

    // Test Non-Combat Village Quests (talk / gather / deliver) & Specialized NPC Roles (blacksmith / innkeeper / dosa)
    {
        constexpr int kVillageTestSlot = 96;
        gm.Save().DeleteSave(kVillageTestSlot);
        gm.StartNewGame("JoseonHero");

        // 1. Non-combat Talk quest (q9_village_tour)
        if (!gm.Quests().AcceptQuest("q9_village_tour")) {
            std::cerr << "[SmokeTest] FAIL: Accept q9_village_tour failed\n";
            return 42;
        }
        gm.Quests().NotifyNpcTalked("npc_blacksmith");
        gm.Quests().NotifyNpcTalked("npc_innkeeper");
        gm.Quests().NotifyNpcTalked("npc_dosa");
        if (gm.Quests().GetQuestStatus("q9_village_tour") != QuestStatus::ReadyToTurnIn ||
            !gm.Quests().CompleteQuest("q9_village_tour") ||
            gm.Economy().GetItemCount("rice_cake") < 2) {
            std::cerr << "[SmokeTest] FAIL: Non-combat talk quest q9_village_tour failed\n";
            return 43;
        }

        // 2. Non-combat Gather + Deliver quest (q10_herb_gathering)
        int cakesBefore = gm.Economy().GetItemCount("rice_cake");
        if (!gm.Quests().AcceptQuest("q10_herb_gathering")) {
            std::cerr << "[SmokeTest] FAIL: Accept q10_herb_gathering failed\n";
            return 44;
        }
        for (int i = 0; i < 4; ++i) gm.Quests().NotifyGathered("herb");
        if (gm.Quests().GetQuestStatus("q10_herb_gathering") != QuestStatus::ReadyToTurnIn ||
            !gm.Quests().CompleteQuest("q10_herb_gathering") ||
            gm.Economy().GetItemCount("rice_cake") != cakesBefore - 1) {
            std::cerr << "[SmokeTest] FAIL: Non-combat gather/deliver quest q10_herb_gathering failed\n";
            return 45;
        }

        // 3. Blacksmith Enhancement (+ATK/+DEF/+HP) & Save/Load persistence
        gm.Economy().AddGold(1000);
        int atkBeforeEnh = gm.Entities().GetPlayer().atk;
        int defBeforeEnh = gm.Entities().GetPlayer().def;
        if (!gm.Economy().EnhanceWeapon() || !gm.Economy().EnhanceArmor() ||
            gm.Entities().GetPlayer().atk <= atkBeforeEnh ||
            gm.Entities().GetPlayer().def <= defBeforeEnh) {
            std::cerr << "[SmokeTest] FAIL: Blacksmith enhancement failed\n";
            return 46;
        }

        // 4. Innkeeper Meal Buff & Dosa Stat Reset / Blessing
        if (!gm.Entities().ApplyInnkeeperMeal(2) ||
            gm.Entities().GetPlayer().status.atkBuffMult <= 1.2f ||
            gm.Entities().GetPlayer().status.shieldHp < 60) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper meal buff failed\n";
            return 47;
        }
        gm.Entities().AllocateStatPoint(PrimaryStat::Strength);
        gm.Entities().AllocateStatPoint(PrimaryStat::Agility);
        int investedBefore = gm.Entities().GetInvestedStatPoints();
        int ptsBeforeReset = gm.Entities().GetPlayer().statPoints;
        if (investedBefore < 2 || !gm.Entities().ResetAllocatedStats(100) ||
            gm.Entities().GetInvestedStatPoints() != 0 ||
            gm.Entities().GetPlayer().statPoints != ptsBeforeReset + investedBefore ||
            !gm.Entities().ApplyDosaBlessing(50)) {
            std::cerr << "[SmokeTest] FAIL: Dosa stat reset or blessing failed\n";
            return 48;
        }

        // Save/Load enhancement levels round-trip
        if (!gm.Save().SaveGame(kVillageTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame for village/enhance state failed\n";
            return 49;
        }
        gm.StartNewGame("ResetVillage");
        if (!gm.ContinueSavedGame(kVillageTestSlot, true) ||
            gm.Economy().GetWeaponEnhanceLevel() != 1 ||
            gm.Economy().GetArmorEnhanceLevel() != 1 ||
            gm.Quests().GetQuestStatus("q10_herb_gathering") != QuestStatus::Completed) {
            gm.Save().DeleteSave(kVillageTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore enhance levels / village quests\n";
            return 50;
        }
        gm.Save().DeleteSave(kVillageTestSlot);
        std::cout << "[SmokeTest] Non-combat village quests (talk/gather/deliver) & NPC roles (blacksmith/innkeeper/dosa) verified\n";
    }

    // Test Exit & Save confirmation UI flow (window-close interception -> save & quit on isolated slot 99)
    {
        constexpr int kExitTestSlot = 99;
        gm.Save().DeleteSave(kExitTestSlot);
        gm.StartNewGame("ExitTester");
        gm.SetShouldQuit(false);
        gm.RequestExitDialog();
        if (!gm.UI().IsExitDialogOpen() || !gm.UI().IsBlockingGameplayInput() || gm.ShouldQuit()) {
            std::cerr << "[SmokeTest] FAIL: RequestExitDialog did not open modal or quit prematurely\n";
            return 21;
        }
        // Render unified ESC system menu (Tab 0: Save/Load Slots + Tab 1: Keybinding Settings)
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();
        gm.UI().OpenSystemMenu(1);
        if (!gm.UI().IsSettingsOpen() || gm.UI().GetSystemMenuTab() != 1) {
            std::cerr << "[SmokeTest] FAIL: OpenSystemMenu(1) did not switch to keybinding tab\n";
            return 23;
        }
        gm.RenderFrame();
        gm.ConfirmQuit(true, kExitTestSlot);
        if (!gm.ShouldQuit() || !gm.Save().HasSaveFile(kExitTestSlot)) {
            gm.Save().DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: gm.ConfirmQuit(saveBeforeQuit=true) failed\n";
            return 22;
        }
        SaveSlotSummary summary = gm.Save().GetSlotSummary(kExitTestSlot);
        if (!summary.exists || summary.playerName != "ExitTester" || summary.level < 1) {
            gm.Save().DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager::GetSlotSummary failed to parse saved slot\n";
            return 24;
        }
        // Verify launching utility panels from ESC keeps ESC menu open underneath & supports drag offsets + Z-order
        gm.UI().OpenUtilityPanelFromSystemMenu("stats_panel");
        gm.UI().SetPanelDragOffset("exit_panel", Vector2{-30.0f, 10.0f});
        gm.UI().SetPanelDragOffset("stats_panel", Vector2{45.0f, -15.0f});
        gm.RenderFrame();
        if (!gm.UI().IsExitDialogOpen() || !gm.UI().IsStatsOpen() ||
            gm.UI().GetTopmostOpenPanelId() != "stats_panel" ||
            std::fabs(gm.UI().GetPanelDragOffset("stats_panel").x - 45.0f) > 1.0f) {
            gm.Save().DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: ESC utility overlay or panel drag offset failed\n";
            return 33;
        }
        gm.UI().OpenUtilityPanelFromSystemMenu("world_map_panel");
        gm.RenderFrame();
        if (!gm.UI().IsExitDialogOpen() || !gm.UI().IsWorldMapOpen() ||
            gm.UI().GetTopmostOpenPanelId() != "world_map_panel") {
            gm.Save().DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: ESC world map overlay did not keep ESC menu open\n";
            return 34;
        }
        gm.UI().ResetAllPanelOffsets();
        gm.UI().CloseAllPanels();
        gm.Save().DeleteSave(kExitTestSlot);
        gm.SetShouldQuit(false);
        std::cout << "[SmokeTest] Unified ESC System Menu (Non-Closing Utility Overlays + Z-Order + Drag + Save/Load + Keybinds) verified\n";
    }

    // Test Dedicated Consumable Quick-Item Bar (4 freely assignable slots, right-click cycle, 0.4s global cooldown, Save/Load)
    {
        constexpr int kQuickItemSlot = 92;
        gm.Save().DeleteSave(kQuickItemSlot);
        gm.StartNewGame("QuickItemTester");
        auto& eco = gm.Economy();
        eco.AddItem("potion_hp", 3);
        eco.AddItem("rice_cake", 2);

        if (eco.GetQuickItemSlot(0).empty() || !eco.SetQuickItemSlot(0, "rice_cake", false) ||
            eco.GetQuickItemSlot(0) != "rice_cake") {
            std::cerr << "[SmokeTest] FAIL: Quick item slot assignment failed\n";
            return 25;
        }
        // Verify direct target-slot assignment (1..4) with swap & clear semantics
        eco.SetQuickItemSlot(3, "", false);
        if (!eco.AssignConsumableToSlot(3, "rice_cake", false) ||
            eco.GetQuickItemSlot(3) != "rice_cake" || !eco.GetQuickItemSlot(0).empty() ||
            !eco.AssignConsumableToSlot(3, "", false) || !eco.GetQuickItemSlot(3).empty()) {
            std::cerr << "[SmokeTest] FAIL: AssignConsumableToSlot direct assign/swap/clear failed\n";
            return 25;
        }
        eco.SetQuickItemSlot(0, "rice_cake", false);
        gm.UI().OpenUtilityPanelFromSystemMenu("inventory_panel");
        gm.RenderFrame();
        gm.UI().CloseAllPanels();
        std::string beforeCycle = eco.GetQuickItemSlot(0);
        if (!eco.CycleQuickItemSlot(0) || eco.GetQuickItemSlot(0) == beforeCycle) {
            std::cerr << "[SmokeTest] FAIL: Quick item right-click cycle failed\n";
            return 26;
        }
        eco.SetQuickItemSlot(0, "potion_hp", false);
        eco.SetQuickItemSlot(1, "rice_cake", false);

        // Verify 0.4s global consumable cooldown blocks rapid double-use
        auto& p = gm.Entities().GetPlayerMutable();
        p.hp = std::max(1, p.maxHp - 80);
        int hpCountBefore = eco.GetItemCount("potion_hp");
        int rcCountBefore = eco.GetItemCount("rice_cake");
        if (!eco.UseQuickItemSlot(0) || eco.GetItemCount("potion_hp") != hpCountBefore - 1 ||
            eco.GetConsumableCooldown() <= 0.3f) {
            std::cerr << "[SmokeTest] FAIL: Quick item slot 0 use or 0.4s cooldown start failed\n";
            return 27;
        }
        if (eco.UseQuickItemSlot(1) || eco.GetItemCount("rice_cake") != rcCountBefore) {
            std::cerr << "[SmokeTest] FAIL: 0.4s global consumable cooldown did not block rapid second use\n";
            return 28;
        }
        eco.Update(0.45f);
        if (eco.GetConsumableCooldown() > 0.0f) {
            std::cerr << "[SmokeTest] FAIL: Consumable cooldown did not expire after 0.45s\n";
            return 29;
        }
        p.hp = std::max(1, p.maxHp - 80);
        if (!eco.UseQuickItemSlot(1) || eco.GetItemCount("rice_cake") != rcCountBefore - 1) {
            std::cerr << "[SmokeTest] FAIL: Quick item slot 1 failed after cooldown expiry\n";
            return 30;
        }

        // Verify Save/Load persistence of custom quick_item_slots
        eco.SetQuickItemSlot(2, "talisman_disguise", false);
        if (!gm.Save().SaveGame(kQuickItemSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame failed during quick item slot test\n";
            return 31;
        }
        eco.SetQuickItemSlot(2, "potion_hp", false);
        if (!gm.Save().LoadGame(kQuickItemSlot, true) ||
            eco.GetQuickItemSlot(2) != "talisman_disguise") {
            gm.Save().DeleteSave(kQuickItemSlot);
            std::cerr << "[SmokeTest] FAIL: Quick item slot assignment did not persist across Save/Load\n";
            return 32;
        }
        gm.Save().DeleteSave(kQuickItemSlot);
        gm.RenderFrame();
        std::cout << "[SmokeTest] Dedicated Consumable Quick-Item Bar (4 slots, cycle, 0.4s GCD, Save/Load) verified\n";
    }

    // Test UTF-8 Korean UI text wrapping & truncation overflow guards
    {
        const NpcSpec* pond = gm.Data().GetNpcSpec("npc_healer");
        std::string sample = pond ? pond->greeting : gm.Data().GetText("toast.welcome");
        constexpr float kBoxW = 240.0f;
        auto wrapped = gm.Resources().WrapTextKR(sample, kBoxW, 15.5f);
        if (wrapped.size() < 2) {
            std::cerr << "[SmokeTest] FAIL: WrapTextKR did not wrap long Korean text\n";
            return 51;
        }
        for (const auto& line : wrapped) {
            if (gm.Resources().MeasureTextKR(line, 15.5f) > kBoxW + 1.0f) {
                std::cerr << "[SmokeTest] FAIL: Wrapped line exceeded maxWidth\n";
                return 52;
            }
        }
        std::string truncated = gm.Resources().TruncateTextKR(sample, 110.0f, 15.5f);
        if (truncated.empty() || gm.Resources().MeasureTextKR(truncated, 15.5f) > 111.0f) {
            std::cerr << "[SmokeTest] FAIL: TruncateTextKR exceeded maxWidth\n";
            return 53;
        }
        std::cout << "[SmokeTest] UTF-8 Korean UI wrap & fit overflow guards verified (" << wrapped.size() << " wrapped lines)\n";
    }

    // Test Open-World Engine Systems (Frustum Culling, 16x16 Chunk Cache, Baked Minimap, Seamless Regions & SpatialGrid AOI)
    {
        gm.StartNewGame("OpenWorldTester");
        gm.ChangeMap("town", 15, 14, false);
        gm.SnapCameraToPlayer();
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();

        int totalTiles = gm.Map().GetWidth() * gm.Map().GetHeight();
        if (!gm.Map().HasMinimapTexture() ||
            gm.Map().GetMinimapTexture().width != gm.Map().GetWidth() ||
            gm.Map().GetMinimapTexture().height != gm.Map().GetHeight()) {
            std::cerr << "[SmokeTest] FAIL: Baked minimap texture invalid\n";
            return 60;
        }
        if (gm.Map().GetLastDrawnChunkCount() < 1 ||
            gm.Map().GetCachedChunkCount() < 1 ||
            gm.Map().GetLastVisibleTileCount() >= totalTiles) {
            std::cerr << "[SmokeTest] FAIL: Frustum culling or 16x16 chunk RenderTexture2D cache failed\n";
            return 61;
        }

        // Seamless Region transition inside town (town_village safe -> town_backhill combat)
        if (!gm.Map().GetActiveRegion() || gm.Map().GetActiveRegion()->id != "town_village" ||
            !gm.Map().IsSafeZoneAt(gm.Entities().GetPlayer().pos)) {
            std::cerr << "[SmokeTest] FAIL: Initial seamless region detection failed\n";
            return 62;
        }
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(30, 12);
        gm.UpdateFrame(1.0f / 60.0f);
        if (!gm.Map().GetActiveRegion() || gm.Map().GetActiveRegion()->id != "town_backhill" ||
            gm.Map().IsSafeZoneAt(gm.Entities().GetPlayer().pos)) {
            std::cerr << "[SmokeTest] FAIL: Seamless region transition (town_village -> town_backhill) failed\n";
            return 63;
        }

        // SpatialGrid AOI Active Bubble Sleep/Wake & Neighbor Query
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(2, 12);
        gm.SnapCameraToPlayer();
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();
        std::vector<size_t> nearWest;
        gm.Entities().QueryMonstersInRadius(gm.Entities().GetPlayer().pos, 150.0f, nearWest);
        std::vector<size_t> nearBackhill;
        gm.Entities().QueryMonstersInRadius(gm.Map().TileToWorldCenter(30, 12), 260.0f, nearBackhill);
        if (gm.Entities().GetLastSleepingMonsterCount() < 1 || !nearWest.empty() || nearBackhill.empty()) {
            std::cerr << "[SmokeTest] FAIL: SpatialGrid AOI sleep/wake or neighbor query failed\n";
            return 64;
        }
        std::cout << "[SmokeTest] Open-World systems (Frustum Culling, "
                  << gm.Map().GetLastDrawnChunkCount() << " cached 16x16 chunks, Baked Minimap, Seamless Regions, "
                  << "SpatialGrid AOI sleeping=" << gm.Entities().GetLastSleepingMonsterCount() << ") verified\n";
    }

    // Test Warp Label Proximity Rendering & interact_only vs Auto-Step-In Warp Separation
    {
        gm.StartNewGame("WarpTester");
        gm.ChangeMap("town", 15, 14, false);
        const WarpSpec* elderDoor = gm.Map().FindWarpAtWorldPos(gm.Map().TileToWorldCenter(15, 4));
        const WarpSpec* bossGate = gm.Map().FindWarpAtWorldPos(gm.Map().TileToWorldCenter(82, 4));
        if (!elderDoor || !elderDoor->interactOnly || elderDoor->label.empty() ||
            !bossGate || bossGate->interactOnly || bossGate->label.empty()) {
            std::cerr << "[SmokeTest] FAIL: WarpSpec interact_only/label metadata invalid\n";
            return 65;
        }

        // Standing on interact_only doorway MUST NOT auto-warp
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(15, 4);
        gm.Entities().GetPlayerMutable().warpCooldownTimer = 0.0f;
        gm.SnapCameraToPlayer();
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();
        if (gm.Map().GetCurrentMapId() != "town") {
            std::cerr << "[SmokeTest] FAIL: interact_only warp auto-triggered on step-in\n";
            return 66;
        }

        // Pressing Interact ([E]) on interact_only doorway enters interior_elder
        if (!gm.Entities().TryInteractWarp() || gm.Map().GetCurrentMapId() != "interior_elder") {
            std::cerr << "[SmokeTest] FAIL: TryInteractWarp failed to enter interior_elder\n";
            return 67;
        }
        gm.RenderFrame();

        // Stepping on interior_elder interact_only exit MUST NOT auto-exit, while TryInteractWarp returns to town
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(7, 10);
        gm.Entities().GetPlayerMutable().warpCooldownTimer = 0.0f;
        gm.UpdateFrame(1.0f / 60.0f);
        if (gm.Map().GetCurrentMapId() != "interior_elder") {
            std::cerr << "[SmokeTest] FAIL: interior_elder interact_only exit auto-triggered\n";
            return 68;
        }
        if (!gm.Entities().TryInteractWarp() || gm.Map().GetCurrentMapId() != "town") {
            std::cerr << "[SmokeTest] FAIL: TryInteractWarp failed to return from interior_elder to town\n";
            return 69;
        }

        // Stepping on automatic step-in portal (interact_only == false) MUST auto-warp into boss_room
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(82, 4);
        gm.Entities().GetPlayerMutable().warpCooldownTimer = 0.0f;
        gm.SnapCameraToPlayer();
        gm.UpdateFrame(1.0f / 60.0f);
        if (gm.Map().GetCurrentMapId() != "boss_room") {
            std::cerr << "[SmokeTest] FAIL: Automatic step-in warp (boss_room) did not trigger\n";
            return 70;
        }
        std::cout << "[SmokeTest] Warp proximity labels & interact_only vs auto step-in warps verified\n";
    }

    // Test Roll (뇌려타곤) animation/physics & Dedicated Gyeonggong (경공) Skill System + Save/Load
    {
        gm.StartNewGame("GyeonggongTester");
        const auto& pSpec = gm.Data().GetPlayerSpec();
        if (pSpec.anim.rollArtId != 104 || gm.Resources().GetTexture(104).id == 0 ||
            pSpec.dashSpeed > 260.0f || pSpec.dashCooldown > 0.7f ||
            gm.Input().GetPrimaryKey(InputAction::Gyeonggong) <= 0) {
            std::cerr << "[SmokeTest] FAIL: Roll sprite/physics or Gyeonggong keybinding invalid\n";
            return 71;
        }

        // Verify Gyeonggong is equipped in its dedicated slot and rejected from normal active slots
        if (gm.Skills().GetEquippedGyeonggongId() != "wind_step_gyeonggong" ||
            gm.Skills().EquipSkill(0, "wind_step_gyeonggong", false)) {
            std::cerr << "[SmokeTest] FAIL: Gyeonggong dedicated slot isolation failed\n";
            return 72;
        }

        // Verify Roll animation state renders cleanly
        auto& p = gm.Entities().GetPlayerMutable();
        p.dashTimer = pSpec.dashDuration;
        p.dashDurationTotal = pSpec.dashDuration;
        p.dashSpeed = pSpec.dashSpeed;
        p.dashIsRoll = true;
        p.animState = AnimState::Roll;
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();
        if (p.animState != AnimState::Roll) {
            std::cerr << "[SmokeTest] FAIL: Roll AnimState did not stay active during roll\n";
            return 73;
        }

        // Clear roll, then cast Gyeonggong (Martial -> consumes MP 내공) and verify distinct dashSpeed (> roll speed), speed buff & cooldown
        p.dashTimer = 0.0f;
        p.dashIsRoll = false;
        p.mp = static_cast<float>(p.maxMp);
        float mpBeforeGyeong = p.mp;
        if (!gm.Skills().TryCastGyeonggong() ||
            p.dashIsRoll || p.dashSpeed <= pSpec.dashSpeed + 50.0f ||
            p.status.speedBuffMult < 1.3f ||
            gm.Skills().GetGyeonggongCooldown() <= 0.0f ||
            p.mp >= mpBeforeGyeong) {
            std::cerr << "[SmokeTest] FAIL: Gyeonggong skill cast/dash_impulse speed/buff failed\n";
            return 74;
        }
        gm.RenderFrame();

        // Verify Gyeonggong save/load persistence in isolated slot 97
        gm.Save().DeleteSave(97);
        if (!gm.Save().SaveGame(97, false)) {
            std::cerr << "[SmokeTest] FAIL: Gyeonggong SaveGame failed\n";
            return 75;
        }
        gm.Skills().UnequipGyeonggong();
        if (!gm.Skills().GetEquippedGyeonggongId().empty() ||
            !gm.Save().LoadGame(97, false) ||
            gm.Skills().GetEquippedGyeonggongId() != "wind_step_gyeonggong") {
            gm.Save().DeleteSave(97);
            std::cerr << "[SmokeTest] FAIL: Gyeonggong LoadGame restoration failed\n";
            return 76;
        }
        gm.Save().DeleteSave(97);
        std::cout << "[SmokeTest] Roll (뇌려타곤 8-dir anim) & Dedicated Gyeonggong Skill System verified\n";
    }

    // Test Stage 1 Equipment Visuals (HSV Hue-Band Palette Swap Shader + 8-Dir Weapon Socket + HD-2D render_size separation)
    {
        gm.StartNewGame("VisualTester");
        if (!gm.Resources().HasPaletteSwapShader()) {
            std::cerr << "[SmokeTest] FAIL: Armor HSV palette-swap GLSL shader failed to compile\n";
            return 77;
        }
        const auto& pSpec = gm.Data().GetPlayerSpec();
        const Texture2D& pIdleTex = gm.Resources().GetTexture(pSpec.anim.idleArtId);
        const Texture2D& pAtkKiTex = gm.Resources().GetTexture(pSpec.anim.attackKiArtId);
        const Texture2D& pAtkDrawTex = gm.Resources().GetTexture(pSpec.anim.attackDrawArtId);
        const NpcSpec* elderSpec = gm.Data().GetNpcSpec("npc_elder");
        const Texture2D& elderTex = elderSpec ? gm.Resources().GetTexture(elderSpec->artId) : Texture2D{};
        WeaponSocketFrame wsCheck;
        if (pSpec.anim.frameWidth != 96 || pSpec.anim.frameHeight != 96 ||
            pSpec.anim.renderWidth != 48.0f || pSpec.anim.renderHeight != 48.0f ||
            pIdleTex.width != 384 || pIdleTex.height != 768 ||
            pAtkKiTex.width != 384 || pAtkKiTex.height != 768 ||
            pAtkDrawTex.width != 384 || pAtkDrawTex.height != 768 ||
            !gm.Data().GetWeaponSocket(103, Direction8::Down, 1, wsCheck) ||
            !gm.Data().GetWeaponSocket(105, Direction8::Right, 2, wsCheck) ||
            !gm.Data().GetWeaponSocket(106, Direction8::Up, 1, wsCheck) ||
            !elderSpec || elderSpec->frameSize != 80 || elderSpec->renderSize != 40.0f ||
            elderTex.width != 320 || elderTex.height != 80) {
            std::cerr << "[SmokeTest] FAIL: HD-2D frame_size/render_size, 3-style attack sheets, or weapon_sockets.json mismatch\n";
            return 80;
        }

        const ItemSpec* emberSword = gm.Data().GetItemSpec("sword_ember");
        const ItemSpec* dragonscaleArmor = gm.Data().GetItemSpec("armor_dragonscale");
        if (!emberSword || !emberSword->visual.hasSlashTint || emberSword->visual.weaponArtId != 510 ||
            !dragonscaleArmor || !dragonscaleArmor->visual.hasPaletteSwap || !dragonscaleArmor->visual.hasAura) {
            std::cerr << "[SmokeTest] FAIL: ItemVisualSpec data missing for sword_ember/armor_dragonscale\n";
            return 78;
        }

        gm.Economy().AddItem("sword_ember", 1);
        gm.Economy().UseOrEquipItem("sword_ember");
        gm.Economy().AddItem("armor_dragonscale", 1);
        gm.Economy().UseOrEquipItem("armor_dragonscale");

        Color emberSlash = gm.Combat().GetEquippedWeaponSlashTint();
        if (emberSlash.r < 220 || emberSlash.b > 100) {
            std::cerr << "[SmokeTest] FAIL: Equipped weapon slash tint mismatch\n";
            return 79;
        }

        // Render equipped visuals across North/South Z-order and Idle/Walk/Attack/Roll states
        auto& p = gm.Entities().GetPlayerMutable();
        p.dir = Direction8::Down;
        p.animState = AnimState::Attack;
        p.animFrame = 1;
        gm.Combat().PerformPlayerMeleeAttack();
        gm.RenderFrame();

        p.dir = Direction8::Up;
        p.animState = AnimState::Walk;
        gm.RenderFrame();

        p.animState = AnimState::Idle;
        gm.RenderFrame();

        p.animState = AnimState::Roll;
        gm.RenderFrame();
        std::cout << "[SmokeTest] HD-2D render_size decoupling (96->48 player, 80->40 NPC) & HSV Palette Swap / Weapon Socket verified\n";
    }

    // Test Dosul Casting Animation (Art ID 107) & Dynamic Behind-Character Circular Hanja/Hangul Halo FX
    {
        gm.StartNewGame("DosulTester");
        const auto& pSpec = gm.Data().GetPlayerSpec();
        const Texture2D& dosulTex = gm.Resources().GetTexture(pSpec.anim.dosulArtId);
        const SkillSpec* emberSpec = gm.Data().GetSkillSpec("ember_bolt");
        const SkillSpec* aegisSpec = gm.Data().GetSkillSpec("aegis_heal");
        if (pSpec.anim.dosulArtId != 107 || dosulTex.width != 384 || dosulTex.height != 768 ||
            !emberSpec || emberSpec->castGlyph != "火" ||
            !aegisSpec || aegisSpec->castGlyph != "護") {
            std::cerr << "[SmokeTest] FAIL: Dosul animation spec (107) or cast_glyph JSON metadata mismatch\n";
            return 81;
        }
        Vector2 glyphSz = gm.Resources().MeasureDosulGlyph("火", 24.0f);
        if (!gm.Resources().HasDosulFont() ||
            gm.Resources().GetDosulFont().texture.id == GetFontDefault().texture.id ||
            glyphSz.x <= 4.0f || glyphSz.y <= 4.0f) {
            std::cerr << "[SmokeTest] FAIL: Dosul TTF glyph font failed to load (or silently fell back to default font)\n";
            return 82;
        }
        for (const auto& sk : gm.Data().GetAllSkills()) {
            if (!sk.castGlyph.empty() && !gm.Resources().HasDosulGlyphs(sk.castGlyph)) {
                std::cerr << "[SmokeTest] FAIL: Missing rasterized glyph in Dosul font for skill '" << sk.id << "'\n";
                return 86;
            }
        }

        // Cast Dosul active skill -> must enter AnimState::DosulCast and ignite behind-character '火' halo
        if (!gm.Skills().TryCastSkillById("ember_bolt", true)) {
            std::cerr << "[SmokeTest] FAIL: Failed to cast Dosul skill ember_bolt\n";
            return 83;
        }
        const auto& pDosul = gm.Entities().GetPlayer();
        if (pDosul.animState != AnimState::DosulCast || pDosul.dosulCastTimer <= 0.0f ||
            pDosul.dosulHaloTimer <= 0.0f || pDosul.dosulHaloGlyph != "火") {
            std::cerr << "[SmokeTest] FAIL: Dosul cast did not activate DosulCast anim or dynamic halo FX\n";
            return 84;
        }
        gm.RenderFrame();
        gm.UpdateFrame(0.12f);
        gm.RenderFrame();

        // Cast Martial active skill -> must use AnimState::Attack (not DosulCast)
        if (!gm.Skills().TryCastSkillById("whirlwind_slash", true) ||
            gm.Entities().GetPlayer().animState != AnimState::Attack) {
            std::cerr << "[SmokeTest] FAIL: Martial skill cast did not stay on AnimState::Attack\n";
            return 85;
        }
        std::cout << "[SmokeTest] DosulCast animation (107) & dynamic behind-character JSON glyph halo FX ('火'/'護') verified\n";
    }

    // Test Special Stat '도력(doryeok)', Low Natural Regen, Dedicated Recovery Skills & Main Story 1 Chain
    {
        gm.StartNewGame("DoryeokTester");
        const auto& p0 = gm.Entities().GetPlayer();
        int initMaxEn = p0.maxEnergy;
        float initDosulPow = p0.dosulPowerMult;
        if (p0.totalDoryeok != 0 || p0.mpRegenPerSec >= 2.5f || p0.energyRegenPerSec > 2.0f) {
            std::cerr << "[SmokeTest] FAIL: Initial Doryeok or low natural regen spec mismatch\n";
            return 87;
        }
        // Leveling up must NOT increase special stat Doryeok
        gm.Entities().GainExp(120);
        if (gm.Entities().GetPlayer().totalDoryeok != 0) {
            std::cerr << "[SmokeTest] FAIL: Special stat Doryeok wrongly increased via level-up\n";
            return 88;
        }
        int maxEnAfterLv = gm.Entities().GetPlayer().maxEnergy;
        float dosulPowAfterLv = gm.Entities().GetPlayer().dosulPowerMult;

        // Granting +5 Doryeok via story reward increases Max Energy (+75) & Dosul Power (+40%)
        gm.Entities().GrantPermanentBonusStats({{"doryeok", 5.0f}}, false);
        const auto& pDor = gm.Entities().GetPlayer();
        if (pDor.totalDoryeok != 5 ||
            pDor.maxEnergy != maxEnAfterLv + 75 ||
            pDor.dosulPowerMult < dosulPowAfterLv + 0.39f) {
            std::cerr << "[SmokeTest] FAIL: Doryeok scaling on MaxEnergy or DosulPower mismatch\n";
            return 89;
        }

        // Dedicated recovery skills: inner_breath_meditation (2.2s Casting + Meditate anim + Stun cancel -> MP) & spirit_draw_ritual (Energy + '氣' halo)
        auto& pMut = gm.Entities().GetPlayerMutable();
        pMut.mp = 10.0f;
        pMut.energy = 10.0f;
        pMut.status.stunTimer = 0.0f;

        // 1. Verify Casting starts in Meditate pose, does NOT restore MP immediately, and cancels completely on Stun
        if (!gm.Skills().TryCastSkillById("inner_breath_meditation", true) ||
            !gm.Skills().IsCasting() ||
            gm.Entities().GetPlayer().animState != AnimState::Meditate ||
            gm.Entities().GetPlayer().mp >= 25.0f) {
            std::cerr << "[SmokeTest] FAIL: inner_breath_meditation did not enter casting/meditate state\n";
            return 90;
        }
        gm.Skills().Update(0.5f);
        gm.RenderFrame(); // Renders animated qi_gather casting FX & overhead cast progress bar
        pMut.status.stunTimer = 0.6f;
        gm.Skills().OnPlayerStunned();
        if (gm.Skills().IsCasting() || gm.Entities().GetPlayer().mp >= 25.0f) {
            std::cerr << "[SmokeTest] FAIL: Stun did not cancel active skill casting\n";
            return 90;
        }

        // 2. Verify mastery-tier meditate sprite switching (108 base -> 109 10할 breakthrough ready -> 110 극성)
        auto prevMedMastery = gm.Skills().GetSkillMastery("inner_breath_meditation");
        gm.Skills().SetSkillMastery("inner_breath_meditation", 1, 0.0f, 0);
        int artBase = gm.Entities().ResolvePlayerMeditateArtId();
        gm.Skills().SetSkillMastery("inner_breath_meditation", 1, 100.0f, 0);
        int artBreak = gm.Entities().ResolvePlayerMeditateArtId();
        gm.Skills().SetSkillMastery("inner_breath_meditation", 13, 0.0f, 1);
        int artGeuk = gm.Entities().ResolvePlayerMeditateArtId();
        gm.Skills().SetSkillMastery("inner_breath_meditation", prevMedMastery.tier, prevMedMastery.masteryPct, prevMedMastery.peakTrialStage);
        if (artBase != 108 || artBreak != 109 || artGeuk != 110) {
            std::cerr << "[SmokeTest] FAIL: Mastery-tier meditate sprite switching mismatch ("
                      << artBase << "/" << artBreak << "/" << artGeuk << ")\n";
            return 90;
        }

        // 3. Verify full 2.2s cast completes and restores MP (+45)
        pMut.status.stunTimer = 0.0f;
        pMut.mp = 10.0f;
        if (!gm.Skills().TryCastSkillById("inner_breath_meditation", true) || !gm.Skills().IsCasting()) {
            std::cerr << "[SmokeTest] FAIL: inner_breath_meditation failed to restart cast\n";
            return 90;
        }
        for (int step = 0; step < 25; ++step) {
            gm.Skills().Update(0.1f);
        }
        if (gm.Skills().IsCasting() || gm.Entities().GetPlayer().mp < 50.0f) {
            std::cerr << "[SmokeTest] FAIL: inner_breath_meditation failed to complete cast and restore MP\n";
            return 90;
        }
        if (!gm.Skills().TryCastSkillById("spirit_draw_ritual", true) ||
            gm.Entities().GetPlayer().energy < 50.0f ||
            gm.Entities().GetPlayer().dosulHaloGlyph != "氣") {
            std::cerr << "[SmokeTest] FAIL: spirit_draw_ritual failed to restore Energy or display '氣' halo\n";
            return 91;
        }

        // 4. Verify Simultaneous Multi-Cost Skill (MP + Energy + HP + Cast) atomic check & deduction
        {
            nlohmann::json mcSkill = {
                {"id", "smoke_multi_cost_skill"},
                {"name", "삼원합일검"},
                {"school", "martial"},
                {"kind", "active"},
                {"costs", nlohmann::json::array({
                    {{"type", "mp"}, {"amount", 20}},
                    {{"type", "energy"}, {"amount", 15}},
                    {{"type", "hp"}, {"amount", 10}},
                    {{"type", "cast"}, {"amount", 0.4}}
                })},
                {"cast_anim", "meditate"},
                {"cooldown", 2.0},
                {"effects", nlohmann::json::array({
                    {{"type", "shield"}, {"target", "self"}, {"flat_amount", 25}, {"duration", 3.0}}
                })}
            };
            std::string regId;
            if (!gm.Data().RegisterTransientSkillFromJson(mcSkill, &regId)) {
                std::cerr << "[SmokeTest] FAIL: RegisterTransientSkillFromJson failed for multi-cost skill\n";
                return 92;
            }
            const SkillSpec* mcSpec = gm.Data().GetSkillSpec(regId);
            if (!mcSpec || mcSpec->costs.size() != 4 || std::fabs(mcSpec->GetEffectiveCastTime() - 0.4f) > 0.01f) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost skill parsing mismatch\n";
                return 92;
            }
            std::string fmtCost = gm.Skills().FormatSkillCostText(*mcSpec);
            if (fmtCost.find(" + ") == std::string::npos) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost FormatSkillCostText did not join multiple costs\n";
                return 92;
            }

            // Insufficient Energy must fail atomically without deducting MP or HP
            pMut.hp = pMut.maxHp;
            pMut.mp = 50.0f;
            pMut.energy = 5.0f;
            pMut.status.stunTimer = 0.0f;
            int hpBeforeFail = pMut.hp;
            float mpBeforeFail = pMut.mp;
            if (gm.Skills().TryCastSkillById(regId, true) || gm.Skills().IsCasting() ||
                pMut.hp != hpBeforeFail || std::fabs(pMut.mp - mpBeforeFail) > 0.1f) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost atomic insufficient check leaked resource or started cast\n";
                return 92;
            }

            // Sufficient MP+Energy+HP enters 0.4s cast, then deducts all 3 resources simultaneously on completion
            pMut.hp = pMut.maxHp;
            pMut.mp = 60.0f;
            pMut.energy = 40.0f;
            int hpStart = pMut.hp;
            if (!gm.Skills().TryCastSkillById(regId, true) || !gm.Skills().IsCasting()) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost skill failed to start cast\n";
                return 92;
            }
            for (int st = 0; st < 5; ++st) {
                gm.Skills().Update(0.1f);
            }
            if (gm.Skills().IsCasting() ||
                pMut.hp != hpStart - 10 ||
                pMut.mp > 41.0f ||
                pMut.energy > 26.0f ||
                pMut.status.shieldHp < 25) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost skill did not deduct MP+Energy+HP simultaneously on cast completion\n";
                return 92;
            }
            std::cout << "[SmokeTest] Simultaneous Multi-Cost Skill (MP+Energy+HP+Cast atomic check & deduction) verified\n";
        }

        // Main Story 1 sequential chain & Chapter 3 Doryeok reward spec check
        const QuestSpec* ms1 = gm.Data().GetQuestSpec("ms1_01_return_unheung");
        const QuestSpec* ms3 = gm.Data().GetQuestSpec("ms1_03_doryeok_awakening");
        const QuestSpec* ms5 = gm.Data().GetQuestSpec("ms1_05_jangbaek_sanctum");
        auto itDor = ms3 ? ms3->rewardBonusStats.find("doryeok") : std::unordered_map<std::string, float>::const_iterator{};
        if (!ms1 || !ms3 || !ms5 ||
            ms3->prereqQuestId != "ms1_02_hyesan_traces" ||
            ms5->prereqQuestId != "ms1_04_bocheon_ridge" ||
            itDor == ms3->rewardBonusStats.end() || itDor->second < 5.0f) {
            std::cerr << "[SmokeTest] FAIL: Main Story 1 sequential quest chain or Ch3 Doryeok reward mismatch\n";
            return 92;
        }
        std::cout << "[SmokeTest] Special Stat Doryeok (non-levelable, +MaxEnergy/+DosulPower), low regen, recovery skills & Main Story 1 verified\n";
    }

    // Test Guard Vision/Alert Relay, Branching Stealth, Real Joseon Poem Puzzle, Hybrid Escort & RL-Ready Boss BT
    {
        // 1. Pre-Curfew Peaceful Guard Disposition -> Story Quest Chain -> "경계령" Aggro Trigger -> Branching Stealth in map_hanyang
        gm.StartNewGame("StealthTester");
        if (gm.Map().GetCurrentMapId() != "map_hanyang") {
            std::cerr << "[SmokeTest] FAIL: StartNewGame did not land on map_hanyang\n";
            return 93;
        }
        // Verify Quest Log hides all unaccepted / future-region quests on fresh start
        if (gm.UI().GetVisibleQuestLogCount(false) != 0 || gm.UI().GetVisibleQuestLogCount(true) != 0) {
            std::cerr << "[SmokeTest] FAIL: Quest Log exposed unaccepted quests on fresh start\n";
            return 112;
        }
        // Verify default_aggressive disposition on fresh start (no curfew alert yet!):
        // Hanyang guards must be Passive (!IsAggressive), while eoduksini must be Aggressive!
        int passiveGuards = 0, aggressiveEoduksini = 0;
        for (const auto& mon : gm.Entities().GetMonsters()) {
            const MonsterSpec* msp = gm.Data().GetMonsterSpec(mon.specId);
            if (!msp) continue;
            if (msp->aiRole == "guard" || msp->aiRole == "captain") {
                if (mon.IsAggressive() || msp->defaultAggressive) {
                    std::cerr << "[SmokeTest] FAIL: Hanyang guard '" << mon.specId << "' was wrongly aggressive before curfew alert\n";
                    return 114;
                }
                ++passiveGuards;
            } else if (mon.specId == "eoduksini") {
                if (!mon.IsAggressive() || !msp->defaultAggressive) {
                    std::cerr << "[SmokeTest] FAIL: Monster 'eoduksini' should be default_aggressive=true\n";
                    return 115;
                }
                ++aggressiveEoduksini;
            }
        }
        if (passiveGuards < 6 || aggressiveEoduksini < 1 || gm.Quests().HasWorldFlag("hanyang_curfew_alert")) {
            std::cerr << "[SmokeTest] FAIL: Initial Hanyang peaceful guard count or curfew flag mismatch\n";
            return 116;
        }
        // Verify peacetime guard does NOT spot or alert even when player stands right in front of them
        {
            const auto& g0 = gm.Entities().GetMonsters()[0];
            gm.Entities().GetPlayerMutable().pos = Vector2{g0.pos.x - 16.0f, g0.pos.y};
            for (int step = 0; step < 10; ++step) gm.UpdateFrame(1.0f / 60.0f);
            if (gm.Entities().GetAlertedGuardCount() != 0 || gm.Entities().WasCaptainAlerted()) {
                std::cerr << "[SmokeTest] FAIL: Passive peacetime guard wrongly triggered alert before curfew\n";
                return 117;
            }
            // Return player to safe Jongno start tile
            const auto& pSpecH = gm.Data().GetPlayerSpec();
            gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(pSpecH.startTileX, pSpecH.startTileY);
        }
        // Verify Hanyang intro progression: only ms1_ch0a_hanyang_farewell is offered first (stealth locked behind curfew!)
        if (!gm.Quests().NpcHasAvailableOffer("npc_hanyang_official") ||
            gm.Quests().NpcHasAvailableOffer("npc_hanyang_scholar")) {
            std::cerr << "[SmokeTest] FAIL: Initial Hanyang NPC quest gating mismatch\n";
            return 118;
        }
        // Step 1-①: Complete farewell quest -> curfew still OFF, guards stay Passive
        if (!gm.Quests().AcceptQuest("ms1_ch0a_hanyang_farewell")) return 119;
        gm.Quests().NotifyNpcTalked("npc_hanyang_innkeeper");
        gm.Quests().NotifyNpcTalked("npc_hanyang_scholar");
        if (!gm.Quests().CompleteQuest("ms1_ch0a_hanyang_farewell") ||
            gm.Quests().HasWorldFlag("hanyang_curfew_alert")) {
            std::cerr << "[SmokeTest] FAIL: Farewell quest completion failed or prematurely triggered curfew\n";
            return 119;
        }
        // Step 1-②: Complete red-ink letter quest -> MUST trigger "hanyang_curfew_alert" & shift all live guards to Aggressive!
        if (!gm.Quests().AcceptQuest("ms1_ch0b_hanyang_curfew")) return 120;
        gm.Entities().InteractMapObjectById("hanyang_letter_clue");
        gm.Quests().NotifyNpcTalked("npc_hanyang_official");
        if (!gm.Quests().CompleteQuest("ms1_ch0b_hanyang_curfew") ||
            !gm.Quests().HasWorldFlag("hanyang_curfew_alert")) {
            std::cerr << "[SmokeTest] FAIL: Completing ms1_ch0b_hanyang_curfew did not activate hanyang_curfew_alert\n";
            return 120;
        }
        for (const auto& mon : gm.Entities().GetMonsters()) {
            const MonsterSpec* msp = gm.Data().GetMonsterSpec(mon.specId);
            if (msp && (msp->aiRole == "guard" || msp->aiRole == "captain") && !mon.IsAggressive()) {
                std::cerr << "[SmokeTest] FAIL: Live Hanyang guard did not shift to Aggressive after curfew alert\n";
                return 121;
            }
        }
        // Verify Save/Load persistence of world_flags ("hanyang_curfew_alert")
        {
            constexpr int kCurfewSlot = 95;
            gm.Save().DeleteSave(kCurfewSlot);
            if (!gm.Save().SaveGame(kCurfewSlot, true)) return 122;
            gm.StartNewGame("CurfewResetTester");
            if (gm.Quests().HasWorldFlag("hanyang_curfew_alert")) {
                gm.Save().DeleteSave(kCurfewSlot);
                return 122;
            }
            if (!gm.ContinueSavedGame(kCurfewSlot, true) || !gm.Quests().HasWorldFlag("hanyang_curfew_alert") ||
                !gm.Entities().GetMonsters()[0].IsAggressive()) {
                gm.Save().DeleteSave(kCurfewSlot);
                std::cerr << "[SmokeTest] FAIL: SaveManager failed to persist world_flags / aggressive guard state\n";
                return 122;
            }
            gm.Save().DeleteSave(kCurfewSlot);
        }
        // Step 1-③: Accept ms1_ch1_hanyang_stealth & test Branch A (Undetected clear -> auto_complete + Pocheon Ch2 unlocked!)
        if (!gm.Quests().AcceptQuest("ms1_ch1_hanyang_stealth")) {
            std::cerr << "[SmokeTest] FAIL: Could not accept ms1_ch1_hanyang_stealth\n";
            return 93;
        }
        if (gm.UI().GetVisibleQuestLogCount(false) != 1 || gm.UI().GetVisibleQuestLogCount(true) != 2) {
            std::cerr << "[SmokeTest] FAIL: Quest Log active/completed count mismatch (expected 1 active, 2 completed)\n";
            return 113;
        }
        // Verify turnin_npc_id routing independently (giver=npc_hanyang_scholar, turnin=npc_pocheon_monk)
        {
            const QuestSpec* qStealth = gm.Data().GetQuestSpec("ms1_ch1_hanyang_stealth");
            if (!qStealth || !qStealth->autoComplete || qStealth->GetTurnInNpcId() != "npc_pocheon_monk") {
                std::cerr << "[SmokeTest] FAIL: ms1_ch1_hanyang_stealth auto_complete/turnin_npc_id metadata mismatch\n";
                return 155;
            }
            nlohmann::json savedQ = gm.Quests().Serialize();
            nlohmann::json testReady = savedQ;
            testReady["ms1_ch1_hanyang_stealth"]["status"] = "ready";
            testReady["ms1_ch1_hanyang_stealth"]["counts"] = nlohmann::json::array({1});
            gm.Quests().Deserialize(testReady);
            if (gm.Quests().NpcHasReadyTurnIn("npc_hanyang_scholar") ||
                !gm.Quests().NpcHasReadyTurnIn("npc_pocheon_monk") ||
                gm.Quests().FindRelevantQuestForNpc("npc_pocheon_monk") != "ms1_ch1_hanyang_stealth") {
                std::cerr << "[SmokeTest] FAIL: Separate turnin_npc_id routing failed\n";
                return 156;
            }
            gm.Quests().Deserialize(savedQ);
        }
        int goldBeforeEscape = gm.Economy().GetGold();
        gm.Entities().InteractMapObjectById("hanyang_east_gate");
        if (gm.Quests().GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Completed ||
            gm.Economy().GetGold() <= goldBeforeEscape ||
            !gm.Quests().NpcHasAvailableOffer("npc_pocheon_monk")) {
            std::cerr << "[SmokeTest] FAIL: Undetected stealth branch did not auto-complete & unlock Pocheon Ch2\n";
            return 94;
        }
        // Branch B: Spotted guard relays alert across chain -> Captain alerted -> must defeat Captain -> auto_complete!
        gm.StartNewGame("StealthAlertTester");
        gm.Quests().AcceptQuest("ms1_ch1_hanyang_stealth");
        gm.Entities().PropagateGuardAlert(0);
        if (!gm.Entities().WasCaptainAlerted() ||
            gm.Entities().GetAlertedGuardCount() < 3 ||
            !gm.Quests().IsStealthAlertTriggered("hanyang_podu_spotted")) {
            std::cerr << "[SmokeTest] FAIL: Guard alert propagation to Podu Captain failed\n";
            return 95;
        }
        // Gate AND East Portal ([77, 25] -> map_pocheon) must BOTH be blocked once captain alerted!
        gm.Entities().InteractMapObjectById("hanyang_east_gate");
        if (gm.Quests().GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Active) {
            std::cerr << "[SmokeTest] FAIL: Compromised stealth gate wrongly cleared without defeating Captain\n";
            return 96;
        }
        const WarpSpec* hanyangEastWarp = gm.Map().FindWarpAtWorldPos(gm.Map().TileToWorldCenter(77, 25));
        if (!hanyangEastWarp || !gm.Map().IsWarpBlocked(*hanyangEastWarp)) {
            std::cerr << "[SmokeTest] FAIL: East portal was not sealed when Podu Captain was alerted\n";
            return 157;
        }
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(77, 25);
        gm.Entities().GetPlayerMutable().warpCooldownTimer = 0.0f;
        gm.SnapCameraToPlayer();
        gm.UpdateFrame(1.0f / 60.0f);
        gm.RenderFrame();
        if (gm.Map().GetCurrentMapId() != "map_hanyang") {
            std::cerr << "[SmokeTest] FAIL: Player slipped through sealed east portal before defeating Podu Captain\n";
            return 158;
        }
        // Defeating Podu Captain auto-completes stealth quest AND lifts the east portal seal!
        gm.Quests().NotifyTargetKilled("hanyang_podu_captain");
        if (gm.Quests().GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Completed) {
            std::cerr << "[SmokeTest] FAIL: Defeating alerted Podu Captain did not auto-complete stealth branch\n";
            return 97;
        }
        if (gm.Map().IsWarpBlocked(*hanyangEastWarp)) {
            std::cerr << "[SmokeTest] FAIL: East portal remained sealed after defeating Podu Captain\n";
            return 159;
        }
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(77, 25);
        gm.Entities().GetPlayerMutable().warpCooldownTimer = 0.0f;
        gm.UpdateFrame(1.0f / 60.0f);
        if (gm.Map().GetCurrentMapId() != "map_pocheon") {
            std::cerr << "[SmokeTest] FAIL: Unsealed east portal failed to warp to map_pocheon after defeating Captain\n";
            return 160;
        }

        // 2. Real Joseon Sijo (이항복 〈철령 높은 봉에〉) 4-lantern deduction puzzle in map_cheollyeong
        gm.ChangeMap("map_cheollyeong", 33, 18, false);
        gm.Quests().AcceptQuest("ms1_ch4_cheollyeong_doryeok");
        gm.Entities().InteractMapObjectById("cheollyeong_lantern_2"); // wrong first -> resets
        gm.Entities().InteractMapObjectById("cheollyeong_lantern_1");
        gm.Entities().InteractMapObjectById("cheollyeong_lantern_2");
        gm.Entities().InteractMapObjectById("cheollyeong_lantern_3");
        gm.Entities().InteractMapObjectById("cheollyeong_lantern_4");
        const auto* ch4Prog = gm.Quests().GetQuestProgress("ms1_ch4_cheollyeong_doryeok");
        if (!ch4Prog || ch4Prog->counts.empty() || ch4Prog->counts[0] < 1) {
            std::cerr << "[SmokeTest] FAIL: Cheollyeong real-poem 4-lantern puzzle failed\n";
            return 98;
        }

        // 3. Hybrid Follow + Fixed-Point Defend Escort in map_cheorwon (64x40)
        gm.ChangeMap("map_cheorwon", 14, 20, false);
        gm.Quests().AcceptQuest("ms1_ch3_cheorwon_escort");
        gm.Entities().InteractMapObjectById("cheorwon_escort_start");
        if (!gm.Entities().GetEscortState().active || gm.Entities().GetEscortState().defendingPoint) {
            std::cerr << "[SmokeTest] FAIL: Hybrid escort did not enter Phase 1 (follow)\n";
            return 99;
        }
        // Guide player step-by-step along Hantangang north highway (y=20) so ally follows smoothly into Phase 2 (defend point)
        const int escortWaypoints[][2] = {{19, 20}, {25, 20}, {32, 20}, {39, 20}, {45, 20}, {51, 20}};
        for (const auto& wp : escortWaypoints) {
            gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(wp[0], wp[1]);
            for (int step = 0; step < 80 && !gm.Entities().GetEscortState().defendingPoint; ++step) {
                gm.Entities().Update(0.05f);
            }
        }
        for (int step = 0; step < 120 && !gm.Entities().GetEscortState().defendingPoint; ++step) {
            gm.Entities().Update(0.05f);
        }
        if (!gm.Entities().GetEscortState().defendingPoint) {
            std::cerr << "[SmokeTest] FAIL: Hybrid escort did not transition to Phase 2 (defend point)\n";
            return 100;
        }
        for (int step = 0; step < 200 && gm.Entities().GetEscortState().active; ++step) {
            gm.Entities().Update(0.05f);
        }
        const auto* ch3Prog = gm.Quests().GetQuestProgress("ms1_ch3_cheorwon_escort");
        if (!ch3Prog || ch3Prog->counts.size() < 2 || ch3Prog->counts[1] < 1) {
            std::cerr << "[SmokeTest] FAIL: Hybrid escort Phase 2 completion failed\n";
            return 101;
        }

        // 4. Atomic-Action Boss Behavior Tree & RL MDP Policy Hook in boss_room
        gm.ChangeMap("boss_room", 12, 13, false);
        const BossSpec* alSpec = gm.Data().GetBossSpec("dokkaebi_king");
        if (!alSpec || !alSpec->hasBehaviorTree) {
            std::cerr << "[SmokeTest] FAIL: dokkaebi_king missing data-driven behavior_tree\n";
            return 102;
        }
        BossObservation obs = gm.Entities().ComputeBossObservation();
        if (obs.features[0] <= 0.0f || obs.features[0] > 1.0f) {
            std::cerr << "[SmokeTest] FAIL: Boss RL MDP observation vector out of range\n";
            return 103;
        }
        // Drop HP below 50% -> BT must select EnrageRoar!
        gm.Entities().GetBoss().hp = gm.Entities().GetBoss().maxHp / 3;
        const BossBTNode* btNode = nullptr;
        BossActionId btAct = gm.Entities().StepBossPolicyDecision(*alSpec, btNode);
        if (btAct != BossActionId::EnrageRoar) {
            std::cerr << "[SmokeTest] FAIL: Boss BT did not pick EnrageRoar at low HP\n";
            return 104;
        }
        // Plug external RL Policy callback (Action Space = FireballRing)
        gm.Entities().SetBossRLPolicy([](const BossObservation&) { return BossActionId::FireballRing; });
        BossActionId rlAct = gm.Entities().StepBossPolicyDecision(*alSpec, btNode);
        bool execOk = gm.Entities().ExecuteBossAtomicAction(rlAct, *alSpec, nullptr, 1.0f / 60.0f);
        gm.Entities().ClearBossRLPolicy();
        if (rlAct != BossActionId::FireballRing || !execOk) {
            std::cerr << "[SmokeTest] FAIL: External RL Boss Policy callback or atomic action execution failed\n";
            return 105;
        }
        gm.RenderFrame();
        std::cout << "[SmokeTest] Guard Vision/Alert Relay, Branching Stealth, Poem Puzzle, Hybrid Escort & RL-Ready Boss BT verified\n";
    }

    // Smoke Test: Korean Peninsula World Map Overlay (all field maps on peninsula + full-field zoom)
    {
        if (gm.Input().GetPrimaryKey(InputAction::WorldMap) != KEY_M) {
            std::cerr << "[SmokeTest] FAIL: InputAction::WorldMap not bound to KEY_M\n";
            return 106;
        }
        int visibleWorldMaps = 0;
        for (const auto& mid : gm.Data().GetMapOrder()) {
            const MapSpec* ms = gm.Data().GetMapSpec(mid);
            if (ms && ms->worldMap.show) ++visibleWorldMaps;
        }
        if (visibleWorldMaps < 11) {
            std::cerr << "[SmokeTest] FAIL: Expected >= 11 overworld maps on Korean Peninsula, got " << visibleWorldMaps << "\n";
            return 107;
        }
        gm.ChangeMap("town", 15, 10, false);
        gm.UI().OpenWorldMap(false);
        gm.RenderFrame(); // Peninsula overview with all field maps overlaid
        size_t bakedThumbs = gm.UI().GetCachedWorldMapThumbCount();
        gm.UI().OpenWorldMap(true);
        gm.RenderFrame(); // Full-field terrain zoom mode
        gm.UI().CloseWorldMap();
        if (bakedThumbs < 11) {
            std::cerr << "[SmokeTest] FAIL: World Map baked terrain thumbnail count too low: " << bakedThumbs << "\n";
            return 108;
        }
        std::cout << "[SmokeTest] Korean Peninsula World Map Overlay verified (" << visibleWorldMaps
                  << " overworld pins, " << bakedThumbs << " baked field terrain previews)\n";
    }

    // Smoke Test: Unified Map Object / Prop system (non-square sprite, base collision, Y-sorting, kind=="prop")
    {
        gm.ChangeMap("map_pocheon", 24, 15, false);
        const MapSpec* pSpec = gm.Data().GetMapSpec("map_pocheon");
        const MapInteractableSpec* cairnObj = nullptr;
        const MapInteractableSpec* propObj = nullptr;
        if (pSpec) {
            for (const auto& obj : pSpec->interactables) {
                if (obj.id == "pocheon_cairn_1") cairnObj = &obj;
                if (obj.id == "pocheon_prop_cairn_gate_n") propObj = &obj;
            }
        }
        if (!cairnObj || cairnObj->artId != 703 || cairnObj->litArtId != 704 || cairnObj->collisionRadius <= 0.0f || !cairnObj->ySort ||
            !propObj || propObj->kind != "prop" || propObj->artId != 703 || propObj->collisionRadius <= 0.0f) {
            std::cerr << "[SmokeTest] FAIL: Map object / prop specs missing expected sprite or collision fields\n";
            return 109;
        }
        // Base collision check: standing directly on prop base must be blocked, while behind/above top is clear
        Vector2 propBase = gm.Map().TileToWorldCenter(propObj->tileX, propObj->tileY);
        Vector2 behindTop{propBase.x, propBase.y - (propObj->collisionRadius + gm.Entities().GetPlayer().radius + 6.0f)};
        if (!gm.Entities().IsBlockedByMapProps(propBase, gm.Entities().GetPlayer().radius) ||
            gm.Entities().IsBlockedByMapProps(behindTop, gm.Entities().GetPlayer().radius)) {
            std::cerr << "[SmokeTest] FAIL: Map prop base collision check failed\n";
            return 110;
        }
        // Pure decorative prop must not trigger interaction, while puzzle cairn must render & interact cleanly
        if (gm.Entities().InteractMapObjectById("pocheon_prop_cairn_gate_n")) {
            std::cerr << "[SmokeTest] FAIL: Pure decorative prop wrongly allowed interaction\n";
            return 111;
        }
        gm.RenderFrame();
        std::cout << "[SmokeTest] Unified Map Object / Prop system (non-square sprite, base collision, Y-sort) verified\n";
    }

    // Smoke Test: Skill Mastery Tiers (1성~12성 대성/극성), Base Passive Growth, System Breakthrough Quest,
    // Mindscape RL-Ready Mirror-Self Gauntlet, Martial Geukseong Dosul-Ban, Dosul Geukseong Karma Gate & Save/Load
    {
        constexpr int kMasterySlot = 94;
        gm.Save().DeleteSave(kMasterySlot);
        gm.StartNewGame("MasteryTester");

        // 0. Generic quest completion string must NOT hardcode 운흥촌
        if (gm.Data().GetText("hud.quest_turnin_hint").find("운흥촌") != std::string::npos) {
            std::cerr << "[SmokeTest] FAIL: hud.quest_turnin_hint still mentions region name\n";
            return 123;
        }

        // 1. Active cast raises own mastery faster than linked base passive (whirlwind_slash -> iron_sword_mind)
        if (!gm.Skills().TryCastSkillById("whirlwind_slash", true)) {
            std::cerr << "[SmokeTest] FAIL: Failed to cast whirlwind_slash for mastery test\n";
            return 124;
        }
        auto mAct = gm.Skills().GetSkillMastery("whirlwind_slash");
        auto mPas = gm.Skills().GetSkillMastery("iron_sword_mind");
        if (mAct.tier != 1 || mAct.masteryPct < 9.5f || mPas.masteryPct < 2.0f || mPas.masteryPct >= mAct.masteryPct) {
            std::cerr << "[SmokeTest] FAIL: Active/Base-Passive mastery growth rates mismatch\n";
            return 125;
        }

        // 2. Reaching 100% mastery must NOT auto-advance tier; must issue NPC-less system breakthrough quest
        gm.Skills().SetSkillMastery("whirlwind_slash", 1, 100.0f, 0);
        auto sysQs = gm.Skills().GetAvailableBreakthroughQuests();
        bool hasWhirlwindBt = false;
        for (const auto& sq : sysQs) {
            if (sq.skillId == "whirlwind_slash" && sq.fromTier == 1 && sq.toTier == 2) hasWhirlwindBt = true;
        }
        if (!hasWhirlwindBt || gm.Skills().GetSkillMastery("whirlwind_slash").tier != 1) {
            std::cerr << "[SmokeTest] FAIL: System breakthrough quest missing or auto-leveled without trial\n";
            return 126;
        }

        // 3. Enter Mindscape Trial -> Mirror-Self exact stat & skill mirroring + RL Policy Hook + Stage 1->2 Gauntlet
        int expectedHp = gm.Entities().GetPlayer().maxHp;
        int expectedAtk = gm.Entities().GetEffectivePlayerAtk();
        if (!gm.Entities().StartMindscapeTrial("whirlwind_slash") ||
            gm.Map().GetCurrentMapId() != "map_mindscape") {
            std::cerr << "[SmokeTest] FAIL: Failed to enter map_mindscape breakthrough trial\n";
            return 127;
        }
        const auto& mir1 = gm.Entities().GetMirrorSelf();
        if (!mir1.active || !mir1.alive || mir1.maxHp != expectedHp || mir1.atk != expectedAtk ||
            mir1.equippedSkillIds.empty() || mir1.modelProfile.stage != 1) {
            std::cerr << "[SmokeTest] FAIL: Mirror-Self stat/skill mirroring mismatch\n";
            return 128;
        }
        // Plug external RL Policy callback on Mirror-Self and verify observation/execution
        gm.Entities().SetMirrorRLPolicy([](const MirrorSelfObservation&) { return MirrorSelfActionId::ChaseMelee; });
        MirrorSelfObservation mObs = gm.Entities().ComputeMirrorObservation();
        MirrorSelfActionId mActId = gm.Entities().StepMirrorPolicyDecision();
        bool mExecOk = gm.Entities().ExecuteMirrorAtomicAction(mActId, 1.0f / 60.0f);
        gm.Entities().ClearMirrorRLPolicy();
        if (mObs.features[0] <= 0.0f || mActId != MirrorSelfActionId::ChaseMelee || !mExecOk) {
            std::cerr << "[SmokeTest] FAIL: Mirror-Self RL observation/policy/action execution failed\n";
            return 129;
        }
        gm.RenderFrame();

        // Defeat Stage 1 -> advance to Stage 2 (smarter RL profile) -> defeat Stage 2 -> finish breakthrough
        int ep1 = mir1.modelProfile.trainingEpisodes;
        int elo1 = mir1.modelProfile.eloRating;
        gm.Combat().ApplyDamageToMirrorSelf(gm.Entities().GetMirrorSelfMutable(), expectedHp * 5, gm.Entities().GetPlayer().pos, 0.0f);
        if (!gm.Entities().GetMindscapeTrial().awaitingNextDecision ||
            gm.Entities().GetMindscapeTrial().highestStageCleared != 1) {
            std::cerr << "[SmokeTest] FAIL: Stage 1 mirror defeat did not open next-stage decision\n";
            return 130;
        }
        gm.RenderFrame();
        if (!gm.Entities().AdvanceMindscapeNextStage() ||
            gm.Entities().GetMirrorSelf().modelProfile.stage != 2 ||
            gm.Entities().GetMirrorSelf().modelProfile.trainingEpisodes <= ep1 ||
            gm.Entities().GetMirrorSelf().modelProfile.eloRating <= elo1) {
            std::cerr << "[SmokeTest] FAIL: Stage 2 RL profile escalation failed\n";
            return 131;
        }
        gm.Combat().ApplyDamageToMirrorSelf(gm.Entities().GetMirrorSelfMutable(), expectedHp * 5, gm.Entities().GetPlayer().pos, 0.0f);
        gm.Entities().FinishMindscapeTrial(true);
        auto mAfter = gm.Skills().GetSkillMastery("whirlwind_slash");
        if (mAfter.tier != 2 || mAfter.peakTrialStage != 2 || mAfter.masteryPct != 0.0f ||
            gm.Skills().GetSkillPerformanceMultiplier("whirlwind_slash") <= 1.13f ||
            gm.Map().GetCurrentMapId() != "map_hanyang") {
            std::cerr << "[SmokeTest] FAIL: Breakthrough completion, peak stage bonus, or map return failed\n";
            return 132;
        }

        // 4. Martial Geukseong (12성 대성 -> 극성): Player Dosul BANNED, Mirror-Self CAN use Dosul!
        gm.Skills().SetSkillMastery("whirlwind_slash", 12, 100.0f, 2);
        if (!gm.Entities().StartMindscapeTrial("whirlwind_slash") ||
            !gm.Entities().IsPlayerDosulBanned() ||
            !gm.Entities().GetMirrorSelf().canUseDosul) {
            std::cerr << "[SmokeTest] FAIL: Martial Geukseong trial did not enforce Dosul ban on player / allow on mirror\n";
            return 133;
        }
        if (gm.Skills().TryCastSkillById("ember_bolt", true)) {
            std::cerr << "[SmokeTest] FAIL: Player wrongly cast Dosul skill during Martial Geukseong trial\n";
            return 134;
        }
        gm.Combat().ApplyDamageToMirrorSelf(gm.Entities().GetMirrorSelfMutable(), expectedHp * 5, gm.Entities().GetPlayer().pos, 0.0f);
        gm.Entities().FinishMindscapeTrial(true);
        if (gm.Skills().GetSkillMastery("whirlwind_slash").tier != 13) {
            std::cerr << "[SmokeTest] FAIL: Martial Geukseong tier 13 not reached\n";
            return 135;
        }

        // 5. Dosul Geukseong (12성 대성 -> 극성): Gated by goodKarma + evilKarma >= 100 via Moral Choice Sub-Quests
        gm.Skills().SetSkillMastery("ember_bolt", 12, 100.0f, 0);
        if (gm.Entities().StartMindscapeTrial("ember_bolt")) {
            std::cerr << "[SmokeTest] FAIL: Dosul Geukseong trial wrongly allowed with 0 Karma\n";
            return 136;
        }
        // Complete 3 Karma choice sub-quests: Choice 0 (+35 good), Choice 1 (+35 evil), Choice 0 (+35 good) => total 105 >= 100!
        gm.Quests().AcceptQuest("sq_karma_hanyang_grain");
        gm.Quests().NotifyNpcTalked("npc_hanyang_official");
        gm.Quests().CompleteQuest("sq_karma_hanyang_grain", 0);
        gm.Quests().AcceptQuest("sq_karma_pocheon_spirit");
        gm.Quests().NotifyTargetKilled("geuseundae");
        gm.Quests().CompleteQuest("sq_karma_pocheon_spirit", 1);
        gm.Quests().AcceptQuest("sq_karma_cheorwon_cargo");
        gm.Quests().NotifyTargetKilled("susalgwi");
        gm.Quests().CompleteQuest("sq_karma_cheorwon_cargo", 0);
        if (gm.Entities().GetPlayer().goodKarma != 70 || gm.Entities().GetPlayer().evilKarma != 35) {
            std::cerr << "[SmokeTest] FAIL: Moral choice Karma accumulation mismatch\n";
            return 137;
        }
        if (!gm.Entities().StartMindscapeTrial("ember_bolt")) {
            std::cerr << "[SmokeTest] FAIL: Dosul Geukseong trial rejected despite sufficient Karma (105 >= 100)\n";
            return 138;
        }
        gm.Combat().ApplyDamageToMirrorSelf(gm.Entities().GetMirrorSelfMutable(), expectedHp * 5, gm.Entities().GetPlayer().pos, 0.0f);
        gm.Entities().FinishMindscapeTrial(true);
        if (gm.Skills().GetSkillMastery("ember_bolt").tier != 13) {
            std::cerr << "[SmokeTest] FAIL: Dosul Geukseong tier 13 not reached\n";
            return 139;
        }

        // 6. Save/Load round-trip for Karma & Skill Mastery Tiers
        if (!gm.Save().SaveGame(kMasterySlot, true)) return 140;
        gm.StartNewGame("FreshMasteryReset");
        if (!gm.ContinueSavedGame(kMasterySlot, true) ||
            gm.Entities().GetPlayer().goodKarma != 70 ||
            gm.Entities().GetPlayer().evilKarma != 35 ||
            gm.Skills().GetSkillMastery("whirlwind_slash").tier != 13 ||
            gm.Skills().GetSkillMastery("ember_bolt").tier != 13) {
            gm.Save().DeleteSave(kMasterySlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore Karma or Skill Mastery tiers\n";
            return 140;
        }
        gm.Save().DeleteSave(kMasterySlot);
        std::cout << "[SmokeTest] Skill Mastery (1성~12성 대성/극성), Base Passive Linkage, Mindscape RL Mirror-Self Gauntlet & Karma System verified\n";
    }

    // Test Multi-Turn Dialogue Sequencer, Innkeeper Service+Dialogue Integration, Talk Gifts (rice_cake & talisman_disguise),
    // and Disguise (둔갑술) Object-Transform & Speed Inheritance
    {
        gm.StartNewGame("DisguiseDialogueTester");
        const QuestSpec* qFarewell = gm.Data().GetQuestSpec("ms1_ch0a_hanyang_farewell");
        const NpcSpec* npcYoon = gm.Data().GetNpcSpec("npc_hanyang_official");
        const NpcSpec* npcInn = gm.Data().GetNpcSpec("npc_hanyang_innkeeper");
        const NpcSpec* npcSch = gm.Data().GetNpcSpec("npc_hanyang_scholar");
        if (!qFarewell || !npcYoon || !npcInn || !npcSch ||
            qFarewell->dialogueOfferTurns.size() < 3 ||
            qFarewell->objectives.size() < 2 ||
            qFarewell->objectives[0].talkTurns.size() < 3 ||
            qFarewell->objectives[1].talkTurns.size() < 3) {
            std::cerr << "[SmokeTest] FAIL: Multi-turn dialogue specs missing on ms1_ch0a_hanyang_farewell\n";
            return 141;
        }

        // 1. Yoon Seo-jin multi-turn offer dialogue: portrait switches 410 -> 101 and accepts quest on last turn
        gm.UI().InteractWithNpc(*npcYoon);
        if (!gm.UI().IsDialogueOpen() || gm.UI().GetDialogueTurnCount() != qFarewell->dialogueOfferTurns.size() ||
            gm.UI().GetCurrentDialoguePortraitArtId() != 410) {
            std::cerr << "[SmokeTest] FAIL: Yoon Seo-jin multi-turn offer dialogue failed to open\n";
            return 142;
        }
        gm.RenderFrame();
        gm.UI().AdvanceDialogueTurn();
        if (gm.UI().GetDialogueTurnIndex() != 1 || gm.UI().GetCurrentDialoguePortraitArtId() != 101) {
            std::cerr << "[SmokeTest] FAIL: Multi-turn dialogue did not advance turn or switch to player portrait\n";
            return 143;
        }
        while (gm.UI().IsDialogueOpen()) {
            gm.UI().AdvanceDialogueTurn();
        }
        if (gm.Quests().GetQuestStatus("ms1_ch0a_hanyang_farewell") != QuestStatus::Active) {
            std::cerr << "[SmokeTest] FAIL: Completing multi-turn offer did not accept ms1_ch0a_hanyang_farewell\n";
            return 144;
        }

        // 2. Innkeeper opens Service UI first (allowing BOTH food service & quest dialogue!) without prematurely completing talk objective
        int riceBefore = gm.Economy().GetItemCount("rice_cake");
        gm.UI().InteractWithNpc(*npcInn);
        if (!gm.UI().IsServicePanelOpen() || gm.UI().IsDialogueOpen()) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper should open Service UI with dialogue button\n";
            return 145;
        }
        gm.RenderFrame();
        std::string talkQid;
        size_t talkObjIdx = 99;
        if (!gm.Quests().FindActiveTalkObjective(npcInn->id, talkQid, talkObjIdx) ||
            talkQid != "ms1_ch0a_hanyang_farewell" || talkObjIdx != 0) {
            std::cerr << "[SmokeTest] FAIL: Active talk objective for innkeeper missing or prematurely completed\n";
            return 146;
        }
        gm.UI().OpenTalkObjectiveDialogue(*npcInn, talkQid, talkObjIdx, true);
        if (!gm.UI().IsDialogueOpen() || gm.UI().GetCurrentDialoguePortraitArtId() != 408) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper talk objective dialogue failed to open\n";
            return 147;
        }
        gm.RenderFrame();
        while (gm.UI().IsDialogueOpen()) {
            gm.UI().AdvanceDialogueTurn();
        }
        if (gm.Economy().GetItemCount("rice_cake") != riceBefore + 1 || !gm.UI().IsServicePanelOpen()) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper talk dialogue did not grant rice_cake or return to Service UI\n";
            return 148;
        }

        // 3. Old Bookstore Scholar multi-turn farewell dialogue grants consumable talisman_disguise
        int talismanBefore = gm.Economy().GetItemCount("talisman_disguise");
        gm.UI().InteractWithNpc(*npcSch);
        if (!gm.UI().IsDialogueOpen() || gm.UI().GetCurrentDialoguePortraitArtId() != 409) {
            std::cerr << "[SmokeTest] FAIL: Scholar talk objective dialogue failed to open\n";
            return 149;
        }
        while (gm.UI().IsDialogueOpen()) {
            gm.UI().AdvanceDialogueTurn();
        }
        if (gm.Economy().GetItemCount("talisman_disguise") != talismanBefore + 1 ||
            gm.Quests().GetQuestStatus("ms1_ch0a_hanyang_farewell") != QuestStatus::ReadyToTurnIn) {
            std::cerr << "[SmokeTest] FAIL: Scholar talk dialogue did not grant talisman_disguise or mark quest ReadyToTurnIn\n";
            return 150;
        }

        // 4. Consumable talisman_disguise casts locked Dosul skill dosul_disguise (stationary target -> fallback slow speed 62)
        if (gm.Skills().IsSkillUnlocked("dosul_disguise")) {
            std::cerr << "[SmokeTest] FAIL: dosul_disguise should remain locked at level 1 until future learn content\n";
            return 151;
        }
        // Position player right next to stationary prop/NPC (scholar at tile 10,18)
        gm.Entities().GetPlayerMutable().pos = gm.Map().TileToWorldCenter(10, 18);
        if (!gm.Economy().UseOrEquipItem("talisman_disguise") ||
            gm.Economy().GetItemCount("talisman_disguise") != talismanBefore ||
            !gm.Entities().IsPlayerDisguised() ||
            std::fabs(gm.Entities().GetPlayer().disguise.moveSpeed - 62.0f) > 0.5f) {
            std::cerr << "[SmokeTest] FAIL: Consumable talisman_disguise failed to trigger stationary disguise (speed 62)\n";
            return 152;
        }
        gm.RenderFrame();

        // 5. Disguising near a moving monster (hanyang_guard, moveSpeed=68) inherits the monster's exact moveSpeed!
        const auto& monsters = gm.Entities().GetMonsters();
        bool foundGuard = false;
        for (const auto& mon : monsters) {
            if (mon.alive && mon.specId == "hanyang_guard") {
                gm.Entities().GetPlayerMutable().pos = Vector2{mon.pos.x + 8.0f, mon.pos.y};
                foundGuard = true;
                break;
            }
        }
        const MonsterSpec* gSpec = gm.Data().GetMonsterSpec("hanyang_guard");
        if (!foundGuard || !gSpec || !gm.Entities().ActivatePlayerDisguise(18.0f, 240.0f, 62.0f) ||
            gm.Entities().GetPlayer().disguise.sourceKind != "monster" ||
            std::fabs(gm.Entities().GetPlayer().disguise.moveSpeed - gSpec->moveSpeed) > 0.5f) {
            std::cerr << "[SmokeTest] FAIL: Monster disguise did not inherit target monster moveSpeed\n";
            return 153;
        }
        gm.RenderFrame();
        gm.Entities().CancelPlayerDisguise(false);
        if (gm.Entities().IsPlayerDisguised()) {
            std::cerr << "[SmokeTest] FAIL: CancelPlayerDisguise did not clear active disguise\n";
            return 154;
        }
        std::cout << "[SmokeTest] Multi-turn dialogue sequencer, Innkeeper Service+Dialogue UI, Talk gifts (rice_cake & talisman_disguise), and Disguise speed inheritance verified\n";
    }

    // Test Interactive NPC Dialogue Response Choices & Topic Hub (Innkeeper Sub-Quest sq_karma_hanyang_grain -> Yoon Seo-jin)
    {
        gm.StartNewGame("DialogueChoiceTester");
        const NpcSpec* npcYoon = gm.Data().GetNpcSpec("npc_hanyang_official");
        const QuestSpec* qGrain = gm.Data().GetQuestSpec("sq_karma_hanyang_grain");
        if (!npcYoon || !qGrain || qGrain->objectives.empty() ||
            qGrain->objectives[0].talkPrompt.empty() ||
            qGrain->objectives[0].talkTurns.size() < 2 ||
            qGrain->objectives[0].talkTurns[1].choices.size() < 3) {
            std::cerr << "[SmokeTest] FAIL: sq_karma_hanyang_grain talk_prompt or reply choices missing\n";
            return 161;
        }
        if (!gm.Quests().AcceptQuest("sq_karma_hanyang_grain")) {
            std::cerr << "[SmokeTest] FAIL: Could not accept sq_karma_hanyang_grain\n";
            return 162;
        }
        // Talking to Yoon Seo-jin opens Topic Choice Hub with grain inquiry + Yoon's own quest + farewell
        gm.UI().InteractWithNpc(*npcYoon);
        if (!gm.UI().IsDialogueOpen() || !gm.UI().IsDialogueWaitingForChoice() ||
            gm.UI().GetDialogueChoiceCount() < 3) {
            std::cerr << "[SmokeTest] FAIL: Yoon Seo-jin did not open NPC topic choice hub for sq_karma_hanyang_grain\n";
            return 163;
        }
        gm.RenderFrame();
        // AdvanceDialogueTurn must NOT bypass an active choice prompt
        size_t beforeCount = gm.UI().GetDialogueChoiceCount();
        gm.UI().AdvanceDialogueTurn();
        if (!gm.UI().IsDialogueWaitingForChoice() || gm.UI().GetDialogueChoiceCount() != beforeCount) {
            std::cerr << "[SmokeTest] FAIL: AdvanceDialogueTurn wrongly bypassed dialogue choice prompt\n";
            return 164;
        }
        // Select choice 0 (Ask about Jongno alley military grain)
        if (!gm.UI().SelectDialogueChoice(0) || gm.UI().IsDialogueWaitingForChoice() ||
            gm.UI().GetDialogueTurnCount() != 2) {
            std::cerr << "[SmokeTest] FAIL: Selecting grain inquiry topic did not launch talk_turns\n";
            return 165;
        }
        // Advance Turn 0 (Yi-do asks) -> Turn 1 (Yoon answers & offers 3 reply choices)
        gm.UI().AdvanceDialogueTurn();
        if (!gm.UI().IsDialogueWaitingForChoice() || gm.UI().GetDialogueChoiceCount() != 3) {
            std::cerr << "[SmokeTest] FAIL: Turn 1 did not present 3 interactive player reply choices\n";
            return 166;
        }
        gm.RenderFrame();
        // Pick reply choice 0 -> splices 2 follow-up reply_turns (total turns = 4) and advances to turn 2
        if (!gm.UI().SelectDialogueChoice(0) || gm.UI().IsDialogueWaitingForChoice() ||
            gm.UI().GetDialogueTurnCount() != 4 || gm.UI().GetDialogueTurnIndex() != 2) {
            std::cerr << "[SmokeTest] FAIL: Selecting reply choice 0 did not splice reply_turns cleanly\n";
            return 167;
        }
        while (gm.UI().IsDialogueOpen()) {
            gm.UI().AdvanceDialogueTurn();
        }
        if (gm.Quests().GetQuestStatus("sq_karma_hanyang_grain") != QuestStatus::ReadyToTurnIn ||
            gm.Quests().GetQuestStatus("ms1_ch0a_hanyang_farewell") != QuestStatus::NotStarted) {
            std::cerr << "[SmokeTest] FAIL: Grain inquiry did not mark sq_karma_hanyang_grain ReadyToTurnIn cleanly\n";
            return 168;
        }
        std::cout << "[SmokeTest] Interactive NPC dialogue topic hub & branching reply choices (sq_karma_hanyang_grain -> Yoon Seo-jin) verified\n";
    }

    // Test Named Monster Persistent Defeat State & Retroactive Quest Auto-Clear on Accept (hanyang_podu_captain)
    {
        constexpr int kNamedSlot = 93;
        gm.Save().DeleteSave(kNamedSlot);
        gm.StartNewGame("NamedKillTester");

        // 1. Kill named enemy (hanyang_podu_captain) BEFORE accepting ms1_ch1_hanyang_stealth
        auto& monsters = gm.Entities().GetMonsters();
        bool killedCaptain = false;
        for (auto& mon : monsters) {
            if (mon.alive && mon.specId == "hanyang_podu_captain") {
                gm.Combat().ApplyDamageToMonster(mon, 9999, gm.Entities().GetPlayer().pos, 0.0f);
                killedCaptain = !mon.alive;
                break;
            }
        }
        if (!killedCaptain || !gm.Entities().IsNamedMonsterDefeated("hanyang_podu_captain")) {
            std::cerr << "[SmokeTest] FAIL: Defeating named hanyang_podu_captain did not record persistent defeat\n";
            return 169;
        }

        // 2. Map transition & Save/Load MUST preserve defeated named enemy (never respawns!)
        gm.ChangeMap("map_pocheon", 4, 20, false);
        gm.ChangeMap("map_hanyang", 12, 27, false);
        for (const auto& mon : gm.Entities().GetMonsters()) {
            if (mon.specId == "hanyang_podu_captain") {
                std::cerr << "[SmokeTest] FAIL: Defeated named hanyang_podu_captain respawned on map re-entry\n";
                return 170;
            }
        }
        if (!gm.Save().SaveGame(kNamedSlot, true)) return 171;
        gm.StartNewGame("NamedResetTester");
        if (gm.Entities().IsNamedMonsterDefeated("hanyang_podu_captain")) return 171;
        if (!gm.ContinueSavedGame(kNamedSlot, true) ||
            !gm.Entities().IsNamedMonsterDefeated("hanyang_podu_captain")) {
            gm.Save().DeleteSave(kNamedSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore defeated_named_monsters\n";
            return 172;
        }
        for (const auto& mon : gm.Entities().GetMonsters()) {
            if (mon.specId == "hanyang_podu_captain") {
                gm.Save().DeleteSave(kNamedSlot);
                std::cerr << "[SmokeTest] FAIL: Defeated named hanyang_podu_captain respawned after Save/Load\n";
                return 173;
            }
        }
        gm.Save().DeleteSave(kNamedSlot);

        // 3. Accepting ms1_ch1_hanyang_stealth AFTER captain is already dead MUST retroactively auto-complete immediately!
        int goldBefore = gm.Economy().GetGold();
        if (!gm.Quests().AcceptQuest("ms1_ch1_hanyang_stealth") ||
            gm.Quests().GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Completed ||
            gm.Economy().GetGold() <= goldBefore ||
            !gm.Quests().NpcHasAvailableOffer("npc_pocheon_monk")) {
            std::cerr << "[SmokeTest] FAIL: Accepting ms1_ch1_hanyang_stealth did not retroactively clear from defeated named captain\n";
            return 174;
        }
        std::cout << "[SmokeTest] Named monster persistent defeat (Save/Load + no respawn) & retroactive quest clear on accept verified\n";
    }

    // Test Expanded RL Observations (30d Mirror / 24d Boss) & Pure C++ MLP Inference Engine (RLPolicyModel)
    {
        // 1. In-memory JSON MLP inference & strict action-masking verification
        RLPolicyModel unitModel;
        nlohmann::json mockJson = {
            {"format", "jangbaek_mlp_v1"},
            {"model_id", "unit_test_mlp"},
            {"arena", "mindscape"},
            {"obs_dim", 4},
            {"action_dim", 3},
            {"activation", "tanh"},
            {"layers", {
                {{"weight", {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}}}, {"bias", {0.0f, 0.0f}}},
                {{"weight", {{2.0f, 0.0f}, {0.5f, 1.0f}, {-1.0f, 0.0f}}}, {"bias", {0.0f, 0.1f, -0.5f}}}
            }}
        };
        if (!unitModel.LoadFromJson(mockJson) || !unitModel.IsLoaded() ||
            unitModel.ObsDim() != 4 || unitModel.ActionDim() != 3) {
            std::cerr << "[SmokeTest] FAIL: RLPolicyModel failed to load valid JSON weights\n";
            return 175;
        }
        float mockObs[4] = {1.0f, 0.2f, 0.0f, 0.0f};
        bool maskAll[3] = {true, true, true};
        bool maskNo0[3] = {false, true, true};
        int bestUnmasked = unitModel.SelectAction(mockObs, 4, maskAll, 3, 0.0f);
        int bestMasked = unitModel.SelectAction(mockObs, 4, maskNo0, 3, 0.0f);
        if (bestUnmasked != 0 || bestMasked != 1) {
            std::cerr << "[SmokeTest] FAIL: RLPolicyModel action masking mismatch (got "
                      << bestUnmasked << ", " << bestMasked << ")\n";
            return 176;
        }

        // 2. Verify expanded 30d Mirror-Self & 24d Boss observations stay strictly within [-1, 1]
        gm.Entities().ResetMindscapeRLArena(1, 5, {"whirlwind_slash", "ember_bolt", "aegis_heal"}, false);
        MirrorSelfObservation mo = gm.Entities().ComputeMirrorObservation();
        for (float v : mo.features) {
            if (!std::isfinite(v) || v < -1.001f || v > 1.001f) {
                std::cerr << "[SmokeTest] FAIL: Expanded 30d MirrorSelfObservation out of [-1, 1]\n";
                return 177;
            }
        }
        // Check wall clearance features [26..29] are active and non-zero in open mindscape arena
        if (mo.features[26] <= 0.0f && mo.features[27] <= 0.0f && mo.features[28] <= 0.0f && mo.features[29] <= 0.0f) {
            std::cerr << "[SmokeTest] FAIL: MirrorSelfObservation wall clearance raycasts all zero\n";
            return 178;
        }
        gm.Entities().ResetBossRLArena(8, {"whirlwind_slash", "ember_bolt", "aegis_heal"});
        BossObservation bo = gm.Entities().ComputeBossObservation();
        for (float v : bo.features) {
            if (!std::isfinite(v) || v < -1.001f || v > 1.001f) {
                std::cerr << "[SmokeTest] FAIL: Expanded 24d BossObservation out of [-1, 1]\n";
                return 179;
            }
        }
        // If trained models are present in data/rl_models/, verify live masked C++ inference
        if (gm.Entities().HasLoadedMirrorPolicyModel()) {
            gm.Entities().ResetMindscapeRLArena(1, 5, {"whirlwind_slash", "ember_bolt", "aegis_heal"}, false);
            auto mm = gm.Entities().ComputeMirrorActionMask();
            MirrorSelfActionId ma = gm.Entities().StepMirrorPolicyDecision();
            if (!mm[static_cast<size_t>(ma)]) {
                std::cerr << "[SmokeTest] FAIL: Trained Mirror RLPolicyModel selected a masked-out invalid action\n";
                return 180;
            }
        }
        if (gm.Entities().HasLoadedBossPolicyModel("dokkaebi_king")) {
            gm.Entities().ResetBossRLArena(8, {"whirlwind_slash", "ember_bolt", "aegis_heal"});
            const BossSpec* dkSpec = gm.Data().GetBossSpec("dokkaebi_king");
            auto bm = gm.Entities().ComputeBossActionMask();
            const BossBTNode* btOut = nullptr;
            BossActionId ba = gm.Entities().StepBossPolicyDecision(*dkSpec, btOut);
            if (!bm[static_cast<size_t>(ba)]) {
                std::cerr << "[SmokeTest] FAIL: Trained Boss RLPolicyModel selected a masked-out invalid action\n";
                return 181;
            }
        }
        gm.Entities().SetExternalRLStepControl(false, false);
        std::cout << "[SmokeTest] Expanded RL observations (30d/24d) & Pure C++ MLP inference (mirror="
                  << (gm.Entities().HasLoadedMirrorPolicyModel() ? "loaded" : "fallback")
                  << ", boss=" << (gm.Entities().HasLoadedBossPolicyModel("dokkaebi_king") ? "loaded" : "fallback")
                  << ") verified\n";
    }

    // Test Expanded Max Level (30), Monster Archetypes / Regional Expected Levels & F11 Dev Hot-Reload
    {
        if (gm.Data().GetPlayerSpec().maxLevel < 30) {
            std::cerr << "[SmokeTest] FAIL: Player max_level should be >= 30\n";
            return 182;
        }
        const MonsterSpec* agileMon = gm.Data().GetMonsterSpec("jangsanbeom");
        const MonsterSpec* tankMon = gm.Data().GetMonsterSpec("bulgasari");
        const MapSpec* hyesanMap = gm.Data().GetMapSpec("map_hyesan");
        if (!agileMon || agileMon->archetype != "agile" || agileMon->evasionPct < 10.0f ||
            !tankMon || tankMon->archetype != "tank" || tankMon->def < 15 ||
            !hyesanMap || hyesanMap->expectedLevel < 15) {
            std::cerr << "[SmokeTest] FAIL: Monster archetypes or regional expected_level missing\n";
            return 183;
        }
#ifdef JANGBAEK_ENABLE_ADMIN_MODE
        if (!AdminToolModule::Get().HotReloadBalanceData(gm)) {
            std::cerr << "[SmokeTest] FAIL: Developer Mode F11 HotReloadBalanceData failed\n";
            return 184;
        }
#endif
        std::cout << "[SmokeTest] Max Level 30, Monster Archetypes (agile/tank/bruiser/mystic), Regional Levels & Dev Hot-Reload verified\n";
    }

    // Test Data-Driven Dynamic Zero-Delay BGM Routing (Curfew -> Guard Chase -> Captain Alert -> Village)
    {
        if (gm.Data().GetAudioTrackCount() < 3 || gm.Data().GetAudioRoutingRuleCount() < 5 ||
            gm.Audio().GetMissingAudioFileCount() > 0) {
            std::cerr << "[SmokeTest] FAIL: Audio manifest missing tracks/rules or missing files ("
                      << gm.Audio().GetMissingAudioFileCount() << " missing)\n";
            return 185;
        }
        // Reset cleanly to map_hanyang before curfew
        gm.StartNewGame("SmokeBgm");
        if (gm.Audio().GetActiveRuleId() != "hanyang_peaceful" ||
            gm.Audio().GetActiveTrackId() != "bgm_pyongyang_mist") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_peaceful (bgm_pyongyang_mist) before curfew, got rule="
                      << gm.Audio().GetActiveRuleId() << " track=" << gm.Audio().GetActiveTrackId() << "\n";
            return 186;
        }
        // Trigger curfew alert (hanyang_curfew_alert) -> must immediately switch to hanyang_curfew_stealth (bgm_pyongyang_night)
        gm.Quests().SetWorldFlag("hanyang_curfew_alert");
        if (gm.Audio().GetActiveRuleId() != "hanyang_curfew_stealth" ||
            gm.Audio().GetActiveTrackId() != "bgm_pyongyang_night") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_curfew_stealth (bgm_pyongyang_night) on curfew, got rule="
                      << gm.Audio().GetActiveRuleId() << " track=" << gm.Audio().GetActiveTrackId() << "\n";
            return 187;
        }
        // Simulate non-captain guard spotting player (without reaching captain yet) -> hanyang_guard_chase
        auto& mons = gm.Entities().GetMonsters();
        size_t guardIdx = mons.size();
        size_t captainIdx = mons.size();
        for (size_t i = 0; i < mons.size(); ++i) {
            if (!mons[i].alive) continue;
            if (mons[i].specId == "hanyang_guard" && guardIdx == mons.size()) guardIdx = i;
            if (mons[i].specId == "hanyang_podu_captain" && captainIdx == mons.size()) captainIdx = i;
        }
        if (guardIdx == mons.size() || captainIdx == mons.size()) {
            std::cerr << "[SmokeTest] FAIL: Hanyang guard or podu captain not found for BGM alert test\n";
            return 188;
        }
        mons[guardIdx].alertState = GuardAlertState::Alerted;
        gm.Audio().SyncBgmImmediate();
        if (gm.Audio().GetActiveRuleId() != "hanyang_guard_chase") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_guard_chase when guard spots player, got rule="
                      << gm.Audio().GetActiveRuleId() << "\n";
            return 189;
        }
        // Propagate alert to Podu Captain (hanyang_podu_captain) -> must immediately switch to hanyang_captain_alert
        gm.Entities().PropagateGuardAlert(captainIdx);
        if (gm.Audio().GetActiveRuleId() != "hanyang_captain_alert") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_captain_alert when alert reaches captain, got rule="
                      << gm.Audio().GetActiveRuleId() << "\n";
            return 190;
        }
        // Verify Village & Indoor maps route to village_default (bgm_sunny_village)
        for (const char* vMap : {"town", "interior_inn", "interior_elder"}) {
            gm.ChangeMap(vMap, 8, 8, false);
            if (gm.Audio().GetActiveRuleId() != "village_default" ||
                gm.Audio().GetActiveTrackId() != "bgm_sunny_village") {
                std::cerr << "[SmokeTest] FAIL: Expected village_default (bgm_sunny_village) on " << vMap
                          << ", got rule=" << gm.Audio().GetActiveRuleId()
                          << " track=" << gm.Audio().GetActiveTrackId() << "\n";
                return 191;
            }
        }
        std::cout << "[SmokeTest] Dynamic Zero-Delay BGM Routing (peaceful -> curfew -> guard chase -> captain alert -> village) verified\n";

        // Verify Data-Driven SFX / UI Voice Pool (variant_of groups, cooldown spam guard, safe unknown-ID fallback)
        if (gm.Audio().GetSfxGroupCount() < 15 ||
            (gm.Audio().IsAudioDeviceActive() && gm.Audio().GetPreloadedSfxCount() < 15)) {
            std::cerr << "[SmokeTest] FAIL: Expected >=15 SFX groups (and >=15 preloaded clips when hw active), got entries="
                      << gm.Audio().GetPreloadedSfxCount() << " groups=" << gm.Audio().GetSfxGroupCount() << "\n";
            return 191;
        }
        for (const char* reqSfx : {"sfx_sword_slash", "sfx_hit_flesh", "sfx_hit_crit", "sfx_dosul_cast",
                                   "sfx_roll", "sfx_loot_pickup", "sfx_ui_click"}) {
            if (!gm.Audio().HasSfx(reqSfx)) {
                std::cerr << "[SmokeTest] FAIL: Expected SFX group/id registered: " << reqSfx << "\n";
                return 191;
            }
        }
        // Advance clock to clear any cooldown from earlier smoke-test combat steps
        gm.Audio().Update(1.0f);
        if (!gm.Audio().PlaySfx("sfx_sword_slash")) {
            std::cerr << "[SmokeTest] FAIL: PlaySfx(sfx_sword_slash) failed on first trigger\n";
            return 191;
        }
        const std::string firstVariant = gm.Audio().GetLastPlayedSfxId();
        if (firstVariant != "sfx_sword_slash_01" && firstVariant != "sfx_sword_slash_02") {
            std::cerr << "[SmokeTest] FAIL: Unexpected variant resolved for sfx_sword_slash: " << firstVariant << "\n";
            return 191;
        }
        // Immediate back-to-back trigger inside cooldown_sec (0.06s) must be throttled
        if (gm.Audio().PlaySfx("sfx_sword_slash")) {
            std::cerr << "[SmokeTest] FAIL: Expected sfx_sword_slash cooldown guard to throttle immediate re-trigger\n";
            return 191;
        }
        // Advance past cooldown -> must play again and rotate variant
        gm.Audio().Update(0.12f);
        if (!gm.Audio().PlaySfx("sfx_sword_slash")) {
            std::cerr << "[SmokeTest] FAIL: PlaySfx(sfx_sword_slash) failed after cooldown elapsed\n";
            return 191;
        }
        if (gm.Audio().PlaySfx("__nonexistent_sfx_id__")) {
            std::cerr << "[SmokeTest] FAIL: Expected nonexistent SFX ID to return false safely\n";
            return 191;
        }
        std::cout << "[SmokeTest] Data-Driven SFX Voice Pool (" << gm.Audio().GetPreloadedSfxCount()
                  << " clips, " << gm.Audio().GetSfxGroupCount()
                  << " groups, variant rotation & cooldown guard) verified\n";

        // Verify 4-Channel Audio Volume Controls (Master / BGM / Combat SFX / UI SFX), Mute & Settings Persistence
        const std::string tmpAudioCfg = (fs::path(gm.GetBasePath()) / "saves" / "_smoke_audio_settings.json").string();
        gm.Audio().SetMasterVolumeLevel(0.60f, false);
        gm.Audio().SetBgmVolumeLevel(0.50f, false);
        gm.Audio().SetSfxVolumeLevel(0.75f, false);
        gm.Audio().SetUiSfxVolumeLevel(0.40f, false);
        gm.Audio().SetBgmMuted(true, false);
        gm.Audio().SetUiSfxMuted(false, false);
        if (gm.Audio().GetEffectiveBgmGain() > 0.001f ||
            std::fabs(gm.Audio().GetEffectiveSfxGain(false) - 0.45f) > 0.01f ||
            std::fabs(gm.Audio().GetEffectiveSfxGain(true) - 0.24f) > 0.01f) {
            std::cerr << "[SmokeTest] FAIL: Audio channel effective gains mismatch\n";
            return 191;
        }
        if (!gm.Audio().SaveUserSettings(tmpAudioCfg)) {
            std::cerr << "[SmokeTest] FAIL: Could not save audio user settings to " << tmpAudioCfg << "\n";
            return 191;
        }
        gm.Audio().ResetVolumeSettings(false);
        if (!gm.Audio().LoadUserSettings(tmpAudioCfg) ||
            !gm.Audio().IsBgmMuted() ||
            std::fabs(gm.Audio().GetMasterVolumeLevel() - 0.60f) > 0.01f ||
            std::fabs(gm.Audio().GetSfxVolumeLevel() - 0.75f) > 0.01f ||
            std::fabs(gm.Audio().GetUiSfxVolumeLevel() - 0.40f) > 0.01f) {
            std::cerr << "[SmokeTest] FAIL: Audio settings persistence round-trip mismatch\n";
            std::error_code ec;
            std::filesystem::remove(tmpAudioCfg, ec);
            return 191;
        }
        {
            std::error_code ec;
            std::filesystem::remove(tmpAudioCfg, ec);
        }
        gm.Audio().ResetVolumeSettings(false);
        std::cout << "[SmokeTest] 4-Channel Audio Volume (Master/BGM/Combat SFX/UI SFX), Mute & JSON Persistence verified\n";
    }

    // Test Separated data/dosul_chants.json + Gucheon Thunder Rite (Target Split, Good Karma Bonus, Mastery 1->2->4 Branches & Geukseong Electric Shield)
    {
        const DosulChantSpec* chant = gm.Data().GetDosulChant("thunder_rite_gucheon");
        if (!chant || chant->ringHanja.empty() || chant->verticalLeftHanja.empty() ||
            chant->verticalRightHanja.empty() || chant->sealHanja.empty()) {
            std::cerr << "[SmokeTest] FAIL: data/dosul_chants.json missing thunder_rite_gucheon chant\n";
            return 191;
        }
        if (gm.Resources().HasDosulFont()) {
            if (!gm.Resources().HasDosulGlyphs(chant->ringHanja) ||
                !gm.Resources().HasDosulGlyphs(chant->verticalLeftHanja) ||
                !gm.Resources().HasDosulGlyphs(chant->verticalRightHanja) ||
                !gm.Resources().HasDosulGlyphs(chant->sealHanja)) {
                std::cerr << "[SmokeTest] FAIL: Dosul font missing real Hanja glyphs for thunder_rite_gucheon\n";
                return 191;
            }
        }
        const SkillSpec* trSpec = gm.Data().GetSkillSpec("dosul_thunder_rite");
        const SkillSpec* trPass = gm.Data().GetSkillSpec("gucheon_thunder_mind");
        if (!trSpec || !trPass || trSpec->basePassiveId != "gucheon_thunder_mind" ||
            trSpec->castChantId != "thunder_rite_gucheon" || trSpec->castAnim != "thunder_rite") {
            std::cerr << "[SmokeTest] FAIL: dosul_thunder_rite / gucheon_thunder_mind spec mismatch\n";
            return 191;
        }

        gm.ChangeMap("field", 10, 10, false);
        auto& player = gm.Entities().GetPlayerMutable();
        player.facingVec = Vector2{1.0f, 0.0f};
        player.dir = Direction8::Right;
        player.mp = static_cast<float>(player.maxMp);
        player.energy = static_cast<float>(player.maxEnergy);
        player.status = StatusEffectState{};
        gm.Skills().UnlockSkill("gucheon_thunder_mind", false);
        gm.Skills().UnlockSkill("dosul_thunder_rite", false);

        auto& mons = gm.Entities().GetMonsters();
        if (mons.size() < 3) {
            std::cerr << "[SmokeTest] FAIL: Need >=3 field monsters for Thunder Rite split-damage test\n";
            return 191;
        }
        Vector2 aimPos{player.pos.x + 96.0f, player.pos.y};
        for (size_t i = 0; i < mons.size(); ++i) {
            mons[i].alive = false;
        }

        // Helper to execute dosul_thunder_rite cast immediately through Skills::Update
        auto castThunderRiteNow = [&](int tier, int goodKarmaVal) -> bool {
            gm.Combat().ClearTransientEffects();
            player.mp = static_cast<float>(player.maxMp);
            player.energy = static_cast<float>(player.maxEnergy);
            player.goodKarma = goodKarmaVal;
            player.status = StatusEffectState{};
            gm.Skills().SetSkillMastery("dosul_thunder_rite", tier, 0.0f, 0);
            if (!gm.Skills().TryCastSkillById("dosul_thunder_rite", true)) return false;
            if (!gm.Skills().IsCasting()) return false;
            gm.Skills().Update(1.7f); // Completes 1.6s cast
            return !gm.Skills().IsCasting();
        };

        // 1) Single-target vs 3-target damage splitting & lightning arcs (Tier 1 = 1 bolt)
        mons[0].alive = true; mons[0].maxHp = 50000; mons[0].hp = 50000; mons[0].pos = aimPos;
        int strikesBefore = gm.Combat().GetTotalThunderStrikesExecuted();
        if (!castThunderRiteNow(1, 0)) {
            std::cerr << "[SmokeTest] FAIL: dosul_thunder_rite Tier 1 cast failed\n";
            return 191;
        }
        int singleDmg0Karma = gm.Combat().GetLastThunderSplitDamage();
        if (gm.Combat().GetTotalThunderStrikesExecuted() - strikesBefore != 1 ||
            gm.Combat().GetPendingThunderStrikeCount() != 0 ||
            gm.Combat().GetLastThunderTargetCount() != 1 ||
            singleDmg0Karma <= 0) {
            std::cerr << "[SmokeTest] FAIL: Tier 1 single-target Thunder Rite strike count/damage mismatch\n";
            return 191;
        }

        // 2) Good Karma (+60) scales single-target damage upward
        mons[0].alive = true; mons[0].hp = 50000; mons[0].pos = aimPos;
        if (!castThunderRiteNow(1, 60)) {
            std::cerr << "[SmokeTest] FAIL: dosul_thunder_rite Good Karma cast failed\n";
            return 191;
        }
        int singleDmg60Karma = gm.Combat().GetLastThunderSplitDamage();
        if (singleDmg60Karma <= singleDmg0Karma) {
            std::cerr << "[SmokeTest] FAIL: Expected goodKarma=60 dmg (" << singleDmg60Karma
                      << ") > goodKarma=0 dmg (" << singleDmg0Karma << ")\n";
            return 191;
        }

        // 3) 3 targets in radius share damage (each takes strictly less than single-target burst) + arcs spawned
        for (int k = 0; k < 3; ++k) {
            mons[k].alive = true;
            mons[k].maxHp = 50000;
            mons[k].hp = 50000;
            mons[k].pos = Vector2{aimPos.x + static_cast<float>(k - 1) * 14.0f, aimPos.y};
        }
        if (!castThunderRiteNow(1, 0)) {
            std::cerr << "[SmokeTest] FAIL: dosul_thunder_rite 3-target cast failed\n";
            return 191;
        }
        int split3Dmg = gm.Combat().GetLastThunderSplitDamage();
        if (gm.Combat().GetLastThunderTargetCount() != 3 ||
            split3Dmg >= singleDmg0Karma ||
            gm.Combat().GetActiveLightningArcCount() < 3) {
            std::cerr << "[SmokeTest] FAIL: 3-target split damage/arcs mismatch (targets="
                      << gm.Combat().GetLastThunderTargetCount() << " splitDmg=" << split3Dmg
                      << " singleDmg=" << singleDmg0Karma << " arcs=" << gm.Combat().GetActiveLightningArcCount() << ")\n";
            return 191;
        }

        // 4) Tier 6 -> 2-direction twin bolts (1 immediate + 1 pending)
        strikesBefore = gm.Combat().GetTotalThunderStrikesExecuted();
        if (!castThunderRiteNow(6, 0)) {
            std::cerr << "[SmokeTest] FAIL: dosul_thunder_rite Tier 6 cast failed\n";
            return 191;
        }
        if (gm.Combat().GetPendingThunderStrikeCount() != 1) {
            std::cerr << "[SmokeTest] FAIL: Tier 6 expected 1 pending branch bolt, got "
                      << gm.Combat().GetPendingThunderStrikeCount() << "\n";
            return 191;
        }
        gm.Combat().Update(0.25f);
        if (gm.Combat().GetTotalThunderStrikesExecuted() - strikesBefore != 2) {
            std::cerr << "[SmokeTest] FAIL: Tier 6 expected 2 total bolts executed\n";
            return 191;
        }

        // 5) Tier 13 (Geukseong) -> 4-direction bolts + Electric Shield + Combat Buff
        strikesBefore = gm.Combat().GetTotalThunderStrikesExecuted();
        if (!castThunderRiteNow(13, 50)) {
            std::cerr << "[SmokeTest] FAIL: dosul_thunder_rite Tier 13 Geukseong cast failed\n";
            return 191;
        }
        if (gm.Combat().GetPendingThunderStrikeCount() != 3 ||
            player.status.electricShieldTimer < 5.0f ||
            player.status.shieldHp < 90 ||
            player.status.atkBuffMult < 1.24f) {
            std::cerr << "[SmokeTest] FAIL: Tier 13 Geukseong 4-bolt / electric shield / buff mismatch\n";
            return 191;
        }
        gm.Combat().Update(0.30f);
        if (gm.Combat().GetTotalThunderStrikesExecuted() - strikesBefore != 4) {
            std::cerr << "[SmokeTest] FAIL: Tier 13 expected 4 total bolts executed\n";
            return 191;
        }
        gm.Combat().ClearTransientEffects();
        std::cout << "[SmokeTest] Separated data/dosul_chants.json & Gucheon Thunder Rite (split=" << singleDmg0Karma
                  << "->" << split3Dmg << ", karma=" << singleDmg60Karma
                  << ", mastery 1->2->4 bolts, Geukseong electric shield) verified\n";
    }

    // Test New-Journey Automatic Save Slot Allocation (never clobbers occupied slots) + Ground Loot Auto/Manual Modes
    {
        // 1. Isolated slot allocation test using slots 91..93
        gm.Save().DeleteSave(91);
        gm.Save().DeleteSave(92);
        if (!gm.Save().SaveGame(91, true)) {
            std::cerr << "[SmokeTest] FAIL: Could not create isolated test save slot 91\n";
            return 192;
        }
        int nextEmpty = gm.Save().FindNextEmptySlot(91, 95);
        if (nextEmpty != 92) {
            std::cerr << "[SmokeTest] FAIL: Expected FindNextEmptySlot(91,95)==92, got " << nextEmpty << "\n";
            gm.Save().DeleteSave(91);
            return 193;
        }
        gm.Save().DeleteSave(91);
        gm.Save().DeleteSave(92);

        // 2. Ground loot drop + Auto-Loot vs Manual-Loot verification
        const bool prevAutoLoot = gm.Input().IsAutoLootEnabled();
        gm.Entities().ClearLootDrops();
        int beforePotions = gm.Economy().GetItemCount("potion_hp");
        Vector2 pPos = gm.Entities().GetPlayer().pos;

        // Manual-Loot mode: item stays on ground until explicit pickup
        gm.Input().SetAutoLootEnabled(false, false);
        gm.Entities().SpawnLootDrop("potion_hp", 2, pPos, 0.0f);
        gm.Entities().Update(0.05f);
        if (gm.Entities().GetLootDrops().size() != 1 ||
            gm.Economy().GetItemCount("potion_hp") != beforePotions) {
            std::cerr << "[SmokeTest] FAIL: Manual-loot mode should keep ground loot until pickup key\n";
            gm.Input().SetAutoLootEnabled(prevAutoLoot, false);
            return 194;
        }
        if (!gm.Entities().TryPickupNearestLoot(80.0f) ||
            !gm.Entities().GetLootDrops().empty() ||
            gm.Economy().GetItemCount("potion_hp") != beforePotions + 2) {
            std::cerr << "[SmokeTest] FAIL: Manual-loot TryPickupNearestLoot failed\n";
            gm.Input().SetAutoLootEnabled(prevAutoLoot, false);
            return 195;
        }

        // Auto-Loot mode: item automatically collected on proximity update
        gm.Input().SetAutoLootEnabled(true, false);
        gm.Entities().SpawnLootDrop("potion_hp", 1, pPos, 0.0f);
        gm.Entities().Update(0.05f);
        if (!gm.Entities().GetLootDrops().empty() ||
            gm.Economy().GetItemCount("potion_hp") != beforePotions + 3) {
            std::cerr << "[SmokeTest] FAIL: Auto-loot mode did not automatically collect nearby ground drop\n";
            gm.Input().SetAutoLootEnabled(prevAutoLoot, false);
            return 196;
        }
        gm.Input().SetAutoLootEnabled(prevAutoLoot, false);
        std::cout << "[SmokeTest] New-Journey Slot Allocation & Ground Loot System (Auto/Manual Looting) verified\n";
    }

    // Test RFC 8439 ChaCha20-Poly1305 AEAD, Encrypted Save Tamper Rejection & Shipping JBPK Pack Round-Trip
    {
        if (!CryptoAEAD::SelfTestRFC8439()) {
            std::cerr << "[SmokeTest] FAIL: RFC 8439 ChaCha20-Poly1305 self-test failed\n";
            return 197;
        }

        // 1. Encrypted Save (JBSV v1) round-trip + 1-byte tamper rejection on isolated slot 94
        constexpr int kEncSlot = 94;
        const bool prevEnc = gm.Save().IsSaveEncryptionEnabled();
        gm.Save().DeleteSave(kEncSlot);
        gm.StartNewGame("EncryptedHero");
        gm.Economy().AddGold(321);
        int expectedGold = gm.Economy().GetGold();
        gm.Save().SetSaveEncryptionEnabled(true);
        if (!gm.Save().SaveGame(kEncSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: Encrypted save write failed\n";
            gm.Save().SetSaveEncryptionEnabled(prevEnc);
            return 198;
        }
        // Verify on-disk file is sealed JBSV (not plaintext JSON)
        fs::path encPath = fs::path(gm.GetBasePath()) / "saves" / "slot94.json";
        std::vector<uint8_t> rawSaved;
        {
            std::ifstream in(encPath, std::ios::binary | std::ios::ate);
            auto sz = in.tellg();
            in.seekg(0, std::ios::beg);
            rawSaved.resize(static_cast<size_t>(sz));
            in.read(reinterpret_cast<char*>(rawSaved.data()), sz);
        }
        if (!AssetPackVfs::IsEncryptedSaveBlob(rawSaved)) {
            std::cerr << "[SmokeTest] FAIL: Encrypted save missing JBSV magic header\n";
            gm.Save().DeleteSave(kEncSlot);
            gm.Save().SetSaveEncryptionEnabled(prevEnc);
            return 199;
        }
        SaveSlotSummary encSummary = gm.Save().GetSlotSummary(kEncSlot);
        if (!encSummary.exists || encSummary.playerName != "EncryptedHero") {
            std::cerr << "[SmokeTest] FAIL: Encrypted save GetSlotSummary failed\n";
            gm.Save().DeleteSave(kEncSlot);
            gm.Save().SetSaveEncryptionEnabled(prevEnc);
            return 200;
        }
        gm.StartNewGame("OtherHero");
        if (!gm.Save().LoadGame(kEncSlot, true) ||
            gm.Entities().GetPlayer().name != "EncryptedHero" ||
            gm.Economy().GetGold() != expectedGold) {
            std::cerr << "[SmokeTest] FAIL: Encrypted save LoadGame mismatch\n";
            gm.Save().DeleteSave(kEncSlot);
            gm.Save().SetSaveEncryptionEnabled(prevEnc);
            return 201;
        }
        // Tamper 1 bit in ciphertext & remove backup -> LoadGame MUST reject!
        fs::remove(fs::path(gm.GetBasePath()) / "saves" / "slot94.json.bak");
        rawSaved[rawSaved.size() - 1] ^= 0x01;
        {
            std::ofstream out(encPath, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(rawSaved.data()), static_cast<std::streamsize>(rawSaved.size()));
        }
        if (gm.Save().LoadGame(kEncSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: Tampered encrypted save was NOT rejected!\n";
            gm.Save().DeleteSave(kEncSlot);
            gm.Save().SetSaveEncryptionEnabled(prevEnc);
            return 202;
        }
        gm.Save().DeleteSave(kEncSlot);
        gm.Save().SetSaveEncryptionEnabled(prevEnc);

        // 2. If dist/JangbaekRPG/data.pak & assets.pak exist, verify full Python->C++ VFS mount + MessagePack + PNG decode!
        fs::path distDir = fs::path(gm.GetBasePath()) / "dist" / "JangbaekRPG";
        if (fs::exists(distDir / "data.pak") && fs::exists(distDir / "assets.pak")) {
            AssetPackVfs testVfs;
            testVfs.SetShippingPackOnly(true);
            uint8_t dKey[CryptoAEAD::kKeySize];
            CryptoAEAD::DeriveDataPackKey(dKey);
            bool okD = testVfs.MountPack((distDir / "data.pak").string(), dKey);
            std::memset(dKey, 0, sizeof(dKey));
            bool okA = testVfs.MountPack((distDir / "assets.pak").string(), nullptr);
            nlohmann::json qj;
            std::vector<uint8_t> pngBytes;
            if (!okD || !okA || !testVfs.ReadJson("data/quests.json", qj) ||
                !qj.contains("quests") || qj["quests"].empty() ||
                !testVfs.ReadBytes("assets/tiles/tile_00_grass.png", pngBytes) || pngBytes.size() < 32) {
                std::cerr << "[SmokeTest] FAIL: Shipping data.pak/assets.pak cross-check failed\n";
                return 203;
            }
            Image testImg = LoadImageFromMemory(".png", pngBytes.data(), static_cast<int>(pngBytes.size()));
            bool imgOk = (testImg.data != nullptr && testImg.width == 32 && testImg.height == 32);
            if (testImg.data) UnloadImage(testImg);
            if (!imgOk) {
                std::cerr << "[SmokeTest] FAIL: Lossless optimized PNG from assets.pak failed to decode\n";
                return 204;
            }
        }
        std::cout << "[SmokeTest] RFC 8439 ChaCha20-Poly1305 AEAD, Encrypted Save Tamper Rejection & JBPK AssetPack VFS verified\n";
    }

    // Test Read-Only Hot-Patch Client primitives (SemVer, BCrypt SHA-256, Lobby Update Notice Modal/Banner)
    {
        if (PatchClient::CompareSemVer("0.1.0", "0.2.0") >= 0 ||
            PatchClient::CompareSemVer("0.2.0", "0.1.9") <= 0 ||
            PatchClient::CompareSemVer("0.1.0-d2", "0.1.0") != 0 ||
            PatchClient::CompareSemVer("v1.0.0", "1.0.0") != 0) {
            std::cerr << "[SmokeTest] FAIL: PatchClient::CompareSemVer failed\n";
            return 205;
        }
        const char* kAbc = "abc";
        std::string abcSha = PatchClient::ComputeSha256Hex(reinterpret_cast<const uint8_t*>(kAbc), 3);
        if (abcSha != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") {
            std::cerr << "[SmokeTest] FAIL: PatchClient::ComputeSha256Hex NIST vector mismatch (" << abcSha << ")\n";
            return 206;
        }
        // Render Title screen with optional & required client update notice overlays
        PatchCheckResult prevPatch = gm.GetPatchResult();
        PatchCheckResult simPatch;
        simPatch.clientVersion = "0.1.0";
        simPatch.latestClientVersion = "0.2.0";
        simPatch.clientUpdateAvailable = true;
        simPatch.clientUpdateRequired = false;
        simPatch.activeDataPatchVersion = "0.1.0-d1";
        simPatch.dataPatchMounted = true;
        simPatch.downloadUrl = "https://example.com/releases/latest";
        gm.SetPatchResultForTest(simPatch);
        gm.SetScreen(GameScreen::Title);
        gm.UI().SetUpdateNoticeModalOpen(true);
        gm.RenderFrame();
        gm.UI().SetUpdateNoticeModalOpen(false);
        gm.RenderFrame();
        simPatch.clientUpdateRequired = true;
        gm.SetPatchResultForTest(simPatch);
        gm.UI().SetUpdateNoticeModalOpen(true);
        gm.RenderFrame();
        gm.UI().SetUpdateNoticeModalOpen(false);
        gm.SetPatchResultForTest(prevPatch);
        std::cout << "[SmokeTest] PatchClient SemVer, BCrypt SHA-256 & Lobby Update Notice Modal/Banner verified\n";
    }

    // Test Isolated AdminToolModule (src/dev/): Raise & Lower ALL Stats, Karma, Gold, Level, Combat Overrides,
    // Skill Unlock/Lock (incl. Passive override), Individual & Bulk Skill Tier/Mastery Up/Down, Quick Equip & UI Render
#ifdef JANGBAEK_ENABLE_ADMIN_MODE
    {
        gm.StartNewGame("AdminModeTester");
        auto& admin = AdminToolModule::Get();
        auto& ent = gm.Entities();
        auto& skills = gm.Skills();
        auto& eco = gm.Economy();

        // 1. Base & Special Stats Up/Down + Karma + Gold + Combat Stat Overrides + Reset
        int origStr = ent.GetPlayer().baseStr;
        int origAtk = ent.GetEffectivePlayerAtk();
        admin.AdjustBaseStat(gm, "str", 15);
        admin.AdjustBaseStat(gm, "doryeok", 10);
        admin.AdjustKarma(gm, 60, 40);
        admin.AdjustGold(gm, 5000);
        admin.AdjustCombatStat(gm, "atk", 100.0f);
        admin.AdjustCombatStat(gm, "move_speed_pct", 30.0f);
        if (ent.GetPlayer().baseStr != origStr + 15 ||
            ent.GetPlayer().baseDoryeok < 10 ||
            ent.GetPlayer().goodKarma != 60 || ent.GetPlayer().evilKarma != 40 ||
            ent.GetEffectivePlayerAtk() < origAtk + 120) {
            std::cerr << "[SmokeTest] FAIL: Admin stat raise verification failed\n";
            return 207;
        }
        // Lower everything back & test negative safety clamps
        admin.AdjustBaseStat(gm, "str", -15);
        admin.AdjustBaseStat(gm, "doryeok", -5);
        admin.AdjustKarma(gm, -30, -999);
        admin.AdjustGold(gm, -999999);
        admin.AdjustCombatStat(gm, "atk", -500.0f);    // Should clamp effective ATK >= 1
        admin.AdjustCombatStat(gm, "max_hp", -5000.0f); // Should clamp maxHp >= 10
        if (ent.GetPlayer().baseStr != origStr ||
            ent.GetPlayer().goodKarma != 30 || ent.GetPlayer().evilKarma != 0 ||
            eco.GetGold() != 0 ||
            ent.GetEffectivePlayerAtk() < 1 || ent.GetPlayer().maxHp < 10) {
            std::cerr << "[SmokeTest] FAIL: Admin stat lower & safety clamp verification failed\n";
            return 208;
        }
        admin.ResetAllStats(gm);
        if (ent.GetPlayer().goodKarma != 0 ||
            std::abs(admin.GetCombatStatBonus("atk")) > 1e-4f ||
            ent.GetPlayer().baseStr != gm.Data().GetPlayerSpec().baseStr) {
            std::cerr << "[SmokeTest] FAIL: Admin ResetAllStats verification failed\n";
            return 209;
        }

        // 2. Skill Unlock/Lock (Active + Passive), Tier Up/Down (1..13), Mastery% Up/Down, Bulk & Quick Equip
        admin.UnlockAllSkills(gm);
        admin.AdjustSkillTier(gm, "dosul_thunder_rite", 12); // 1 -> 13 (Geukseong)
        if (skills.GetSkillMastery("dosul_thunder_rite").tier != 13 ||
            skills.GetSkillMastery("dosul_thunder_rite").masteryPct < 99.9f) {
            std::cerr << "[SmokeTest] FAIL: Admin skill tier raise to Geukseong failed\n";
            return 210;
        }
        admin.AdjustSkillTier(gm, "dosul_thunder_rite", -5); // 13 -> 8
        admin.AdjustSkillMasteryPct(gm, "dosul_thunder_rite", 50.0f);
        admin.AdjustSkillMasteryPct(gm, "dosul_thunder_rite", -25.0f);
        if (skills.GetSkillMastery("dosul_thunder_rite").tier != 8 ||
            std::abs(skills.GetSkillMastery("dosul_thunder_rite").masteryPct - 25.0f) > 0.1f) {
            std::cerr << "[SmokeTest] FAIL: Admin skill tier/mastery lower failed\n";
            return 211;
        }
        // Locking a passive skill must suppress IsPassiveActive even when player level >= unlockLevel
        admin.SetPlayerLevel(gm, 20);
        if (!skills.IsPassiveActive("iron_sword_mind")) {
            std::cerr << "[SmokeTest] FAIL: Passive iron_sword_mind not active before admin lock\n";
            return 212;
        }
        admin.SetSkillUnlocked(gm, "iron_sword_mind", false);
        if (skills.IsPassiveActive("iron_sword_mind")) {
            std::cerr << "[SmokeTest] FAIL: Admin lock failed to deactivate passive skill\n";
            return 213;
        }
        admin.SetSkillUnlocked(gm, "iron_sword_mind", true);
        admin.SetAllSkillsMastery(gm, 1, 0.0f);
        admin.AdjustAllSkillsTier(gm, 3);  // All -> tier 4
        admin.AdjustAllSkillsTier(gm, -2); // All -> tier 2
        if (!skills.IsPassiveActive("iron_sword_mind") ||
            skills.GetSkillMastery("dosul_thunder_rite").tier != 2 ||
            !admin.ToggleEquipSkill(gm, "dosul_thunder_rite") ||
            skills.FindEquippedSlot("dosul_thunder_rite") < 0) {
            std::cerr << "[SmokeTest] FAIL: Admin bulk tier / quick equip failed\n";
            return 214;
        }
        admin.ResetAllSkillsToDefault(gm);

        // 3. Render Isolated AdminToolModule panel cleanly without crashing
        admin.SetOpen(true);
        gm.UI().BringPanelToFront("dev_panel");
        gm.RenderFrame();
        admin.SetOpen(false);
        std::cout << "[SmokeTest] Isolated AdminToolModule (F10) stats/skills up-down, lock/unlock, bulk mastery & UI verified\n";
    }
#endif

    std::cout << "[SmokeTest] PASS: All JSON specs (" << gm.Data().GetStringCount() << " strings, "
              << gm.Data().GetItemCount() << " items, "
              << gm.Data().GetMonsterCount() << " monsters, " << gm.Data().GetBossCount() << " boss, "
              << gm.Data().GetQuestCount() << " quests, " << gm.Data().GetMapCount() << " maps), "
              << gm.Resources().GetLoadedTextureCount() << " mapped PNG textures, 3 tilemaps, "
              << "8-direction system, economy, quest, and combat verified!\n";
    return 0;
}
