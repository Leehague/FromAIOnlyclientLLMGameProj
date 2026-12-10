#include "managers/DataManager.h"
#include "core/GameManager.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>

using json = nlohmann::json;

static ItemType ParseItemType(const std::string& s) {
    if (s == "weapon") return ItemType::Weapon;
    if (s == "armor") return ItemType::Armor;
    if (s == "quest") return ItemType::Quest;
    return ItemType::Consumable;
}

static SkillCostType ParseSkillCostType(const std::string& s) {
    if (s == "mp") return SkillCostType::Mp;
    if (s == "energy") return SkillCostType::Energy;
    if (s == "hp") return SkillCostType::Hp;
    if (s == "cast") return SkillCostType::Cast;
    return SkillCostType::None;
}

bool DataManager::ReadFileText(const std::string& relPath, std::string& outText) {
    if (!GameManager::Get().Vfs().ReadText(relPath, outText)) {
        std::cerr << "[DataManager] Cannot read resource: " << relPath << "\n";
        return false;
    }
    m_combinedJsonText += outText;
    m_combinedJsonText.push_back('\n');
    return true;
}

static Color ParseColorRGBA(const json& obj, const char* key, Color fallback) {
    if (!obj.contains(key) || !obj[key].is_array() || obj[key].size() < 3) {
        return fallback;
    }
    const auto& arr = obj[key];
    unsigned char r = static_cast<unsigned char>(arr[0].get<int>());
    unsigned char g = static_cast<unsigned char>(arr[1].get<int>());
    unsigned char b = static_cast<unsigned char>(arr[2].get<int>());
    unsigned char a = arr.size() >= 4 ? static_cast<unsigned char>(arr[3].get<int>()) : 255;
    return Color{r, g, b, a};
}

bool DataManager::Init() {
    m_combinedJsonText.clear();
    return LoadStrings() &&
           LoadUILayout() &&
           LoadTiles() &&
           LoadPlayer() &&
           LoadItems() &&
           LoadMonsters() &&
           LoadBosses() &&
           LoadNpcs() &&
           LoadQuests() &&
           LoadMaps() &&
           LoadSkills() &&
           LoadDosulChants() &&
           LoadWeaponSockets() &&
           LoadAudioConfig();
}

void DataManager::Shutdown() {
    m_strings.clear();
    m_fontCandidates.clear();
    m_fontExtraGlyphs.clear();
    m_uiLayout = UILayoutSpec{};
    m_weaponSocketSheets.clear();
    m_tileMap.clear();
    m_items.clear();
    m_itemMap.clear();
    m_monsterMap.clear();
    m_bossMap.clear();
    m_npcs.clear();
    m_npcMap.clear();
    m_quests.clear();
    m_questMap.clear();
    m_mapMap.clear();
    m_mapOrder.clear();
    m_skillConfig = SkillSystemConfig{};
    m_skills.clear();
    m_skillMap.clear();
    m_audioConfig = AudioConfigSpec{};
    m_audioTrackMap.clear();
    m_dosulChants.clear();
    m_dosulChantMap.clear();
    m_combinedJsonText.clear();
}

bool DataManager::LoadStrings() {
    std::string text;
    if (!ReadFileText("data/strings.json", text)) return false;
    try {
        json root = json::parse(text);
        m_strings.clear();
        m_fontCandidates.clear();
        m_dosulFontCandidates.clear();

        if (root.contains("font")) {
            const auto& f = root.at("font");
            m_fontSize = f.value("size", 28);
            m_dosulFontSize = f.value("dosul_size", 48);
            m_fontExtraGlyphs = f.value("extra_glyphs", "");
            if (f.contains("candidates")) {
                for (const auto& c : f.at("candidates")) {
                    m_fontCandidates.push_back(c.get<std::string>());
                }
            }
            if (f.contains("dosul_candidates")) {
                for (const auto& c : f.at("dosul_candidates")) {
                    m_dosulFontCandidates.push_back(c.get<std::string>());
                }
            }
        }
        if (root.contains("strings")) {
            for (auto it = root.at("strings").begin(); it != root.at("strings").end(); ++it) {
                m_strings[it.key()] = it.value().get<std::string>();
            }
        }
        return !m_strings.empty();
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing strings.json: " << e.what() << "\n";
        return false;
    }
}

const std::string& DataManager::GetText(const std::string& key) const {
    auto it = m_strings.find(key);
    if (it != m_strings.end()) {
        return it->second;
    }
    return key;
}

std::string DataManager::FormatText(const std::string& key, const std::vector<std::string>& args) const {
    std::string result = GetText(key);
    for (size_t i = 0; i < args.size(); ++i) {
        std::string token = "{" + std::to_string(i) + "}";
        size_t pos = 0;
        while ((pos = result.find(token, pos)) != std::string::npos) {
            result.replace(pos, token.size(), args[i]);
            pos += args[i].size();
        }
    }
    return result;
}

const std::string& DataManager::GetDirectionName(Direction8 dir) const {
    return GetText(Direction8Key(dir));
}

bool DataManager::LoadUILayout() {
    std::string text;
    if (!ReadFileText("data/ui_layout.json", text)) return false;
    try {
        json root = json::parse(text);
        m_uiLayout = UILayoutSpec{};
        m_uiLayout.refWidth = root.value("reference_width", 1280);
        m_uiLayout.refHeight = root.value("reference_height", 720);

        if (root.contains("lobby")) {
            const auto& lob = root.at("lobby");
            m_uiLayout.lobby.bgTopColor = ParseColorRGBA(lob, "bg_top_color", Color{18, 22, 34, 255});
            m_uiLayout.lobby.bgBottomColor = ParseColorRGBA(lob, "bg_bottom_color", Color{38, 20, 26, 255});
            if (lob.contains("elements")) {
                for (const auto& e : lob.at("elements")) {
                    LobbyElementSpec es;
                    es.id = e.value("id", "");
                    es.label = e.value("label", es.id);
                    es.type = e.value("type", "text");
                    es.action = e.value("action", "");
                    es.visible = e.value("visible", true);
                    es.x = e.value("x", 0.0f);
                    es.y = e.value("y", 0.0f);
                    es.width = e.value("width", 100.0f);
                    es.height = e.value("height", 40.0f);
                    es.artId = e.value("art_id", 0);
                    es.frameW = e.value("frame_w", 0);
                    es.frameH = e.value("frame_h", 0);
                    es.textKey = e.value("text_key", "");
                    es.text = e.value("text", "");
                    if (e.contains("text_keys")) {
                        for (const auto& tk : e.at("text_keys")) {
                            es.textKeys.push_back(tk.get<std::string>());
                        }
                    }
                    es.fontSize = e.value("font_size", 18.0f);
                    es.align = e.value("align", "center");
                    es.color = ParseColorRGBA(e, "color", WHITE);
                    es.bgColor = ParseColorRGBA(e, "bg_color", Color{15, 18, 28, 210});
                    es.hoverColor = ParseColorRGBA(e, "hover_color", Color{185, 65, 55, 255});
                    es.borderColor = ParseColorRGBA(e, "border_color", Color{160, 140, 95, 200});
                    m_uiLayout.lobby.elements.push_back(std::move(es));
                }
            }
        }

        if (root.contains("hud") && root.at("hud").contains("widgets")) {
            for (const auto& w : root.at("hud").at("widgets")) {
                HudWidgetSpec ws;
                ws.id = w.value("id", "");
                ws.label = w.value("label", ws.id);
                ws.group = w.value("group", "hud");
                ws.visible = w.value("visible", true);
                ws.x = w.value("x", 0.0f);
                ws.y = w.value("y", 0.0f);
                ws.width = w.value("width", 200.0f);
                ws.height = w.value("height", 100.0f);
                ws.bgColor = ParseColorRGBA(w, "bg_color", Color{14, 16, 24, 215});
                ws.borderColor = ParseColorRGBA(w, "border_color", Color{130, 118, 92, 220});
                ws.accentColor = ParseColorRGBA(w, "accent_color", GOLD);
                ws.cellSize = w.value("cell_size", 5.0f);
                m_uiLayout.hudWidgetIndex[ws.id] = m_uiLayout.hudWidgets.size();
                m_uiLayout.hudWidgets.push_back(std::move(ws));
            }
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing ui_layout.json: " << e.what() << "\n";
        return false;
    }
}

const HudWidgetSpec* DataManager::GetHudWidget(const std::string& id) const {
    auto it = m_uiLayout.hudWidgetIndex.find(id);
    if (it != m_uiLayout.hudWidgetIndex.end()) {
        return &m_uiLayout.hudWidgets[it->second];
    }
    return nullptr;
}

bool DataManager::LoadTiles() {
    std::string text;
    if (!ReadFileText("data/tiles.json", text)) return false;
    try {
        json root = json::parse(text);
        m_tileSize = root.value("tile_size", 32);
        for (const auto& t : root.at("tiles")) {
            TileSpec spec;
            spec.id = t.at("id").get<int>();
            spec.key = t.value("key", "");
            spec.name = t.value("name", "");
            spec.artId = t.at("art_id").get<int>();
            spec.walkable = t.value("walkable", true);
            spec.special = t.value("special", "none");
            spec.conceptDesc = t.value("concept", "");
            m_tileMap[spec.id] = spec;
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing tiles.json: " << e.what() << "\n";
        return false;
    }
}

bool DataManager::LoadPlayer() {
    std::string text;
    if (!ReadFileText("data/player.json", text)) return false;
    try {
        json r = json::parse(text);
        m_playerSpec.name = r.value("name", "Hero");
        m_playerSpec.startMap = r.value("start_map", "town");
        auto st = r.at("start_tile");
        m_playerSpec.startTileX = st[0].get<int>();
        m_playerSpec.startTileY = st[1].get<int>();
        m_playerSpec.startLevel = r.value("start_level", 1);
        m_playerSpec.maxLevel = r.value("max_level", 10);
        m_playerSpec.baseMaxHp = r.value("base_max_hp", 120);
        m_playerSpec.baseMaxMp = r.value("base_max_mp", 100);
        m_playerSpec.baseMaxEnergy = r.value("base_max_energy", 100);
        m_playerSpec.baseAtk = r.value("base_atk", 16);
        m_playerSpec.baseDef = r.value("base_def", 4);
        m_playerSpec.hpPerLevel = r.value("hp_per_level", 25);
        m_playerSpec.mpPerLevel = r.value("mp_per_level", 15);
        m_playerSpec.energyPerLevel = r.value("energy_per_level", 10);
        m_playerSpec.mpRegenPerSec = r.value("mp_regen_per_sec", 5.5f);
        m_playerSpec.energyRegenPerSec = r.value("energy_regen_per_sec", 18.0f);
        m_playerSpec.atkPerLevel = r.value("atk_per_level", 4);
        m_playerSpec.defPerLevel = r.value("def_per_level", 2);
        m_playerSpec.baseStr = r.value("base_str", 5);
        m_playerSpec.baseAgi = r.value("base_agi", 5);
        m_playerSpec.baseInt = r.value("base_int", 5);
        m_playerSpec.baseLuk = r.value("base_luk", 5);
        m_playerSpec.baseDoryeok = r.value("base_doryeok", 0);
        m_playerSpec.doryeokEnergyPerPoint = r.value("doryeok_energy_per_point", 15);
        m_playerSpec.doryeokDosulPowerPctPerPoint = r.value("doryeok_dosul_power_pct_per_point", 8.0f);
        m_playerSpec.startStatPoints = r.value("start_stat_points", 3);
        m_playerSpec.statPointsPerLevel = r.value("stat_points_per_level", 5);
        m_playerSpec.moveSpeed = r.value("move_speed", 145.0f);
        m_playerSpec.dashSpeed = r.value("dash_speed", 390.0f);
        m_playerSpec.dashDuration = r.value("dash_duration", 0.22f);
        m_playerSpec.dashCooldown = r.value("dash_cooldown", 1.6f);
        m_playerSpec.attackRange = r.value("attack_range", 46.0f);
        m_playerSpec.attackCooldown = r.value("attack_cooldown", 0.34f);
        m_playerSpec.attackDuration = r.value("attack_duration", 0.26f);
        m_playerSpec.skillName = r.value("skill_name", "");
        m_playerSpec.skillRadius = r.value("skill_radius", 72.0f);
        m_playerSpec.skillMultiplier = r.value("skill_multiplier", 1.85f);
        m_playerSpec.skillCooldown = r.value("skill_cooldown", 3.8f);
        m_playerSpec.startGold = r.value("start_gold", 60);

        m_playerSpec.startItems.clear();
        if (r.contains("start_items")) {
            for (const auto& entry : r.at("start_items")) {
                StartItemEntry se;
                se.itemId = entry.at("item_id").get<std::string>();
                se.count = entry.value("count", 1);
                m_playerSpec.startItems.push_back(se);
            }
        }
        const auto& a = r.at("animation");
        m_playerSpec.anim.idleArtId = a.value("idle_art_id", 101);
        m_playerSpec.anim.walkArtId = a.value("walk_art_id", 102);
        m_playerSpec.anim.attackArtId = a.value("attack_art_id", 103);
        m_playerSpec.anim.attackKiArtId = a.value("attack_ki_art_id", 105);
        m_playerSpec.anim.attackDrawArtId = a.value("attack_draw_art_id", 106);
        m_playerSpec.anim.rollArtId = a.value("roll_art_id", 104);
        m_playerSpec.anim.dosulArtId = a.value("dosul_art_id", 107);
        m_playerSpec.anim.meditateArtId = a.value("meditate_art_id", 108);
        m_playerSpec.anim.meditateBreakthroughArtId = a.value("meditate_breakthrough_art_id", 109);
        m_playerSpec.anim.meditateGeukseongArtId = a.value("meditate_geukseong_art_id", 110);
        m_playerSpec.anim.frameWidth = a.value("frame_width", 48);
        m_playerSpec.anim.frameHeight = a.value("frame_height", 48);
        m_playerSpec.anim.renderWidth = a.value("render_width", static_cast<float>(m_playerSpec.anim.frameWidth));
        m_playerSpec.anim.renderHeight = a.value("render_height", static_cast<float>(m_playerSpec.anim.frameHeight));
        m_playerSpec.anim.framesPerRow = a.value("frames_per_row", 4);
        m_playerSpec.anim.directions = a.value("directions", 8);
        m_playerSpec.anim.idleFps = a.value("idle_fps", 4.5f);
        m_playerSpec.anim.walkFps = a.value("walk_fps", 10.0f);
        m_playerSpec.anim.attackFps = a.value("attack_fps", 15.0f);
        m_playerSpec.anim.rollFps = a.value("roll_fps", 13.5f);
        m_playerSpec.anim.dosulFps = a.value("dosul_fps", 10.5f);
        m_playerSpec.anim.dosulDuration = a.value("dosul_duration", 0.38f);
        m_playerSpec.anim.meditateFps = a.value("meditate_fps", 5.0f);
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing player.json: " << e.what() << "\n";
        return false;
    }
}

bool DataManager::LoadItems() {
    std::string text;
    if (!ReadFileText("data/items.json", text)) return false;
    try {
        json root = json::parse(text);
        m_items.clear();
        m_itemMap.clear();
        for (const auto& it : root.at("items")) {
            ItemSpec spec;
            spec.id = it.at("id").get<std::string>();
            spec.name = it.value("name", spec.id);
            spec.type = ParseItemType(it.value("type", "consumable"));
            spec.price = it.value("price", 0);
            spec.healHp = it.value("heal_hp", 0);
            spec.atkBonus = it.value("atk_bonus", 0);
            spec.defBonus = it.value("def_bonus", 0);
            spec.hpBonus = it.value("hp_bonus", 0);
            spec.passiveRelic = it.value("passive_relic", false);
            if (it.contains("bonus_stats") && it.at("bonus_stats").is_object()) {
                for (auto sit = it.at("bonus_stats").begin(); sit != it.at("bonus_stats").end(); ++sit) {
                    spec.bonusStats[sit.key()] = sit.value().get<float>();
                }
            }
            spec.artId = it.value("art_id", 501);
            spec.useSkillId = it.value("use_skill_id", "");
            spec.description = it.value("description", "");
            if (it.contains("visual") && it.at("visual").is_object()) {
                const auto& v = it.at("visual");
                if (v.contains("robe_color") || v.contains("sash_color")) {
                    spec.visual.hasPaletteSwap = true;
                    spec.visual.robeMid = ParseColorRGBA(v, "robe_color", spec.visual.robeMid);
                    auto scaleCol = [](Color c, float factor) -> Color {
                        auto ch = [factor](unsigned char x) -> unsigned char {
                            return static_cast<unsigned char>(std::clamp(static_cast<int>(std::round(x * factor)), 0, 255));
                        };
                        return Color{ch(c.r), ch(c.g), ch(c.b), 255};
                    };
                    Color autoHi = Color{
                        static_cast<unsigned char>(std::min(255, static_cast<int>(spec.visual.robeMid.r) + 38)),
                        static_cast<unsigned char>(std::min(255, static_cast<int>(spec.visual.robeMid.g) + 40)),
                        static_cast<unsigned char>(std::min(255, static_cast<int>(spec.visual.robeMid.b) + 42)),
                        255
                    };
                    Color autoDark = scaleCol(spec.visual.robeMid, 0.65f);
                    spec.visual.robeHi = ParseColorRGBA(v, "robe_hi_color", autoHi);
                    spec.visual.robeDark = ParseColorRGBA(v, "robe_dark_color", autoDark);
                    spec.visual.sashColor = ParseColorRGBA(v, "sash_color", spec.visual.sashColor);
                }
                if (v.contains("aura_color")) {
                    spec.visual.auraColor = ParseColorRGBA(v, "aura_color", Color{0, 0, 0, 0});
                    spec.visual.hasAura = (spec.visual.auraColor.a > 0);
                }
                spec.visual.weaponArtId = v.value("weapon_art_id", 0);
                spec.visual.weaponScale = std::clamp(v.value("weapon_scale", 0.70f), 0.35f, 1.5f);
                if (v.contains("slash_tint")) {
                    spec.visual.slashTint = ParseColorRGBA(v, "slash_tint", spec.visual.slashTint);
                    spec.visual.hasSlashTint = true;
                }
                if (v.contains("weapon_glow_color")) {
                    spec.visual.weaponGlowColor = ParseColorRGBA(v, "weapon_glow_color", Color{0, 0, 0, 0});
                    spec.visual.hasWeaponGlow = (spec.visual.weaponGlowColor.a > 0);
                }
            }
            if (spec.type == ItemType::Weapon && spec.visual.weaponArtId <= 0) {
                spec.visual.weaponArtId = spec.artId;
            }
            m_itemMap[spec.id] = m_items.size();
            m_items.push_back(spec);
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing items.json: " << e.what() << "\n";
        return false;
    }
}

bool DataManager::LoadMonsters() {
    std::string text;
    if (!ReadFileText("data/monsters.json", text)) return false;
    try {
        json root = json::parse(text);
        for (const auto& m : root.at("monsters")) {
            MonsterSpec spec;
            spec.id = m.at("id").get<std::string>();
            spec.name = m.value("name", spec.id);
            spec.maxHp = m.value("max_hp", 50);
            spec.atk = m.value("atk", 10);
            spec.def = m.value("def", 2);
            spec.moveSpeed = m.value("move_speed", 65.0f);
            spec.detectRange = m.value("detect_range", 160.0f);
            spec.attackRange = m.value("attack_range", 30.0f);
            spec.attackCooldown = m.value("attack_cooldown", 1.2f);
            spec.expReward = m.value("exp_reward", 30);
            spec.goldReward = m.value("gold_reward", 20);
            spec.respawnTime = m.value("respawn_time", 12.0f);
            spec.artId = m.value("art_id", 201);
            spec.frameSize = m.value("frame_size", 40);
            spec.renderSize = m.value("render_size", static_cast<float>(spec.frameSize));
            spec.frames = m.value("frames", 4);
            spec.ranged = m.value("ranged", false);
            spec.aiRole = m.value("ai_role", "monster");
            spec.visionRange = m.value("vision_range", 135.0f);
            spec.visionAngleDeg = m.value("vision_angle_deg", 72.0f);
            spec.relayRange = m.value("relay_range", 190.0f);
            spec.alertEventId = m.value("alert_event_id", "");
            spec.defaultAggressive = m.value("default_aggressive", true);
            spec.aggroTriggerFlag = m.value("aggro_trigger_flag", "");
            spec.isNamed = m.value("is_named", spec.aiRole == "captain");
            spec.level = std::clamp(m.value("level", 1), 1, 50);
            spec.archetype = m.value("archetype", "balanced");
            spec.statStr = m.value("stat_str", 5);
            spec.statAgi = m.value("stat_agi", 5);
            spec.statInt = m.value("stat_int", 5);
            spec.statLuk = m.value("stat_luk", 5);
            spec.critChancePct = std::clamp(m.value("crit_chance", 5.0f), 0.0f, 65.0f);
            spec.evasionPct = std::clamp(m.value("evasion", 0.0f), 0.0f, 55.0f);
            if (m.contains("drop_table") && m.at("drop_table").is_array()) {
                for (const auto& d : m.at("drop_table")) {
                    if (!d.is_object()) continue;
                    LootDropEntry le;
                    le.itemId = d.value("item_id", "");
                    if (le.itemId.empty()) continue;
                    le.chance = std::clamp(d.value("chance", 0.25f), 0.0f, 1.0f);
                    le.minCount = std::max(1, d.value("min_count", 1));
                    le.maxCount = std::max(le.minCount, d.value("max_count", le.minCount));
                    spec.dropTable.push_back(std::move(le));
                }
            }
            m_monsterMap[spec.id] = spec;
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing monsters.json: " << e.what() << "\n";
        return false;
    }
}

static BossActionId ParseBossActionId(const std::string& s) {
    if (s == "idle_reposition") return BossActionId::IdleReposition;
    if (s == "chase_astar")     return BossActionId::ChaseAStar;
    if (s == "melee_slam")      return BossActionId::MeleeSlam;
    if (s == "fireball_ring")   return BossActionId::FireballRing;
    if (s == "aoe_telegraph")   return BossActionId::AoeTelegraph;
    if (s == "charge_dash")     return BossActionId::ChargeDash;
    if (s == "summon_minions")  return BossActionId::SummonMinions;
    if (s == "enrage_roar")     return BossActionId::EnrageRoar;
    return BossActionId::ChaseAStar;
}

static BossBTNode ParseBossBTNode(const json& n) {
    BossBTNode node;
    node.type = n.value("type", "action");
    node.name = n.value("name", node.type);
    node.condKey = n.value("cond", "");
    node.threshold = n.value("threshold", 0.5f);
    node.actionId = ParseBossActionId(n.value("action", "chase_astar"));
    node.cooldown = std::max(0.0f, n.value("cooldown", 2.0f));
    node.powerMult = std::max(0.1f, n.value("power_mult", 1.0f));
    node.count = std::max(1, n.value("count", 8));
    node.speed = std::max(10.0f, n.value("speed", 155.0f));
    node.radius = std::max(12.0f, n.value("radius", 54.0f));
    node.telegraphSec = std::max(0.2f, n.value("telegraph_sec", 1.0f));
    node.summonMonsterId = n.value("summon_monster_id", "");
    if (n.contains("children") && n.at("children").is_array()) {
        for (const auto& ch : n.at("children")) {
            node.children.push_back(ParseBossBTNode(ch));
        }
    }
    return node;
}

bool DataManager::LoadBosses() {
    std::string text;
    if (!ReadFileText("data/bosses.json", text)) return false;
    try {
        json root = json::parse(text);
        for (const auto& b : root.at("bosses")) {
            BossSpec spec;
            spec.id = b.at("id").get<std::string>();
            spec.name = b.value("name", spec.id);
            spec.title = b.value("title", "");
            spec.maxHp = b.value("max_hp", 750);
            spec.atk = b.value("atk", 30);
            spec.def = b.value("def", 9);
            spec.moveSpeed = b.value("move_speed", 76.0f);
            spec.enrageSpeed = b.value("enrage_speed", 106.0f);
            spec.enrageHpRatio = b.value("enrage_hp_ratio", 0.5f);
            spec.attackRange = b.value("attack_range", 52.0f);
            spec.attackCooldown = b.value("attack_cooldown", 1.15f);
            spec.fireballCooldown = b.value("fireball_cooldown", 4.0f);
            spec.fireballCountP1 = b.value("fireball_count_p1", 8);
            spec.fireballCountP2 = b.value("fireball_count_p2", 12);
            spec.fireballSpeed = b.value("fireball_speed", 155.0f);
            spec.aoeCooldown = b.value("aoe_cooldown", 5.2f);
            spec.aoeRadius = b.value("aoe_radius", 54.0f);
            spec.aoeTelegraph = b.value("aoe_telegraph", 1.15f);
            spec.chargeCooldown = b.value("charge_cooldown", 6.5f);
            spec.chargeSpeed = b.value("charge_speed", 310.0f);
            spec.expReward = b.value("exp_reward", 500);
            spec.goldReward = b.value("gold_reward", 500);
            spec.dropItemId = b.value("drop_item_id", "");
            if (b.contains("drop_table") && b.at("drop_table").is_array()) {
                for (const auto& d : b.at("drop_table")) {
                    if (!d.is_object()) continue;
                    LootDropEntry le;
                    le.itemId = d.value("item_id", "");
                    if (le.itemId.empty()) continue;
                    le.chance = std::clamp(d.value("chance", 0.5f), 0.0f, 1.0f);
                    le.minCount = std::max(1, d.value("min_count", 1));
                    le.maxCount = std::max(le.minCount, d.value("max_count", le.minCount));
                    spec.dropTable.push_back(std::move(le));
                }
            }
            spec.artId = b.value("art_id", 301);
            spec.frameSize = b.value("frame_size", 80);
            spec.renderSize = b.value("render_size", static_cast<float>(spec.frameSize));
            spec.frames = b.value("frames", 4);
            if (b.contains("behavior_tree") && b.at("behavior_tree").is_object()) {
                spec.hasBehaviorTree = true;
                spec.behaviorTree = ParseBossBTNode(b.at("behavior_tree"));
            }
            spec.rlModelPath = b.value("rl_model_path", "");
            m_bossMap[spec.id] = spec;
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing bosses.json: " << e.what() << "\n";
        return false;
    }
}

bool DataManager::LoadNpcs() {
    std::string text;
    if (!ReadFileText("data/npcs.json", text)) return false;
    try {
        json root = json::parse(text);
        m_npcs.clear();
        m_npcMap.clear();
        for (const auto& n : root.at("npcs")) {
            NpcSpec spec;
            spec.id = n.at("id").get<std::string>();
            spec.name = n.value("name", spec.id);
            spec.role = n.value("role", "quest");
            spec.mapId = n.value("map_id", "town");
            spec.tileX = n.at("tile")[0].get<int>();
            spec.tileY = n.at("tile")[1].get<int>();
            spec.artId = n.value("art_id", 401);
            spec.frameSize = n.value("frame_size", 40);
            spec.renderSize = n.value("render_size", static_cast<float>(spec.frameSize));
            spec.frames = n.value("frames", 4);
            spec.greeting = n.value("greeting", "");
            if (n.contains("shop_items")) {
                for (const auto& itemId : n.at("shop_items")) {
                    spec.shopItems.push_back(itemId.get<std::string>());
                }
            }
            m_npcMap[spec.id] = m_npcs.size();
            m_npcs.push_back(spec);
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing npcs.json: " << e.what() << "\n";
        return false;
    }
}

static std::vector<DialogueTurnSpec> ParseDialogueTurns(const json& obj, const char* key) {
    std::vector<DialogueTurnSpec> out;
    if (!obj.contains(key) || !obj.at(key).is_array()) return out;
    for (const auto& t : obj.at(key)) {
        if (!t.is_object()) continue;
        DialogueTurnSpec dt;
        dt.speaker = t.value("speaker", "");
        dt.portraitArtId = t.value("portrait_art_id", 0);
        dt.text = t.value("text", "");
        if (t.contains("choices") && t.at("choices").is_array()) {
            for (const auto& ch : t.at("choices")) {
                if (!ch.is_object()) continue;
                DialogueReplyChoiceSpec rc;
                rc.label = ch.value("label", "");
                if (ch.contains("reply_turns") && ch.at("reply_turns").is_array()) {
                    for (const auto& rt : ch.at("reply_turns")) {
                        if (!rt.is_object()) continue;
                        DialogueLineSpec dl;
                        dl.speaker = rt.value("speaker", "");
                        dl.portraitArtId = rt.value("portrait_art_id", 0);
                        dl.text = rt.value("text", "");
                        if (!dl.text.empty()) {
                            rc.replyTurns.push_back(std::move(dl));
                        }
                    }
                }
                if (!rc.label.empty()) {
                    dt.choices.push_back(std::move(rc));
                }
            }
        }
        if (!dt.text.empty()) {
            out.push_back(std::move(dt));
        }
    }
    return out;
}

bool DataManager::LoadQuests() {
    std::string text;
    if (!ReadFileText("data/quests.json", text)) return false;
    try {
        json root = json::parse(text);
        m_quests.clear();
        m_questMap.clear();
        for (const auto& q : root.at("quests")) {
            QuestSpec spec;
            spec.id = q.at("id").get<std::string>();
            spec.title = q.value("title", spec.id);
            spec.description = q.value("description", "");
            spec.prereqQuestId = q.value("prereq_quest_id", "");
            spec.giverNpcId = q.value("giver_npc_id", "npc_elder");
            spec.turnInNpcId = q.value("turnin_npc_id", "");
            spec.autoComplete = q.value("auto_complete", false);
            spec.systemIssued = q.value("system_issued", false);
            for (const auto& obj : q.at("objectives")) {
                QuestObjectiveSpec os;
                os.type = obj.value("type", "kill");
                os.targetId = obj.at("target_id").get<std::string>();
                os.targetName = obj.value("target_name", os.targetId);
                os.requiredCount = obj.value("required_count", 1);
                os.altKillTargetId = obj.value("alt_kill_target_id", "");
                os.alertEventId = obj.value("alert_event_id", "");
                os.talkPrompt = obj.value("talk_prompt", "");
                os.talkTurns = ParseDialogueTurns(obj, "talk_turns");
                os.rewardItemId = obj.value("reward_item_id", "");
                os.rewardItemCount = obj.value("reward_item_count", 0);
                spec.objectives.push_back(os);
            }
            spec.rewardGold = q.value("reward_gold", 0);
            spec.rewardExp = q.value("reward_exp", 0);
            spec.rewardItemId = q.value("reward_item_id", "");
            spec.rewardItemCount = q.value("reward_item_count", 0);
            spec.rewardStatPoints = q.value("reward_stat_points", 0);
            if (q.contains("reward_bonus_stats") && q.at("reward_bonus_stats").is_object()) {
                for (auto sit = q.at("reward_bonus_stats").begin(); sit != q.at("reward_bonus_stats").end(); ++sit) {
                    spec.rewardBonusStats[sit.key()] = sit.value().get<float>();
                }
            }
            if (q.contains("choices") && q.at("choices").is_array()) {
                for (const auto& ch : q.at("choices")) {
                    QuestChoiceSpec cs;
                    cs.id = ch.value("id", "");
                    cs.label = ch.value("label", cs.id);
                    cs.resultText = ch.value("result_text", "");
                    cs.goodKarmaDelta = ch.value("good_karma", 0);
                    cs.evilKarmaDelta = ch.value("evil_karma", 0);
                    cs.bonusGold = ch.value("bonus_gold", 0);
                    spec.choices.push_back(std::move(cs));
                }
            }
            spec.dialogueOffer = q.value("dialogue_offer", "");
            spec.dialogueProgress = q.value("dialogue_progress", "");
            spec.dialogueComplete = q.value("dialogue_complete", "");
            spec.dialogueOfferTurns = ParseDialogueTurns(q, "dialogue_offer_turns");
            spec.dialogueProgressTurns = ParseDialogueTurns(q, "dialogue_progress_turns");
            spec.dialogueCompleteTurns = ParseDialogueTurns(q, "dialogue_complete_turns");
            spec.onAcceptWorldFlag = q.value("on_accept_world_flag", "");
            spec.onCompleteWorldFlag = q.value("on_complete_world_flag", "");
            spec.worldFlagToastKey = q.value("world_flag_toast_key", "");
            m_questMap[spec.id] = m_quests.size();
            m_quests.push_back(spec);
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing quests.json: " << e.what() << "\n";
        return false;
    }
}

bool DataManager::LoadMaps() {
    std::string text;
    if (!ReadFileText("data/maps.json", text)) return false;
    try {
        json root = json::parse(text);
        for (const auto& m : root.at("maps")) {
            MapSpec spec;
            spec.id = m.at("id").get<std::string>();
            spec.name = m.value("name", spec.id);
            spec.type = m.value("type", "field");
            spec.txtPath = m.at("txt_path").get<std::string>();
            spec.safeZone = m.value("safe_zone", false);
            spec.expectedLevel = std::clamp(m.value("expected_level", 1), 1, 50);
            if (m.contains("ambient_tint") && m["ambient_tint"].size() >= 3) {
                spec.ambientTint = Color{
                    static_cast<unsigned char>(m["ambient_tint"][0].get<int>()),
                    static_cast<unsigned char>(m["ambient_tint"][1].get<int>()),
                    static_cast<unsigned char>(m["ambient_tint"][2].get<int>()),
                    255
                };
            }
            if (m.contains("regions") && m.at("regions").is_array()) {
                for (const auto& r : m.at("regions")) {
                    MapRegionSpec rs;
                    rs.id = r.at("id").get<std::string>();
                    rs.name = r.value("name", rs.id);
                    rs.type = r.value("type", spec.type);
                    rs.safeZone = r.value("safe_zone", spec.safeZone);
                    rs.ambientTint = spec.ambientTint;
                    if (r.contains("ambient_tint") && r["ambient_tint"].size() >= 3) {
                        rs.ambientTint = Color{
                            static_cast<unsigned char>(r["ambient_tint"][0].get<int>()),
                            static_cast<unsigned char>(r["ambient_tint"][1].get<int>()),
                            static_cast<unsigned char>(r["ambient_tint"][2].get<int>()),
                            255
                        };
                    }
                    if (r.contains("bounds") && r["bounds"].size() >= 4) {
                        rs.x = r["bounds"][0].get<int>();
                        rs.y = r["bounds"][1].get<int>();
                        rs.width = std::max(1, r["bounds"][2].get<int>());
                        rs.height = std::max(1, r["bounds"][3].get<int>());
                    } else {
                        rs.x = r.value("x", 0);
                        rs.y = r.value("y", 0);
                        rs.width = std::max(1, r.value("width", 1));
                        rs.height = std::max(1, r.value("height", 1));
                    }
                    spec.regions.push_back(std::move(rs));
                }
            }
            if (m.contains("warps")) {
                for (const auto& w : m.at("warps")) {
                    WarpSpec ws;
                    ws.tileX = w.at("tile")[0].get<int>();
                    ws.tileY = w.at("tile")[1].get<int>();
                    ws.targetMap = w.at("target_map").get<std::string>();
                    ws.targetTileX = w.at("target_tile")[0].get<int>();
                    ws.targetTileY = w.at("target_tile")[1].get<int>();
                    ws.label = w.value("label", "");
                    ws.interactOnly = w.value("interact_only", false);
                    ws.blockOnAlertEvent = w.value("block_on_alert_event", "");
                    ws.blockUntilQuestCompleted = w.value("block_until_quest_completed", "");
                    ws.blockToastKey = w.value("block_toast_key", "");
                    spec.warps.push_back(ws);
                }
            }
            if (m.contains("monster_spawns")) {
                for (const auto& ms : m.at("monster_spawns")) {
                    MonsterSpawnSpec s;
                    s.monsterId = ms.at("monster_id").get<std::string>();
                    s.tileX = ms.at("tile")[0].get<int>();
                    s.tileY = ms.at("tile")[1].get<int>();
                    if (ms.contains("patrol_tiles") && ms.at("patrol_tiles").is_array()) {
                        for (const auto& pt : ms.at("patrol_tiles")) {
                            if (pt.is_array() && pt.size() >= 2) {
                                s.patrolTiles.push_back(Vector2{pt[0].get<float>(), pt[1].get<float>()});
                            }
                        }
                    }
                    if (ms.contains("facing") && ms.at("facing").is_array() && ms.at("facing").size() >= 2) {
                        s.initialFacing = Vector2{ms.at("facing")[0].get<float>(), ms.at("facing")[1].get<float>()};
                    }
                    spec.monsterSpawns.push_back(std::move(s));
                }
            }
            if (m.contains("interactables") && m.at("interactables").is_array()) {
                for (const auto& itObj : m.at("interactables")) {
                    MapInteractableSpec is;
                    is.id = itObj.at("id").get<std::string>();
                    is.kind = itObj.value("kind", "puzzle_node");
                    is.groupId = itObj.value("group_id", is.id);
                    is.label = itObj.value("label", is.id);
                    is.inspectText = itObj.value("inspect_text", "");
                    is.tileX = itObj.at("tile")[0].get<int>();
                    is.tileY = itObj.at("tile")[1].get<int>();
                    is.orderIndex = itObj.value("order_index", 0);
                    is.totalInGroup = std::max(1, itObj.value("total_in_group", 1));
                    is.questTargetId = itObj.value("quest_target_id", is.groupId);
                    is.accentColor = ParseColorRGBA(itObj, "accent_color", Color{235, 195, 95, 255});
                    is.artId = itObj.value("art_id", 0);
                    is.litArtId = itObj.value("lit_art_id", 0);
                    is.frames = std::max(1, itObj.value("frames", 1));
                    is.renderW = std::max(8.0f, itObj.value("render_w", 48.0f));
                    is.renderH = std::max(8.0f, itObj.value("render_h", 48.0f));
                    is.pivotYRatio = std::clamp(itObj.value("pivot_y_ratio", 0.85f), 0.1f, 1.0f);
                    is.collisionRadius = std::max(0.0f, itObj.value("collision_radius", 0.0f));
                    is.ySort = itObj.value("y_sort", true);
                    is.showLabel = itObj.value("show_label", is.kind != "prop");
                    spec.interactables.push_back(std::move(is));
                }
            }
            if (m.contains("world_map") && m.at("world_map").is_object()) {
                const auto& wm = m.at("world_map");
                spec.worldMap.show = wm.value("show", true);
                spec.worldMap.x = std::clamp(wm.value("x", 0.5f), 0.0f, 1.0f);
                spec.worldMap.y = std::clamp(wm.value("y", 0.5f), 0.0f, 1.0f);
                spec.worldMap.order = wm.value("order", 0);
                spec.worldMap.province = wm.value("province", "");
                spec.worldMap.subtitle = wm.value("subtitle", "");
                spec.worldMap.parentMapId = wm.value("parent_map", "");
            }
            if (m.contains("boss_spawn") && !m["boss_spawn"].is_null()) {
                spec.bossSpawn.hasBoss = true;
                spec.bossSpawn.bossId = m["boss_spawn"].at("boss_id").get<std::string>();
                spec.bossSpawn.tileX = m["boss_spawn"].at("tile")[0].get<int>();
                spec.bossSpawn.tileY = m["boss_spawn"].at("tile")[1].get<int>();
            }
            m_mapOrder.push_back(spec.id);
            m_mapMap[spec.id] = spec;
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing maps.json: " << e.what() << "\n";
        return false;
    }
}

const TileSpec* DataManager::GetTileSpec(int tileId) const {
    auto it = m_tileMap.find(tileId);
    return it != m_tileMap.end() ? &it->second : nullptr;
}

const ItemSpec* DataManager::GetItemSpec(const std::string& id) const {
    auto it = m_itemMap.find(id);
    return it != m_itemMap.end() ? &m_items[it->second] : nullptr;
}

const MonsterSpec* DataManager::GetMonsterSpec(const std::string& id) const {
    auto it = m_monsterMap.find(id);
    return it != m_monsterMap.end() ? &it->second : nullptr;
}

const BossSpec* DataManager::GetBossSpec(const std::string& id) const {
    auto it = m_bossMap.find(id);
    return it != m_bossMap.end() ? &it->second : nullptr;
}

const NpcSpec* DataManager::GetNpcSpec(const std::string& id) const {
    auto it = m_npcMap.find(id);
    return it != m_npcMap.end() ? &m_npcs[it->second] : nullptr;
}

const QuestSpec* DataManager::GetQuestSpec(const std::string& id) const {
    auto it = m_questMap.find(id);
    return it != m_questMap.end() ? &m_quests[it->second] : nullptr;
}

static SkillEffectSpec ParseSkillEffect(const json& e) {
    SkillEffectSpec ef;
    ef.type = e.value("type", "");
    ef.target = e.value("target", "self");
    ef.resourceType = e.value("resource_type", "mp");
    ef.radius = e.value("radius", 64.0f);
    ef.coneAngleDeg = e.value("cone_angle_deg", 95.0f);
    ef.distance = e.value("distance", 70.0f);
    ef.atkMultiplier = e.value("atk_multiplier", 1.0f);
    ef.flatAmount = e.value("flat_amount", 0);
    ef.maxHpRatio = e.value("max_hp_ratio", 0.0f);
    ef.knockback = e.value("knockback", 180.0f);
    ef.duration = e.value("duration", 1.0f);
    ef.speed = e.value("speed", 240.0f);
    ef.count = e.value("count", 1);
    ef.spreadDeg = e.value("spread_deg", 20.0f);
    ef.telegraphSec = e.value("telegraph_sec", 0.6f);
    ef.atkBuffMult = e.value("atk_buff_mult", 1.0f);
    ef.speedBuffMult = e.value("speed_buff_mult", 1.0f);
    ef.grantInvuln = e.value("grant_invuln", false);
    ef.artId = e.value("art_id", 602);
    ef.scale = e.value("scale", 1.6f);
    ef.tint = ParseColorRGBA(e, "tint", WHITE);

    ef.splitDamageByTargets = e.value("split_damage_by_targets", false);
    ef.minSplitRatio = std::clamp(e.value("min_split_ratio", 0.25f), 0.05f, 1.0f);
    ef.goodKarmaScalePerPoint = std::clamp(e.value("good_karma_scale_per_point", 0.0f), 0.0f, 0.1f);
    ef.goodKarmaMaxBonus = std::clamp(e.value("good_karma_max_bonus", 0.60f), 0.0f, 3.0f);
    ef.stunDuration = std::clamp(e.value("stun_duration", 1.8f), 0.0f, 8.0f);
    ef.boltPillarArtId = e.value("bolt_pillar_art_id", 607);
    ef.impactRingArtId = e.value("impact_ring_art_id", 608);
    ef.shieldAuraArtId = e.value("shield_aura_art_id", 609);
    ef.geukseongShieldHp = std::max(0, e.value("geukseong_shield_hp", 90));
    ef.geukseongBuffDuration = std::clamp(e.value("geukseong_buff_duration", 6.5f), 0.5f, 30.0f);
    ef.geukseongAtkMult = std::clamp(e.value("geukseong_atk_mult", 1.25f), 1.0f, 3.0f);
    ef.geukseongSpeedMult = std::clamp(e.value("geukseong_speed_mult", 1.15f), 1.0f, 2.0f);
    ef.branchOffset = std::clamp(e.value("branch_offset", 52.0f), 16.0f, 180.0f);
    ef.screenFlashSec = std::clamp(e.value("screen_flash_sec", 0.11f), 0.0f, 0.5f);

    if (e.contains("on_hit") && e.at("on_hit").is_array()) {
        for (const auto& sub : e.at("on_hit")) {
            ef.onHitEffects.push_back(ParseSkillEffect(sub));
        }
    }
    if (e.contains("on_explode") && e.at("on_explode").is_array()) {
        for (const auto& sub : e.at("on_explode")) {
            ef.onExplodeEffects.push_back(ParseSkillEffect(sub));
        }
    }
    return ef;
}

static SkillSchool ParseSkillSchool(const std::string& s) {
    if (s == "dosul") return SkillSchool::Dosul;
    return SkillSchool::Martial;
}

static SkillKind ParseSkillKind(const std::string& s) {
    if (s == "passive")    return SkillKind::Passive;
    if (s == "gyeonggong") return SkillKind::Gyeonggong;
    return SkillKind::Active;
}

static PassiveTrigger ParsePassiveTrigger(const std::string& s) {
    if (s == "always")     return PassiveTrigger::Always;
    if (s == "on_hit")     return PassiveTrigger::OnHit;
    if (s == "on_crit")    return PassiveTrigger::OnCrit;
    if (s == "on_kill")    return PassiveTrigger::OnKill;
    if (s == "on_damaged") return PassiveTrigger::OnDamaged;
    if (s == "on_low_hp")  return PassiveTrigger::OnLowHp;
    return PassiveTrigger::None;
}

static SkillSpec ParseSkillSpecJson(const json& s) {
    SkillSpec spec;
    spec.id = s.at("id").get<std::string>();
    spec.name = s.value("name", spec.id);
    spec.description = s.value("description", "");
    spec.school = ParseSkillSchool(s.value("school", "martial"));
    spec.kind = ParseSkillKind(s.value("kind", "active"));
    spec.passiveTrigger = ParsePassiveTrigger(
        s.value("passive_trigger", spec.kind == SkillKind::Passive ? "always" : "none"));
    spec.passiveThreshold = std::clamp(s.value("passive_threshold", 0.35f), 0.05f, 0.95f);
    spec.passiveChance = std::clamp(s.value("passive_chance", 100.0f), 1.0f, 100.0f);
    if (s.contains("passive_bonus_stats") && s.at("passive_bonus_stats").is_object()) {
        for (auto sit = s.at("passive_bonus_stats").begin(); sit != s.at("passive_bonus_stats").end(); ++sit) {
            spec.passiveBonusStats[sit.key()] = sit.value().get<float>();
        }
    }
    spec.iconArtId = s.value("icon_art_id", 602);
    spec.costType = ParseSkillCostType(s.value("cost_type", "none"));
    spec.costAmount = std::max(0, s.value("cost_amount", 0));
    spec.castTime = std::clamp(s.value("cast_time", 0.0f), 0.0f, 15.0f);
    spec.costs.clear();
    if (s.contains("costs") && s.at("costs").is_array()) {
        for (const auto& c : s.at("costs")) {
            if (!c.is_object()) continue;
            SkillCostType ct = ParseSkillCostType(c.value("type", "none"));
            if (ct == SkillCostType::None) continue;
            float amt = c.value("amount", 0.0f);
            if (ct == SkillCostType::Cast) {
                amt = std::clamp(amt, 0.05f, 15.0f);
            } else {
                amt = std::max(0.0f, amt);
                if (amt <= 0.0f) continue;
            }
            spec.costs.push_back(SkillCostEntry{ct, amt});
        }
    }
    if (spec.costs.empty()) {
        // Synthesize multi-cost list from legacy single cost_type/cost_amount + cast_time
        if (spec.costType == SkillCostType::Mp || spec.costType == SkillCostType::Energy || spec.costType == SkillCostType::Hp) {
            if (spec.costAmount > 0) {
                spec.costs.push_back(SkillCostEntry{spec.costType, static_cast<float>(spec.costAmount)});
            }
        }
        float effCast = (spec.castTime > 0.0f)
            ? spec.castTime
            : ((spec.costType == SkillCostType::Cast) ? ((spec.costAmount > 0) ? static_cast<float>(spec.costAmount) : 1.5f) : 0.0f);
        if (effCast > 0.0f) {
            spec.costs.push_back(SkillCostEntry{SkillCostType::Cast, effCast});
        }
    } else {
        // Mirror primary resource & cast duration back to legacy fields for backward compatibility
        bool setPrimary = false;
        float totalCast = 0.0f;
        for (const auto& c : spec.costs) {
            if (c.type == SkillCostType::Cast) {
                totalCast += c.amount;
            } else if (!setPrimary) {
                spec.costType = c.type;
                spec.costAmount = static_cast<int>(std::round(c.amount));
                setPrimary = true;
            }
        }
        if (totalCast > 0.0f && spec.castTime <= 0.0f) {
            spec.castTime = std::clamp(totalCast, 0.05f, 15.0f);
        }
        if (!setPrimary && totalCast > 0.0f) {
            spec.costType = SkillCostType::Cast;
            spec.costAmount = 0;
        }
    }
    spec.castAnim = s.value("cast_anim", "");
    spec.castAnimArtId = std::max(0, s.value("cast_anim_art_id", 0));
    spec.castFxStyle = s.value("cast_fx_style", "qi_gather");
    spec.castFxColor = ParseColorRGBA(s, "cast_fx_color", Color{105, 222, 245, 225});
    spec.castCancelOnStun = s.value("cast_cancel_on_stun", true);
    spec.castMoveLocked = s.value("cast_move_locked", true);
    spec.cooldown = std::max(0.0f, s.value("cooldown", spec.kind == SkillKind::Passive ? 0.0f : 3.0f));
    spec.unlockLevel = std::max(1, s.value("unlock_level", 1));
    spec.castGlyph = s.value("cast_glyph", "");
    spec.castChantId = s.value("cast_chant_id", "");
    spec.castTalismanArtId = std::max(0, s.value("cast_talisman_art_id", 0));
    spec.castSfxId = s.value("cast_sfx_id", "");
    spec.sealSfxId = s.value("seal_sfx_id", "");
    spec.execSfxId = s.value("exec_sfx_id", "");
    spec.castHaloColor = ParseColorRGBA(s, "cast_halo_color", Color{218, 176, 78, 255});
    spec.castGlyphColor = ParseColorRGBA(s, "cast_glyph_color", Color{238, 66, 44, 255});
    spec.castHaloDuration = std::clamp(s.value("cast_halo_duration", 0.75f), 0.15f, 4.0f);
    spec.basePassiveId = s.value("base_passive_id", "");
    spec.masteryGainPerCast = std::clamp(s.value("mastery_gain_per_cast", 8.0f), 0.1f, 100.0f);
    spec.passiveMasteryGainPerCast = std::clamp(s.value("passive_mastery_gain_per_cast", 2.0f), 0.1f, 50.0f);
    if (s.contains("effects") && s.at("effects").is_array()) {
        for (const auto& ef : s.at("effects")) {
            spec.effects.push_back(ParseSkillEffect(ef));
        }
    }
    return spec;
}

bool DataManager::ReloadBalanceSpecs() {
    bool ok = LoadPlayer() && LoadMonsters() && LoadBosses() && LoadSkills() && LoadDosulChants() && LoadMaps() && LoadAudioConfig();
    return ok;
}

bool DataManager::LoadDosulChants() {
    m_dosulChants.clear();
    m_dosulChantMap.clear();

    std::string text;
    if (!ReadFileText("data/dosul_chants.json", text)) {
        // Optional file graceful fallback
        return true;
    }
    try {
        json root = json::parse(text);
        if (root.contains("chants") && root.at("chants").is_array()) {
            for (const auto& c : root.at("chants")) {
                if (!c.is_object()) continue;
                DosulChantSpec spec;
                spec.id = c.value("id", "");
                if (spec.id.empty()) continue;
                spec.name = c.value("name", spec.id);
                spec.ringHanja = c.value("ring_hanja", "");
                spec.verticalLeftHanja = c.value("vertical_left_hanja", "");
                spec.verticalRightHanja = c.value("vertical_right_hanja", "");
                spec.sealHanja = c.value("seal_hanja", "");
                spec.hangulSubtitle = c.value("hangul_subtitle", "");
                m_dosulChantMap[spec.id] = m_dosulChants.size();
                m_dosulChants.push_back(std::move(spec));
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] LoadDosulChants error: " << e.what() << "\n";
        return false;
    }
    return true;
}

const DosulChantSpec* DataManager::GetDosulChant(const std::string& chantId) const {
    auto it = m_dosulChantMap.find(chantId);
    if (it == m_dosulChantMap.end()) return nullptr;
    return &m_dosulChants[it->second];
}

bool DataManager::RegisterTransientSkillFromJson(const nlohmann::json& j, std::string* outSkillId) {
    try {
        if (!j.is_object() || !j.contains("id") || !j["id"].is_string()) return false;
        SkillSpec spec = ParseSkillSpecJson(j);
        if (spec.id.empty()) return false;
        if (outSkillId) *outSkillId = spec.id;
        auto it = m_skillMap.find(spec.id);
        if (it != m_skillMap.end()) {
            m_skills[it->second] = std::move(spec);
        } else {
            m_skillMap[spec.id] = m_skills.size();
            m_skills.push_back(std::move(spec));
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] RegisterTransientSkillFromJson failed: " << e.what() << "\n";
        return false;
    }
}

bool DataManager::LoadSkills() {
    std::string text;
    if (!ReadFileText("data/skills.json", text)) return false;
    try {
        json root = json::parse(text);
        m_skillConfig = SkillSystemConfig{};
        m_skillConfig.maxEquipSlots = std::clamp(root.value("max_equip_slots", 10), 1, 10);
        m_skillConfig.defaultEquipSlots = std::clamp(root.value("default_equip_slots", 3), 1, m_skillConfig.maxEquipSlots);
        m_skillConfig.slotExpandGoldCost = std::max(0, root.value("slot_expand_gold_cost", 100));
        m_skillConfig.maxNormalTier = std::clamp(root.value("max_normal_tier", 12), 2, 20);
        m_skillConfig.geukseongTier = std::max(m_skillConfig.maxNormalTier + 1, root.value("geukseong_tier", 13));
        m_skillConfig.dosulGeukseongKarmaRequired = std::max(1, root.value("dosul_geukseong_karma_required", 100));
        m_skillConfig.tierBonusPctPerTier = std::max(0.0f, root.value("tier_bonus_pct_per_tier", 6.0f));
        m_skillConfig.peakStageBonusPct = std::max(0.0f, root.value("peak_stage_bonus_pct", 4.0f));
        if (root.contains("default_equipped") && root.at("default_equipped").is_array()) {
            for (const auto& sid : root.at("default_equipped")) {
                m_skillConfig.defaultEquipped.push_back(sid.get<std::string>());
            }
        }
        m_skillConfig.defaultGyeonggong = root.value("default_gyeonggong", "");

        m_skills.clear();
        m_skillMap.clear();
        for (const auto& s : root.at("skills")) {
            SkillSpec spec = ParseSkillSpecJson(s);
            m_skillMap[spec.id] = m_skills.size();
            m_skills.push_back(std::move(spec));
        }
        return !m_skills.empty();
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing skills.json: " << e.what() << "\n";
        return false;
    }
}

const MapSpec* DataManager::GetMapSpec(const std::string& id) const {
    auto it = m_mapMap.find(id);
    return it != m_mapMap.end() ? &it->second : nullptr;
}

const SkillSpec* DataManager::GetSkillSpec(const std::string& id) const {
    auto it = m_skillMap.find(id);
    return it != m_skillMap.end() ? &m_skills[it->second] : nullptr;
}

bool DataManager::LoadWeaponSockets() {
    m_weaponSocketSheets.clear();
    std::string text;
    if (!ReadFileText("data/weapon_sockets.json", text)) {
        // Optional backward-compatible fallback: engine falls back to procedural socket table
        return true;
    }
    try {
        json root = json::parse(text);
        if (!root.contains("sheets") || !root.at("sheets").is_object()) {
            return true;
        }
        for (auto it = root.at("sheets").begin(); it != root.at("sheets").end(); ++it) {
            const auto& obj = it.value();
            WeaponSocketSheet sheet;
            sheet.artId = obj.value("art_id", std::stoi(it.key()));
            sheet.name = obj.value("name", it.key());
            sheet.frameWidth = std::max(1, obj.value("frame_width", 96));
            sheet.frameHeight = std::max(1, obj.value("frame_height", 96));
            sheet.frames = std::clamp(obj.value("frames", 4), 1, 4);
            sheet.directions = std::clamp(obj.value("directions", 8), 1, 8);
            if (obj.contains("sockets") && obj.at("sockets").is_object()) {
                const auto& socks = obj.at("sockets");
                for (int d = 0; d < 8; ++d) {
                    std::string dk = std::to_string(d);
                    if (!socks.contains(dk) || !socks.at(dk).is_array()) continue;
                    const auto& arr = socks.at(dk);
                    for (int f = 0; f < 4 && f < static_cast<int>(arr.size()); ++f) {
                        const auto& item = arr[f];
                        WeaponSocketFrame wf;
                        wf.x = item.value("x", static_cast<float>(sheet.frameWidth) * 0.5f);
                        wf.y = item.value("y", static_cast<float>(sheet.frameHeight) * 0.65f);
                        wf.angleDeg = item.value("angle", 0.0f);
                        wf.drawBehind = item.value("behind", false);
                        sheet.sockets[d][f] = wf;
                        sheet.hasFrame[d][f] = true;
                    }
                }
            }
            m_weaponSocketSheets[sheet.artId] = std::move(sheet);
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing weapon_sockets.json: " << e.what() << "\n";
        return false;
    }
}

bool DataManager::GetWeaponSocket(int artId, Direction8 dir, int frame, WeaponSocketFrame& outSocket, int* outFrameW, int* outFrameH) const {
    auto it = m_weaponSocketSheets.find(artId);
    if (it == m_weaponSocketSheets.end()) return false;
    const auto& sheet = it->second;
    int d = std::clamp(static_cast<int>(dir), 0, 7);
    int f = std::clamp(frame, 0, 3);
    if (!sheet.hasFrame[d][f]) return false;
    outSocket = sheet.sockets[d][f];
    if (outFrameW) *outFrameW = sheet.frameWidth;
    if (outFrameH) *outFrameH = sheet.frameHeight;
    return true;
}

bool DataManager::LoadAudioConfig() {
    m_audioConfig = AudioConfigSpec{};
    m_audioTrackMap.clear();

    std::string text;
    if (!ReadFileText("data/audio.json", text)) {
        // Optional file graceful fallback (keeps game runnable if audio.json is absent)
        return true;
    }
    try {
        json root = json::parse(text);
        if (root.contains("defaults") && root.at("defaults").is_object()) {
            const auto& d = root.at("defaults");
            m_audioConfig.defaults.masterVolume = std::clamp(d.value("master_volume", 0.8f), 0.0f, 1.0f);
            m_audioConfig.defaults.bgmVolume = std::clamp(d.value("bgm_volume", 0.7f), 0.0f, 1.0f);
            m_audioConfig.defaults.sfxVolume = std::clamp(d.value("sfx_volume", 0.85f), 0.0f, 1.0f);
            m_audioConfig.defaults.uiSfxVolume = std::clamp(d.value("ui_sfx_volume", m_audioConfig.defaults.sfxVolume), 0.0f, 1.0f);
            m_audioConfig.defaults.bgmFadeSec = std::clamp(d.value("bgm_fade_sec", 0.0f), 0.0f, 5.0f);
        }

        if (root.contains("tracks") && root.at("tracks").is_array()) {
            for (const auto& t : root.at("tracks")) {
                if (!t.is_object()) continue;
                AudioTrackSpec spec;
                spec.id = t.value("id", "");
                if (spec.id.empty()) continue;
                spec.category = t.value("category", "bgm");
                spec.koreanName = t.value("korean_name", spec.id);
                spec.filename = t.value("filename", "");
                spec.path = t.value("path", "");
                spec.format = t.value("format", "ogg");
                spec.volume = std::clamp(t.value("volume", 0.8f), 0.0f, 1.0f);
                spec.loop = t.value("loop", spec.category == "bgm" || spec.category == "ambient");
                spec.targetType = t.value("target_type", "unassigned");
                if (t.contains("target_ids") && t.at("target_ids").is_array()) {
                    for (const auto& tid : t.at("target_ids")) {
                        if (tid.is_string()) spec.targetIds.push_back(tid.get<std::string>());
                    }
                }
                spec.description = t.value("description", "");
                spec.bus = t.value("bus", "");
                spec.variantOf = t.value("variant_of", "");
                spec.pitchMin = std::clamp(t.value("pitch_min", 1.0f), 0.5f, 2.0f);
                spec.pitchMax = std::clamp(t.value("pitch_max", 1.0f), spec.pitchMin, 2.0f);
                spec.cooldownSec = std::clamp(t.value("cooldown_sec", 0.0f), 0.0f, 10.0f);
                spec.maxVoices = std::clamp(t.value("max_voices", 4), 1, 8);
                m_audioTrackMap[spec.id] = m_audioConfig.tracks.size();
                m_audioConfig.tracks.push_back(std::move(spec));
            }
        }

        if (root.contains("routing") && root.at("routing").is_array()) {
            for (const auto& r : root.at("routing")) {
                if (!r.is_object()) continue;
                AudioRoutingRuleSpec rule;
                rule.id = r.value("id", "");
                if (rule.id.empty()) continue;
                rule.label = r.value("label", rule.id);
                rule.priority = r.value("priority", 50);
                rule.condition = r.value("condition", "map_default");
                rule.screen = r.value("screen", "playing");
                if (r.contains("map_ids") && r.at("map_ids").is_array()) {
                    for (const auto& mid : r.at("map_ids")) {
                        if (mid.is_string()) rule.mapIds.push_back(mid.get<std::string>());
                    }
                }
                rule.worldFlag = r.value("world_flag", "");
                rule.targetMonsterId = r.value("target_monster_id", "");
                rule.trackId = r.value("track_id", "");
                rule.transitionSec = std::clamp(r.value("transition_sec", m_audioConfig.defaults.bgmFadeSec), 0.0f, 5.0f);
                rule.enabled = r.value("enabled", true);
                rule.description = r.value("description", "");
                m_audioConfig.routing.push_back(std::move(rule));
            }
            std::stable_sort(m_audioConfig.routing.begin(), m_audioConfig.routing.end(),
                             [](const AudioRoutingRuleSpec& a, const AudioRoutingRuleSpec& b) {
                                 return a.priority > b.priority;
                             });
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[DataManager] Error parsing audio.json: " << e.what() << "\n";
        return false;
    }
}

const AudioTrackSpec* DataManager::GetAudioTrack(const std::string& trackId) const {
    auto it = m_audioTrackMap.find(trackId);
    if (it == m_audioTrackMap.end() || it->second >= m_audioConfig.tracks.size()) return nullptr;
    return &m_audioConfig.tracks[it->second];
}
