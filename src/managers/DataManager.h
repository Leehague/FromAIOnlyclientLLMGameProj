#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>

class DataManager : public IManager {
public:
    const char* GetName() const override { return "DataManager"; }
    bool Init() override;
    void Update(float dt) override {}
    void Render() override {}
    void Shutdown() override;

    int GetTileSize() const { return m_tileSize; }
    const TileSpec* GetTileSpec(int tileId) const;
    const PlayerSpec& GetPlayerSpec() const { return m_playerSpec; }
    const ItemSpec* GetItemSpec(const std::string& id) const;
    const MonsterSpec* GetMonsterSpec(const std::string& id) const;
    const BossSpec* GetBossSpec(const std::string& id) const;
    const NpcSpec* GetNpcSpec(const std::string& id) const;
    const QuestSpec* GetQuestSpec(const std::string& id) const;
    const MapSpec* GetMapSpec(const std::string& id) const;
    const SkillSpec* GetSkillSpec(const std::string& id) const;
    bool RegisterTransientSkillFromJson(const nlohmann::json& j, std::string* outSkillId = nullptr);
    bool ReloadBalanceSpecs(); // Live F11 Developer Mode hot-reload of player/monsters/bosses/skills/maps
    const SkillSystemConfig& GetSkillConfig() const { return m_skillConfig; }

    const std::vector<NpcSpec>& GetAllNpcs() const { return m_npcs; }
    const std::vector<QuestSpec>& GetAllQuests() const { return m_quests; }
    const std::vector<ItemSpec>& GetAllItems() const { return m_items; }
    const std::vector<SkillSpec>& GetAllSkills() const { return m_skills; }
    const std::unordered_map<std::string, BossSpec>& GetAllBosses() const { return m_bossMap; }
    const std::unordered_map<std::string, MapSpec>& GetAllMaps() const { return m_mapMap; }
    const std::vector<std::string>& GetMapOrder() const { return m_mapOrder; }

    size_t GetTileCount() const { return m_tileMap.size(); }
    size_t GetItemCount() const { return m_itemMap.size(); }
    size_t GetMonsterCount() const { return m_monsterMap.size(); }
    size_t GetBossCount() const { return m_bossMap.size(); }
    size_t GetNpcCount() const { return m_npcMap.size(); }
    size_t GetQuestCount() const { return m_questMap.size(); }
    size_t GetMapCount() const { return m_mapMap.size(); }
    size_t GetSkillCount() const { return m_skills.size(); }
    size_t GetStringCount() const { return m_strings.size(); }

    // Data-driven UI/message localization & font config (loaded from data/strings.json)
    const std::string& GetText(const std::string& key) const;
    std::string FormatText(const std::string& key, const std::vector<std::string>& args) const;
    const std::string& GetDirectionName(Direction8 dir) const;
    int GetFontSize() const { return m_fontSize; }
    const std::vector<std::string>& GetFontCandidates() const { return m_fontCandidates; }
    int GetDosulFontSize() const { return m_dosulFontSize; }
    const std::vector<std::string>& GetDosulFontCandidates() const { return m_dosulFontCandidates; }
    const std::string& GetFontExtraGlyphs() const { return m_fontExtraGlyphs; }

    // Data-driven Lobby & In-Play HUD UI layout (loaded from data/ui_layout.json)
    const UILayoutSpec& GetUILayout() const { return m_uiLayout; }
    const HudWidgetSpec* GetHudWidget(const std::string& id) const;

    // Data-driven Per-Sheet 8-Dir x 4-Frame Weapon Hand Sockets (loaded from data/weapon_sockets.json)
    bool GetWeaponSocket(int artId, Direction8 dir, int frame, WeaponSocketFrame& outSocket, int* outFrameW = nullptr, int* outFrameH = nullptr) const;
    size_t GetWeaponSocketSheetCount() const { return m_weaponSocketSheets.size(); }

    // Data-driven Audio / Dynamic BGM Routing Config (loaded from data/audio.json)
    const AudioConfigSpec& GetAudioConfig() const { return m_audioConfig; }
    const AudioTrackSpec* GetAudioTrack(const std::string& trackId) const;
    size_t GetAudioTrackCount() const { return m_audioConfig.tracks.size(); }
    size_t GetAudioRoutingRuleCount() const { return m_audioConfig.routing.size(); }

    // Data-driven Dosul Hanja Chant table (separated in data/dosul_chants.json)
    const DosulChantSpec* GetDosulChant(const std::string& chantId) const;
    const std::vector<DosulChantSpec>& GetAllDosulChants() const { return m_dosulChants; }
    size_t GetDosulChantCount() const { return m_dosulChants.size(); }

    const std::string& GetAllLoadedJsonText() const { return m_combinedJsonText; }

private:
    bool LoadStrings();
    bool LoadUILayout();
    bool LoadTiles();
    bool LoadPlayer();
    bool LoadWeaponSockets();
    bool LoadItems();
    bool LoadMonsters();
    bool LoadBosses();
    bool LoadNpcs();
    bool LoadQuests();
    bool LoadMaps();
    bool LoadSkills();
    bool LoadDosulChants();
    bool LoadAudioConfig();

    bool ReadFileText(const std::string& relPath, std::string& outText);

    int m_tileSize = 32;
    PlayerSpec m_playerSpec;
    std::unordered_map<int, TileSpec> m_tileMap;
    std::vector<ItemSpec> m_items;
    std::unordered_map<std::string, size_t> m_itemMap;
    std::unordered_map<std::string, MonsterSpec> m_monsterMap;
    std::unordered_map<std::string, BossSpec> m_bossMap;
    std::vector<NpcSpec> m_npcs;
    std::unordered_map<std::string, size_t> m_npcMap;
    std::vector<QuestSpec> m_quests;
    std::unordered_map<std::string, size_t> m_questMap;
    std::unordered_map<std::string, MapSpec> m_mapMap;
    std::vector<std::string> m_mapOrder;
    SkillSystemConfig m_skillConfig;
    std::vector<SkillSpec> m_skills;
    std::unordered_map<std::string, size_t> m_skillMap;
    std::unordered_map<std::string, std::string> m_strings;
    int m_fontSize = 28;
    std::vector<std::string> m_fontCandidates;
    int m_dosulFontSize = 48;
    std::vector<std::string> m_dosulFontCandidates;
    std::string m_fontExtraGlyphs;
    UILayoutSpec m_uiLayout;
    std::unordered_map<int, WeaponSocketSheet> m_weaponSocketSheets;
    AudioConfigSpec m_audioConfig;
    std::unordered_map<std::string, size_t> m_audioTrackMap;
    std::vector<DosulChantSpec> m_dosulChants;
    std::unordered_map<std::string, size_t> m_dosulChantMap;
    std::string m_combinedJsonText;
};
