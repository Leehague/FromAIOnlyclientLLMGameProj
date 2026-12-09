#pragma once

#include "core/IManager.h"
#include <filesystem>
#include <string>

struct SaveSlotSummary {
    int slot = 1;
    bool exists = false;
    std::string savedAt;
    std::string playerName;
    int level = 1;
    std::string mapId;
    std::string mapName;
    float playTimeSec = 0.0f;
};

// JSON-based client-only persistence manager using Memento / Snapshot pattern
// with atomic file writes (.tmp -> .bak -> rename) and backup fallback.
class SaveManager : public IManager {
public:
    static constexpr int kSaveVersion = 1;
    static constexpr int kMaxManualSlots = 3;
    static constexpr int kMaxDynamicSlots = 20;

    const char* GetName() const override { return "SaveManager"; }
    bool Init() override;
    void Update(float dt) override;
    void Render() override {}
    void Shutdown() override {}

    bool HasSaveFile(int slot = 1) const;
    bool HasAnySaveFile(int maxSlots = kMaxDynamicSlots) const;
    int FindNextEmptySlot(int minSlot = 1, int maxSlot = kMaxDynamicSlots) const;
    int SelectNewJourneySlot();
    int GetActiveSlot() const { return m_activeSlot; }
    void SetActiveSlot(int slot);
    int GetVisibleSlotCount() const;
    int GetMostRecentSlot() const;
    SaveSlotSummary GetSlotSummary(int slot) const;
    bool SaveGame(int slot = 0, bool silent = false);
    bool LoadGame(int slot = 1, bool silent = false);
    bool DeleteSave(int slot = 1);

    void SetAutoSaveEnabled(bool enabled) { m_autoSaveEnabled = enabled; }
    bool IsAutoSaveEnabled() const { return m_autoSaveEnabled; }
    void SetSaveEncryptionEnabled(bool enabled) { m_encryptSaves = enabled; }
    bool IsSaveEncryptionEnabled() const { return m_encryptSaves; }
    void TriggerAutoSave();

    float GetPlayTimeSec() const { return m_playTimeSec; }
    void ResetPlayTime() { m_playTimeSec = 0.0f; }

private:
    std::filesystem::path GetSavesDir() const;
    std::filesystem::path GetSlotPath(int slot) const;
    std::filesystem::path GetBackupPath(int slot) const;
    std::string GetCurrentTimestamp() const;

    int m_activeSlot = 1;
    bool m_autoSaveEnabled = true;
    bool m_encryptSaves = false;
    float m_playTimeSec = 0.0f;
    float m_manualSaveCooldown = 0.0f;
};
