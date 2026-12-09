#include "dev/HeadlessRLEnvRunner.h"
#include "core/GameManager.h"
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

int HeadlessRLEnvRunner::Run(GameManager& gm) {
    using json = nlohmann::json;

    SetTraceLogLevel(LOG_NONE);
    if (!gm.InitForExternalRunner(true, false)) {
        gm.ShutdownExternalRunner();
        return 1;
    }

    gm.Save().SetAutoSaveEnabled(false);
    gm.Entities().SetHeadlessPlayerControlled(true);
    gm.SetScreen(GameScreen::Playing);

    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string arena = "mindscape";
    std::string playerMode = "heuristic";
    std::string rewardProfile = "ingame_fun";
    bool traceMode = false;
    float simDt = 1.0f / 30.0f;
    int frameSkip = 4;
    int maxSteps = 450;
    int currentStep = 0;
    int consecutiveIdleRepos = 0;
    int stepsSinceDealtDamage = 0;
    bool episodeActive = false;
    std::unordered_map<std::string, RLPolicyModel> inferModelCache;

    auto sendJson = [](const json& resp) {
        std::cout << resp.dump() << '\n' << std::flush;
    };

    auto buildStatePayload = [&](bool includeStepFields, float reward, bool terminated, bool truncated, const std::string& winner) -> json {
        json obsArr = json::array();
        json maskArr = json::array();
        const auto& p = gm.Entities().GetPlayer();
        int selfHp = 0;
        int selfMaxHp = 1;
        float dist = 0.0f;

        if (arena == "boss") {
            BossObservation bo = gm.Entities().ComputeBossObservation();
            for (float v : bo.features) obsArr.push_back(v);
            auto bm = gm.Entities().ComputeBossActionMask();
            for (bool b : bm) maskArr.push_back(b);
            const auto& boss = gm.Entities().GetBoss();
            selfHp = boss.hp;
            selfMaxHp = std::max(1, boss.maxHp);
            float dx = p.pos.x - boss.pos.x;
            float dy = p.pos.y - boss.pos.y;
            dist = std::sqrt(dx * dx + dy * dy);
        } else {
            MirrorSelfObservation mo = gm.Entities().ComputeMirrorObservation();
            for (float v : mo.features) obsArr.push_back(v);
            auto mm = gm.Entities().ComputeMirrorActionMask();
            for (bool b : mm) maskArr.push_back(b);
            const auto& ms = gm.Entities().GetMirrorSelf();
            selfHp = ms.hp;
            selfMaxHp = std::max(1, ms.maxHp);
            float dx = p.pos.x - ms.pos.x;
            float dy = p.pos.y - ms.pos.y;
            dist = std::sqrt(dx * dx + dy * dy);
        }

        MirrorSelfObservation pObs = gm.Entities().ComputePlayerObservation();
        json pObsArr = json::array();
        for (float v : pObs.features) pObsArr.push_back(v);
        auto pMask = gm.Entities().ComputePlayerActionMask();
        json pMaskArr = json::array();
        for (bool b : pMask) pMaskArr.push_back(b);

        json out = {
            {"ok", true},
            {"obs", obsArr},
            {"action_mask", maskArr},
            {"player_obs", pObsArr},
            {"player_action_mask", pMaskArr},
            {"info", {
                {"arena", arena},
                {"step", currentStep},
                {"self_hp", selfHp},
                {"self_max_hp", selfMaxHp},
                {"player_hp", p.hp},
                {"player_max_hp", std::max(1, p.maxHp)},
                {"dist", dist},
                {"winner", winner}
            }}
        };
        if (includeStepFields) {
            out["reward"] = reward;
            out["terminated"] = terminated;
            out["truncated"] = truncated;
        }
        return out;
    };

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        json req;
        try {
            req = json::parse(line);
        } catch (const std::exception& e) {
            sendJson({{"ok", false}, {"error", std::string("invalid_json: ") + e.what()}});
            continue;
        }

        std::string cmd = req.value("cmd", "");
        if (cmd == "ping") {
            sendJson({
                {"ok", true},
                {"protocol", "jangbaek_rl_v1"},
                {"arenas", {"mindscape", "boss"}},
                {"mirror_obs_dim", MirrorSelfObservation::kDim},
                {"mirror_action_dim", static_cast<int>(MirrorSelfActionId::Count)},
                {"boss_obs_dim", BossObservation::kDim},
                {"boss_action_dim", static_cast<int>(BossActionId::Count)}
            });
            continue;
        }

        if (cmd == "close" || cmd == "quit") {
            sendJson({{"ok", true}});
            break;
        }

        if (cmd == "register_skill") {
            if (!req.contains("skill") || !req["skill"].is_object()) {
                sendJson({{"ok", false}, {"error", "missing_skill_object"}});
                continue;
            }
            std::string regId;
            if (!gm.Data().RegisterTransientSkillFromJson(req["skill"], &regId)) {
                sendJson({{"ok", false}, {"error", "register_skill_failed"}});
                continue;
            }
            sendJson({{"ok", true}, {"skill_id", regId}});
            continue;
        }

        if (cmd == "infer") {
            std::string relPath = req.value("model_path", "");
            if (relPath.empty() || !req.contains("obs") || !req["obs"].is_array()) {
                sendJson({{"ok", false}, {"error", "missing_model_path_or_obs"}});
                continue;
            }
            auto it = inferModelCache.find(relPath);
            if (it == inferModelCache.end()) {
                namespace fs = std::filesystem;
                fs::path fullPath(relPath);
                if (fullPath.is_relative()) {
                    fullPath = fs::path(gm.GetBasePath()) / fullPath;
                }
                RLPolicyModel loaded;
                if (!loaded.LoadFromFile(fullPath.string())) {
                    sendJson({{"ok", false}, {"error", "model_load_failed: " + fullPath.string()}});
                    continue;
                }
                it = inferModelCache.emplace(relPath, std::move(loaded)).first;
            }
            const RLPolicyModel& mdl = it->second;
            std::vector<float> obsVec;
            obsVec.reserve(req["obs"].size());
            for (const auto& v : req["obs"]) obsVec.push_back(v.get<float>());

            std::unique_ptr<bool[]> maskBuf;
            bool* maskPtr = nullptr;
            int maskDim = mdl.ActionDim();
            if (req.contains("action_mask") && req["action_mask"].is_array() && !req["action_mask"].empty()) {
                maskDim = static_cast<int>(req["action_mask"].size());
                maskBuf = std::make_unique<bool[]>(static_cast<size_t>(maskDim));
                for (int i = 0; i < maskDim; ++i) {
                    maskBuf[i] = req["action_mask"][static_cast<size_t>(i)].get<bool>();
                }
                maskPtr = maskBuf.get();
            }

            float temp = req.value("temperature", 0.0f);
            std::vector<float> logits = mdl.ForwardLogits(obsVec.data(), static_cast<int>(obsVec.size()));
            int act = mdl.SelectAction(obsVec.data(), static_cast<int>(obsVec.size()), maskPtr, maskDim, temp);

            json logitsArr = json::array();
            for (float lv : logits) logitsArr.push_back(lv);
            const auto& meta = mdl.Metadata();
            sendJson({
                {"ok", true},
                {"obs_dim", mdl.ObsDim()},
                {"action_dim", mdl.ActionDim()},
                {"logits", logitsArr},
                {"action", act},
                {"metadata", {
                    {"model_id", meta.modelId},
                    {"arena", meta.arena},
                    {"training_episodes", meta.trainingEpisodes},
                    {"elo_rating", meta.eloRating},
                    {"win_rate_pct", meta.winRatePct}
                }}
            });
            continue;
        }

        if (cmd == "reset") {
            arena = req.value("arena", "mindscape");
            playerMode = req.value("player_mode", "heuristic");
            rewardProfile = req.value("reward_profile", "ingame_fun");
            traceMode = req.value("trace", false);
            simDt = std::clamp(req.value("dt", 1.0f / 30.0f), 0.005f, 0.1f);
            frameSkip = std::clamp(req.value("frame_skip", 4), 1, 30);
            maxSteps = std::clamp(req.value("max_steps", 450), 1, 10000);
            int stage = std::max(1, req.value("stage", 1));
            int playerLevel = std::clamp(req.value("player_level", 5), 1, 30);
            bool banPlayerDosul = req.value("ban_player_dosul", false);
            unsigned int seed = req.value("seed", 42u);
            SetRandomSeed(seed);

            std::vector<std::string> skills;
            if (req.contains("skills") && req["skills"].is_array()) {
                for (const auto& s : req["skills"]) {
                    if (s.is_string() && !s.get<std::string>().empty()) {
                        skills.push_back(s.get<std::string>());
                    }
                }
            }
            if (skills.empty()) {
                skills = {"whirlwind_slash", "ember_bolt", "aegis_heal"};
            }

            bool ok = false;
            if (arena == "boss") {
                gm.Entities().SetExternalRLStepControl(false, true);
                ok = gm.Entities().ResetBossRLArena(playerLevel, skills);
            } else {
                arena = "mindscape";
                gm.Entities().SetExternalRLStepControl(true, false);
                ok = gm.Entities().ResetMindscapeRLArena(stage, playerLevel, skills, banPlayerDosul);
            }
            if (!ok) {
                sendJson({{"ok", false}, {"error", "arena_reset_failed"}});
                continue;
            }
            currentStep = 0;
            consecutiveIdleRepos = 0;
            stepsSinceDealtDamage = 0;
            episodeActive = true;
            json resetResp = buildStatePayload(false, 0.0f, false, false, "none");
            if (traceMode) {
                int mw = gm.Map().GetWidth();
                int mh = gm.Map().GetHeight();
                json rows = json::array();
                for (int ty = 0; ty < mh; ++ty) {
                    json row = json::array();
                    for (int tx = 0; tx < mw; ++tx) {
                        row.push_back(gm.Map().IsTileWalkable(tx, ty) ? 0 : 1);
                    }
                    rows.push_back(std::move(row));
                }
                resetResp["arena_grid"] = {
                    {"w", mw},
                    {"h", mh},
                    {"tile_size", gm.Map().GetTileSize()},
                    {"solid", rows}
                };
            }
            sendJson(resetResp);
            continue;
        }

        if (cmd == "step") {
            if (!episodeActive) {
                sendJson({{"ok", false}, {"error", "call_reset_first"}});
                continue;
            }

            int rawAct = req.value("action", 0);
            bool hasExtPlayerAct = req.contains("player_action") && req["player_action"].is_number_integer();
            int rawPlayerAct = hasExtPlayerAct ? req["player_action"].get<int>() : -1;

            const auto& pBefore = gm.Entities().GetPlayer();
            float prevPlayerHpRatio = static_cast<float>(pBefore.hp) / static_cast<float>(std::max(1, pBefore.maxHp));
            float prevSelfHpRatio = 0.0f;
            float prevSelfShieldRatio = 0.0f;
            float prevDist = 0.0f;
            bool prevThreatImminent = false;
            bool prevBossEnraged = false;
            if (arena == "boss") {
                const auto& b = gm.Entities().GetBoss();
                prevSelfHpRatio = static_cast<float>(b.hp) / static_cast<float>(std::max(1, b.maxHp));
                prevBossEnraged = b.enraged;
                BossObservation prevBo = gm.Entities().ComputeBossObservation();
                prevDist = prevBo.features[2] * 360.0f;
                prevThreatImminent = (prevBo.features[16] > 0.55f && prevBo.features[17] > 0.5f) || (prevBo.features[19] > 0.5f);
            } else {
                const auto& ms = gm.Entities().GetMirrorSelf();
                prevSelfHpRatio = static_cast<float>(ms.hp) / static_cast<float>(std::max(1, ms.maxHp));
                prevSelfShieldRatio = static_cast<float>(ms.status.shieldHp) / static_cast<float>(std::max(1, ms.maxHp));
                MirrorSelfObservation prevMo = gm.Entities().ComputeMirrorObservation();
                prevDist = prevMo.features[7] * 320.0f;
                prevThreatImminent = (prevMo.features[20] > 0.50f && prevMo.features[21] > 0.5f) ||
                    (prevMo.features[25] > 0.5f);
            }

            // Issue agent atomic action at the start of the frame_skip window
            bool agentDashed = false;
            bool agentPassiveOrRetreat = false;
            bool agentUsedMelee = false;
            bool agentUsedMeleeSkill = false;
            bool agentUsedDefSkill = false;
            int executedAgentAct = 0;

            if (arena == "boss") {
                int clamped = std::clamp(rawAct, 0, static_cast<int>(BossActionId::Count) - 1);
                BossActionId bAct = static_cast<BossActionId>(clamped);
                executedAgentAct = clamped;
                agentDashed = (bAct == BossActionId::ChargeDash);
                agentPassiveOrRetreat = (bAct == BossActionId::IdleReposition);
                if (bAct == BossActionId::IdleReposition) ++consecutiveIdleRepos;
                else consecutiveIdleRepos = 0;
                const BossSpec* bSpec = gm.Data().GetBossSpec(gm.Entities().GetBoss().specId);
                if (bSpec && gm.Entities().GetBoss().alive) {
                    gm.Entities().GetBoss().lastAction = bAct;
                    if (!gm.Entities().ExecuteBossAtomicAction(bAct, *bSpec, nullptr, simDt)) {
                        executedAgentAct = static_cast<int>(BossActionId::ChaseAStar);
                        gm.Entities().GetBoss().lastAction = BossActionId::ChaseAStar;
                        gm.Entities().ExecuteBossAtomicAction(BossActionId::ChaseAStar, *bSpec, nullptr, simDt);
                    }
                }
            } else {
                int clamped = std::clamp(rawAct, 0, static_cast<int>(MirrorSelfActionId::Count) - 1);
                MirrorSelfActionId mAct = static_cast<MirrorSelfActionId>(clamped);
                executedAgentAct = clamped;
                agentDashed = (mAct == MirrorSelfActionId::DashEvade);
                agentPassiveOrRetreat = (mAct == MirrorSelfActionId::RetreatKite || mAct == MirrorSelfActionId::IdleStrafe);
                agentUsedMelee = (mAct == MirrorSelfActionId::MeleeSlash);
                if (mAct == MirrorSelfActionId::CastSkill0 || mAct == MirrorSelfActionId::CastSkill1 || mAct == MirrorSelfActionId::CastSkill2) {
                    size_t si = static_cast<size_t>(clamped - static_cast<int>(MirrorSelfActionId::CastSkill0));
                    const auto& msRef = gm.Entities().GetMirrorSelf();
                    if (si < msRef.equippedSkillIds.size()) {
                        if (const SkillSpec* sk = gm.Data().GetSkillSpec(msRef.equippedSkillIds[si])) {
                            bool hasRanged = false, hasDef = false, hasMeleeDmg = false;
                            for (const auto& ef : sk->effects) {
                                if (ef.type == "spawn_projectile" || ef.type == "spawn_zone" || ef.type == "dash_impulse") hasRanged = true;
                                if (ef.type == "heal" || ef.type == "shield" || ef.type == "buff_stat" || ef.type == "restore_resource") hasDef = true;
                                if (ef.type == "damage_aoe" || ef.type == "damage_target") hasMeleeDmg = true;
                            }
                            agentUsedDefSkill = hasDef && !hasMeleeDmg && !hasRanged;
                            agentUsedMeleeSkill = hasMeleeDmg && !hasRanged && !hasDef;
                        }
                    }
                }
                if (gm.Entities().GetMirrorSelf().alive) {
                    gm.Entities().GetMirrorSelfMutable().lastAction = mAct;
                    if (!gm.Entities().ExecuteMirrorAtomicAction(mAct, simDt)) {
                        executedAgentAct = static_cast<int>(MirrorSelfActionId::ChaseMelee);
                        gm.Entities().GetMirrorSelfMutable().lastAction = MirrorSelfActionId::ChaseMelee;
                        gm.Entities().ExecuteMirrorAtomicAction(MirrorSelfActionId::ChaseMelee, simDt);
                    }
                }
            }

            // Issue player-side atomic action (external for Self-Play, or rush/kite heuristic opponent)
            MirrorSelfActionId pAct = MirrorSelfActionId::IdleStrafe;
            if (hasExtPlayerAct || playerMode == "external") {
                int clampedP = std::clamp(hasExtPlayerAct ? rawPlayerAct : 0, 0, static_cast<int>(MirrorSelfActionId::Count) - 1);
                pAct = static_cast<MirrorSelfActionId>(clampedP);
            } else {
                pAct = gm.Entities().StepPlayerHeuristicDecision(playerMode);
            }

            bool playerLoco = (pAct == MirrorSelfActionId::ChaseMelee ||
                               pAct == MirrorSelfActionId::IdleStrafe ||
                               pAct == MirrorSelfActionId::RetreatKite);
            if (!gm.Entities().ExecutePlayerAtomicAction(pAct, simDt)) {
                pAct = MirrorSelfActionId::ChaseMelee;
                playerLoco = true;
                gm.Entities().ExecutePlayerAtomicAction(pAct, simDt);
            }

            bool terminated = false;
            for (int f = 0; f < frameSkip; ++f) {
                if (f > 0 && playerLoco && gm.Entities().GetPlayer().hp > 0) {
                    gm.Entities().ExecutePlayerAtomicAction(pAct, simDt);
                }
                gm.StepHeadlessSimulation(simDt);
                bool playerDead = (gm.Entities().GetPlayer().hp <= 0);
                bool agentDead = (arena == "boss")
                    ? !gm.Entities().GetBoss().alive
                    : !gm.Entities().GetMirrorSelf().alive;
                if (playerDead || agentDead) {
                    terminated = true;
                    break;
                }
            }

            ++currentStep;
            const auto& pAfter = gm.Entities().GetPlayer();
            float curPlayerHpRatio = static_cast<float>(pAfter.hp) / static_cast<float>(std::max(1, pAfter.maxHp));
            float curSelfHpRatio = 0.0f;
            bool agentAlive = false;
            bool curBossEnraged = false;
            if (arena == "boss") {
                const auto& b = gm.Entities().GetBoss();
                curSelfHpRatio = static_cast<float>(b.hp) / static_cast<float>(std::max(1, b.maxHp));
                agentAlive = b.alive;
                curBossEnraged = b.enraged;
            } else {
                const auto& ms = gm.Entities().GetMirrorSelf();
                curSelfHpRatio = static_cast<float>(ms.hp) / static_cast<float>(std::max(1, ms.maxHp));
                agentAlive = ms.alive;
            }

            bool truncated = (!terminated && currentStep >= maxSteps);
            float dmgDealtRatio = std::max(0.0f, prevPlayerHpRatio - curPlayerHpRatio);
            float dmgTakenRatio = std::max(0.0f, prevSelfHpRatio - curSelfHpRatio);
            float healGainRatio = std::max(0.0f, curSelfHpRatio - prevSelfHpRatio);

            float curDist = 0.0f;
            bool curInDangerZone = false;
            float curProjProx = 0.0f;
            float wallN = 1.0f, wallS = 1.0f, wallW = 1.0f, wallE = 1.0f;
            if (arena == "boss") {
                BossObservation curBo = gm.Entities().ComputeBossObservation();
                curDist = curBo.features[2] * 360.0f;
                curProjProx = curBo.features[16];
                curInDangerZone = (curBo.features[19] > 0.5f);
                wallN = curBo.features[20]; wallS = curBo.features[21];
                wallW = curBo.features[22]; wallE = curBo.features[23];
            } else {
                MirrorSelfObservation curMo = gm.Entities().ComputeMirrorObservation();
                curDist = curMo.features[7] * 320.0f;
                curProjProx = curMo.features[20];
                curInDangerZone = (curMo.features[25] > 0.5f);
                wallN = curMo.features[26]; wallS = curMo.features[27];
                wallW = curMo.features[28]; wallE = curMo.features[29];
            }
            float minWallClearance = std::min({wallN, wallS, wallW, wallE});

            if (dmgDealtRatio > 0.001f) stepsSinceDealtDamage = 0;
            else ++stepsSinceDealtDamage;

            float reward = 0.0f;
            float shapingBonus = 0.0f;
            const bool isBalanceQA = (rewardProfile == "balance_qa");
            if (isBalanceQA) {
                // Track A (Balance QA): Strictly unbiased pure outcome + HP exchange (exposes true spec imbalances)
                reward = dmgDealtRatio * 2.5f - dmgTakenRatio * 2.5f - 0.004f;
            } else {
                // Track B (In-Game Fun): Active engagement, anti-stall decay, distance discipline, clutch heals, boss presence
                reward = dmgDealtRatio * 4.0f - dmgTakenRatio * 2.2f - 0.008f;

                // 0. Bounded no-damage stagnation penalty (kept well below -10 loss anchor to prevent suicide exploit)
                if (stepsSinceDealtDamage >= 12) {
                    shapingBonus -= 0.012f;
                }
                // 1. Out-of-range whiff penalties (immediate credit assignment for distance awareness)
                if (agentUsedMelee && prevDist > 64.0f && dmgDealtRatio <= 0.0001f) {
                    shapingBonus -= 0.08f;
                }
                if (agentUsedMeleeSkill && prevDist > 92.0f && dmgDealtRatio <= 0.0001f) {
                    shapingBonus -= 0.12f;
                }
                // 2. Smart recovery shaping (reward clutch low-HP heal, penalize wasting heal/shield at full HP)
                if (healGainRatio > 0.001f) {
                    if (prevSelfHpRatio < 0.65f) shapingBonus += 1.0f * healGainRatio;
                    else if (prevSelfHpRatio >= 0.85f) shapingBonus -= 0.08f;
                }
                if (agentUsedDefSkill && prevSelfHpRatio > 0.88f && prevSelfShieldRatio > 0.05f) {
                    shapingBonus -= 0.08f;
                }
                // 3. Clean projectile/telegraph dodge bonus & danger zone penalty
                if (agentDashed && prevThreatImminent && dmgTakenRatio <= 0.0001f) {
                    shapingBonus += 0.20f;
                }
                if (curInDangerZone) {
                    shapingBonus -= 0.045f;
                }
                // 4. Engagement discipline: reward closing gap; discourage far-range stalling without overpowering win/loss
                if (prevDist > 75.0f && curDist < prevDist - 2.0f) {
                    shapingBonus += 0.030f;
                }
                if (agentPassiveOrRetreat && curDist > 105.0f) {
                    shapingBonus -= 0.028f;
                }
                if (minWallClearance < 0.14f && agentPassiveOrRetreat) {
                    shapingBonus -= 0.020f;
                }
                // 5. Boss presence shaping: Phase 2 Enrage activation, Melee/Charge hits, anti-IdleReposition spam
                if (arena == "boss") {
                    if (!prevBossEnraged && curBossEnraged) {
                        shapingBonus += 1.25f;
                    }
                    if ((executedAgentAct == static_cast<int>(BossActionId::MeleeSlam) ||
                         executedAgentAct == static_cast<int>(BossActionId::ChargeDash)) && dmgDealtRatio > 0.01f) {
                        shapingBonus += 0.40f;
                    }
                    if (consecutiveIdleRepos >= 3) {
                        shapingBonus -= 0.045f;
                    }
                }
                reward += shapingBonus;
            }

            std::string winner = "none";

            if (terminated) {
                episodeActive = false;
                if (pAfter.hp <= 0 && !agentAlive) {
                    winner = "draw";
                } else if (pAfter.hp <= 0) {
                    winner = "agent";
                    reward += isBalanceQA ? 10.0f : (10.0f + 2.0f * curSelfHpRatio);
                } else {
                    winner = "player";
                    reward -= 10.0f;
                }
            } else if (truncated) {
                episodeActive = false;
                reward += (isBalanceQA ? 3.0f : 2.5f) * (curSelfHpRatio - curPlayerHpRatio) - (isBalanceQA ? 0.0f : 1.5f);
                if (curSelfHpRatio > curPlayerHpRatio + 0.02f) winner = "agent";
                else if (curPlayerHpRatio > curSelfHpRatio + 0.02f) winner = "player";
                else winner = "draw";
            }

            json stepResp = buildStatePayload(true, reward, terminated, truncated, winner);
            if (traceMode) {
                json agentObj;
                if (arena == "boss") {
                    const auto& b = gm.Entities().GetBoss();
                    agentObj = {
                        {"x", b.pos.x}, {"y", b.pos.y}, {"hp", b.hp}, {"max_hp", b.maxHp},
                        {"mp", 0}, {"en", 0}, {"shield", 0}, {"enraged", b.enraged},
                        {"action", executedAgentAct}
                    };
                } else {
                    const auto& ms = gm.Entities().GetMirrorSelf();
                    agentObj = {
                        {"x", ms.pos.x}, {"y", ms.pos.y}, {"hp", ms.hp}, {"max_hp", ms.maxHp},
                        {"mp", static_cast<int>(ms.mp)}, {"en", static_cast<int>(ms.energy)},
                        {"shield", ms.status.shieldHp}, {"enraged", false},
                        {"action", executedAgentAct}
                    };
                }
                json projs = json::array();
                for (const auto& pr : gm.Combat().GetProjectiles()) {
                    if (pr.lifetime <= 0.0f) continue;
                    projs.push_back({{"x", pr.pos.x}, {"y", pr.pos.y}, {"vx", pr.vel.x}, {"vy", pr.vel.y}, {"fp", pr.fromPlayer}});
                }
                json zones = json::array();
                for (const auto& tz : gm.Combat().GetTelegraphs()) {
                    if (tz.triggered) continue;
                    zones.push_back({{"x", tz.pos.x}, {"y", tz.pos.y}, {"r", tz.radius},
                                     {"prog", std::clamp(tz.timer / std::max(0.1f, tz.duration), 0.0f, 1.0f)},
                                     {"fp", tz.fromPlayer}});
                }
                json minions = json::array();
                for (const auto& mon : gm.Entities().GetMonsters()) {
                    if (!mon.alive) continue;
                    minions.push_back({{"x", mon.pos.x}, {"y", mon.pos.y}, {"hp", mon.hp}});
                }
                stepResp["trace"] = {
                    {"agent", agentObj},
                    {"player", {
                        {"x", pAfter.pos.x}, {"y", pAfter.pos.y},
                        {"hp", pAfter.hp}, {"max_hp", pAfter.maxHp},
                        {"action", static_cast<int>(pAct)}
                    }},
                    {"projectiles", projs},
                    {"telegraphs", zones},
                    {"minions", minions},
                    {"walls", {wallN, wallS, wallW, wallE}},
                    {"proj_prox", curProjProx},
                    {"in_zone", curInDangerZone},
                    {"shaping", shapingBonus}
                };
            }
            sendJson(stepResp);
            continue;
        }

        sendJson({{"ok", false}, {"error", "unknown_cmd"}});
    }

    gm.ShutdownExternalRunner();
    return 0;
}
