#include "managers/SaveManager.h"
#include "managers/DataManager.h"
#include "managers/MapManager.h"
#include "managers/EconomyManager.h"
#include "managers/QuestManager.h"
#include "managers/EntityManager.h"
#include "managers/CombatManager.h"
#include "managers/SkillManager.h"
#include "managers/InputManager.h"
#include "managers/UIManager.h"
#include "core/GameManager.h"
#include "core/AssetPack.h"

#include <nlohmann/json.hpp>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

bool SaveManager::Init() {
    m_activeSlot = 1;
    m_playTimeSec = 0.0f;
    m_manualSaveCooldown = 0.0f;
#ifdef JANGBAEK_SHIPPING_BUILD
    m_encryptSaves = true;
#else
    m_encryptSaves = false;
#endif
    return true;
}

void SaveManager::Update(float dt) {
    auto& gm = GameManager::Get();
    if (gm.GetScreen() != GameScreen::Playing) return;

    m_playTimeSec += dt;
    if (m_manualSaveCooldown > 0.0f) {
        m_manualSaveCooldown -= dt;
    }

    // Manual quick-save hotkey (customizable via InputManager) — saves to active journey slot
    if (gm.Input().IsActionPressed(InputAction::QuickSave) && m_manualSaveCooldown <= 0.0f && !gm.UI().IsBlockingGameplayInput()) {
        m_manualSaveCooldown = 1.0f;
        SaveGame(m_activeSlot, false);
    }
}

fs::path SaveManager::GetSavesDir() const {
    return fs::path(GameManager::Get().GetBasePath()) / "saves";
}

fs::path SaveManager::GetSlotPath(int slot) const {
    return GetSavesDir() / ("slot" + std::to_string(slot) + ".json");
}

fs::path SaveManager::GetBackupPath(int slot) const {
    return GetSavesDir() / ("slot" + std::to_string(slot) + ".json.bak");
}

std::string SaveManager::GetCurrentTimestamp() const {
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &now);
#else
    localtime_r(&now, &tmBuf);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmBuf);
    return std::string(buf);
}

bool SaveManager::HasSaveFile(int slot) const {
    std::error_code ec;
    return fs::exists(GetSlotPath(slot), ec) || fs::exists(GetBackupPath(slot), ec);
}

bool SaveManager::HasAnySaveFile(int maxSlots) const {
    for (int s = 1; s <= maxSlots; ++s) {
        if (HasSaveFile(s)) return true;
    }
    return false;
}

int SaveManager::FindNextEmptySlot(int minSlot, int maxSlot) const {
    int lo = std::max(1, minSlot);
    int hi = std::max(lo, maxSlot);
    for (int s = lo; s <= hi; ++s) {
        if (!HasSaveFile(s)) return s;
    }
    // If every slot up to maxSlot is occupied, allocate maxSlot + 1 rather than overwriting Slot 1
    return hi + 1;
}

int SaveManager::SelectNewJourneySlot() {
    m_activeSlot = FindNextEmptySlot(1, kMaxDynamicSlots);
    return m_activeSlot;
}

void SaveManager::SetActiveSlot(int slot) {
    if (slot >= 1) {
        m_activeSlot = slot;
    }
}

int SaveManager::GetVisibleSlotCount() const {
    int highest = std::max(kMaxManualSlots, (m_activeSlot <= kMaxDynamicSlots) ? m_activeSlot : kMaxManualSlots);
    for (int s = 1; s <= kMaxDynamicSlots; ++s) {
        if (HasSaveFile(s) && s > highest) {
            highest = s;
        }
    }
    return highest;
}

int SaveManager::GetMostRecentSlot() const {
    int bestSlot = 0;
    std::string bestTime;
    for (int s = 1; s <= kMaxDynamicSlots; ++s) {
        if (!HasSaveFile(s)) continue;
        SaveSlotSummary info = GetSlotSummary(s);
        if (!info.exists) continue;
        if (bestSlot == 0 || info.savedAt >= bestTime) {
            bestSlot = s;
            bestTime = info.savedAt;
        }
    }
    return bestSlot;
}

SaveSlotSummary SaveManager::GetSlotSummary(int slot) const {
    SaveSlotSummary info;
    info.slot = slot;

    auto tryReadJson = [&](const fs::path& p, json& outJson) -> bool {
        std::error_code ec;
        if (!fs::exists(p, ec)) return false;
        std::ifstream in(p, std::ios::binary | std::ios::ate);
        if (!in.is_open()) return false;
        std::streamoff sz = in.tellg();
        if (sz <= 0) return false;
        in.seekg(0, std::ios::beg);
        std::vector<uint8_t> raw(static_cast<size_t>(sz));
        in.read(reinterpret_cast<char*>(raw.data()), sz);
        if (!in.good()) return false;
        try {
            if (AssetPackVfs::IsEncryptedSaveBlob(raw)) {
                std::string plain;
                if (!AssetPackVfs::OpenSaveJson(raw, slot, plain)) return false;
                outJson = json::parse(plain);
                return outJson.is_object();
            }
#ifdef JANGBAEK_SHIPPING_BUILD
            // In shipping builds with save encryption enforced, reject forged plaintext JSON saves
            if (m_encryptSaves) return false;
#endif
            outJson = json::parse(raw.begin(), raw.end());
            return outJson.is_object();
        } catch (...) {
            return false;
        }
    };

    json root;
    if (!tryReadJson(GetSlotPath(slot), root) && !tryReadJson(GetBackupPath(slot), root)) {
        return info;
    }

    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    info.exists = true;
    info.savedAt = root.value("saved_at", std::string{});
    info.playTimeSec = root.value("play_time_sec", 0.0f);
    info.mapId = root.value("map_id", data.GetPlayerSpec().startMap);
    if (const MapSpec* ms = data.GetMapSpec(info.mapId)) {
        info.mapName = ms->name;
    } else {
        info.mapName = info.mapId;
    }

    info.playerName = data.GetPlayerSpec().name;
    info.level = 1;
    if (root.contains("player") && root.at("player").is_object()) {
        const auto& pj = root.at("player");
        std::string nm = pj.value("name", std::string{});
        if (!nm.empty()) info.playerName = nm;
        info.level = pj.value("level", 1);
    }
    return info;
}

void SaveManager::TriggerAutoSave() {
    if (!m_autoSaveEnabled) return;
    if (GameManager::Get().GetScreen() != GameScreen::Playing) return;
    if (GameManager::Get().Entities().GetPlayer().hp <= 0) return;
    SaveGame(m_activeSlot, true);
}

bool SaveManager::SaveGame(int slot, bool silent) {
    if (slot <= 0) {
        slot = m_activeSlot;
    }
    auto& gm = GameManager::Get();
    if (gm.Entities().GetPlayer().hp <= 0) {
        return false;
    }

    try {
        // Capture Memento snapshots from each stateful sub-manager
        json root;
        root["save_version"] = kSaveVersion;
        root["saved_at"] = GetCurrentTimestamp();
        root["play_time_sec"] = m_playTimeSec;
        root["map_id"] = gm.Map().GetCurrentMapId();
        root["player"] = gm.Entities().SerializePlayer();
        root["world"] = gm.Entities().SerializeWorld();
        root["economy"] = gm.Economy().Serialize();
        root["quests"] = gm.Quests().Serialize();
        root["skills"] = gm.Skills().Serialize();

        fs::path dir = GetSavesDir();
        std::error_code ec;
        fs::create_directories(dir, ec);

        fs::path target = GetSlotPath(slot);
        fs::path tmpPath = target.string() + ".tmp";
        fs::path bakPath = GetBackupPath(slot);

        // 1. Write full JSON (plain in Dev, ChaCha20-Poly1305 AEAD in Shipping) to temporary file first
        {
            std::string jsonPayload = root.dump(2) + "\n";
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                std::cerr << "[SaveManager] Failed to open temp save file: " << tmpPath << "\n";
                if (!silent) gm.AddToast(gm.Data().GetText("toast.save_failed"), RED, 2.5f);
                return false;
            }
            if (m_encryptSaves) {
                std::vector<uint8_t> sealed;
                if (!AssetPackVfs::SealSaveJson(jsonPayload, slot, sealed)) {
                    std::cerr << "[SaveManager] Failed to seal encrypted save file: " << tmpPath << "\n";
                    if (!silent) gm.AddToast(gm.Data().GetText("toast.save_failed"), RED, 2.5f);
                    return false;
                }
                out.write(reinterpret_cast<const char*>(sealed.data()), static_cast<std::streamsize>(sealed.size()));
            } else {
                out.write(jsonPayload.data(), static_cast<std::streamsize>(jsonPayload.size()));
            }
            out.flush();
            if (!out.good()) {
                std::cerr << "[SaveManager] Failed to write temp save file: " << tmpPath << "\n";
                if (!silent) gm.AddToast(gm.Data().GetText("toast.save_failed"), RED, 2.5f);
                return false;
            }
        }

        // 2. Backup existing primary save file before replacing
        if (fs::exists(target, ec)) {
            fs::copy_file(target, bakPath, fs::copy_options::overwrite_existing, ec);
        }

        // 3. Atomic swap (.tmp -> target)
        ec.clear();
        fs::rename(tmpPath, target, ec);
        if (ec) {
            // Fallback for filesystems where rename does not replace existing target
            fs::remove(target, ec);
            ec.clear();
            fs::rename(tmpPath, target, ec);
            if (ec) {
                std::cerr << "[SaveManager] Failed to finalize save file: " << ec.message() << "\n";
                if (!silent) gm.AddToast(gm.Data().GetText("toast.save_failed"), RED, 2.5f);
                return false;
            }
        }

        if (slot >= 1 && slot <= kMaxDynamicSlots) {
            m_activeSlot = slot;
        }
        if (!silent) {
            gm.AddToast(gm.Data().FormatText("toast.game_saved", {std::to_string(slot)}), LIME, 2.4f);
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[SaveManager] SaveGame exception: " << e.what() << "\n";
        if (!silent) gm.AddToast(gm.Data().GetText("toast.save_failed"), RED, 2.5f);
        return false;
    }
}

bool SaveManager::LoadGame(int slot, bool silent) {
    auto& gm = GameManager::Get();
    fs::path primary = GetSlotPath(slot);
    fs::path backup = GetBackupPath(slot);

    auto tryReadJson = [&](const fs::path& p, json& outJson) -> bool {
        std::error_code ec;
        if (!fs::exists(p, ec)) return false;
        std::ifstream in(p, std::ios::binary | std::ios::ate);
        if (!in.is_open()) return false;
        std::streamoff sz = in.tellg();
        if (sz <= 0) return false;
        in.seekg(0, std::ios::beg);
        std::vector<uint8_t> raw(static_cast<size_t>(sz));
        in.read(reinterpret_cast<char*>(raw.data()), sz);
        if (!in.good()) return false;
        try {
            if (AssetPackVfs::IsEncryptedSaveBlob(raw)) {
                std::string plain;
                if (!AssetPackVfs::OpenSaveJson(raw, slot, plain)) return false;
                outJson = json::parse(plain);
                return outJson.is_object();
            }
#ifdef JANGBAEK_SHIPPING_BUILD
            // In shipping builds with save encryption enforced, reject forged plaintext JSON saves
            if (m_encryptSaves) return false;
#endif
            outJson = json::parse(raw.begin(), raw.end());
            return outJson.is_object();
        } catch (...) {
            return false;
        }
    };

    json root;
    if (!tryReadJson(primary, root)) {
        if (!tryReadJson(backup, root)) {
            if (!silent) gm.AddToast(gm.Data().GetText("toast.no_save_file"), ORANGE, 2.4f);
            return false;
        }
        std::cout << "[SaveManager] Primary save unreadable; recovered from backup: " << backup << "\n";
    }

    try {
        // Restore state in strict dependency order without triggering intermediate auto-saves
        bool prevAuto = m_autoSaveEnabled;
        m_autoSaveEnabled = false;

        gm.Combat().ClearTransientEffects();
        gm.UI().CloseAllPanels();

        // 1. Economy first (equipped weapon/armor needed for player stat recalculation)
        if (root.contains("economy")) {
            gm.Economy().Deserialize(root.at("economy"));
        } else {
            gm.Economy().Reset();
        }

        // 2. Quests (ID-keyed restoration; newly added quests stay NotStarted)
        if (root.contains("quests")) {
            gm.Quests().Deserialize(root.at("quests"));
        } else {
            gm.Quests().Reset();
        }

        // 3. World flags before ChangeMap so Boss defeated state is respected
        gm.Entities().ResetPlayerFromSpec();
        if (root.contains("world")) {
            gm.Entities().DeserializeWorld(root.at("world"));
        }

        // 4. Resolve map (fallback to player start map if saved map was removed)
        const auto& pSpec = gm.Data().GetPlayerSpec();
        std::string mapId = root.value("map_id", pSpec.startMap);
        if (!gm.Data().GetMapSpec(mapId)) {
            mapId = pSpec.startMap;
        }
        if (!gm.ChangeMap(mapId, pSpec.startTileX, pSpec.startTileY, false)) {
            m_autoSaveEnabled = prevAuto;
            return false;
        }

        // 5. Restore player position, facing, level, exp, hp, mp, energy & derived stats
        if (root.contains("player")) {
            gm.Entities().DeserializePlayer(root.at("player"));
        }

        // 6. Restore skill slots, equipped skills & unlocks (backward-compatible fallback)
        if (root.contains("skills")) {
            gm.Skills().Deserialize(root.at("skills"));
        } else {
            gm.Skills().Reset();
            gm.Skills().RefreshUnlocksForLevel(gm.Entities().GetPlayer().level, false);
        }

        m_playTimeSec = root.value("play_time_sec", 0.0f);
        if (slot >= 1 && slot <= kMaxDynamicSlots) {
            m_activeSlot = slot;
        }
        gm.SnapCameraToPlayer();
        gm.SetScreen(GameScreen::Playing);
        m_autoSaveEnabled = prevAuto;

        if (!silent) {
            gm.AddToast(gm.Data().FormatText("toast.game_loaded", {std::to_string(slot)}), SKYBLUE, 2.6f);
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[SaveManager] LoadGame exception: " << e.what() << "\n";
        m_autoSaveEnabled = true;
        return false;
    }
}

bool SaveManager::DeleteSave(int slot) {
    std::error_code ec;
    bool removed = false;
    if (fs::remove(GetSlotPath(slot), ec)) removed = true;
    fs::remove(GetBackupPath(slot), ec);
    fs::remove(GetSlotPath(slot).string() + ".tmp", ec);
    return removed;
}
