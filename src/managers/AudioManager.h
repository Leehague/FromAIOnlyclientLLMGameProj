#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <raylib.h>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Data-driven Audio & Dynamic Zero-Delay BGM Routing Manager (data/audio.json)
// Preloads all BGM streams at startup so state transitions (curfew, guard chase,
// captain alert propagation, map changes) switch with sub-frame zero disk latency.
class AudioManager : public IManager {
public:
    const char* GetName() const override { return "AudioManager"; }
    bool Init() override;
    void Update(float dt) override;
    void Render() override {}
    void Shutdown() override;

    // Immediately re-evaluates game/map/alert state and switches BGM on the current frame (zero lag).
    void SyncBgmImmediate();

    // Hot-reloads data/audio.json (called by F11 Dev Hot-Reload), updates preloaded stream pool, and syncs BGM.
    bool ReloadFromData();

    // Pure rule evaluation (also safe in headless/smoke-test without an active OS audio device).
    AudioBgmDecision EvaluateDesiredBgm() const;

    // Runtime volume & mute controls (0.0 .. 1.0) — Master / BGM / Combat-Action SFX / UI-Alert SFX
    void SetMasterVolumeLevel(float v, bool persist = false);
    void SetBgmVolumeLevel(float v, bool persist = false);
    void SetSfxVolumeLevel(float v, bool persist = false);
    void SetUiSfxVolumeLevel(float v, bool persist = false);
    void SetMasterMuted(bool muted, bool persist = false);
    void SetBgmMuted(bool muted, bool persist = false);
    void SetSfxMuted(bool muted, bool persist = false);
    void SetUiSfxMuted(bool muted, bool persist = false);
    void ResetVolumeSettings(bool persist = true);

    float GetMasterVolumeLevel() const { return m_masterVolume; }
    float GetBgmVolumeLevel() const { return m_bgmVolume; }
    float GetSfxVolumeLevel() const { return m_sfxVolume; }
    float GetUiSfxVolumeLevel() const { return m_uiSfxVolume; }
    bool IsMasterMuted() const { return m_masterMuted; }
    bool IsBgmMuted() const { return m_bgmMuted; }
    bool IsSfxMuted() const { return m_sfxMuted; }
    bool IsUiSfxMuted() const { return m_uiSfxMuted; }

    float GetEffectiveBgmGain() const;
    float GetEffectiveSfxGain(bool uiBus) const;

    // User audio settings persistence (saves/audio_settings.json)
    bool SaveUserSettings(const std::string& overridePath = "") const;
    bool LoadUserSettings(const std::string& overridePath = "");

    // Data-driven SFX / UI playback (supports variant_of random groups, pitch_min..max, cooldown_sec, max_voices)
    bool PlaySfx(const std::string& idOrGroup, float volumeScale = 1.0f);
    bool HasSfx(const std::string& idOrGroup) const;

    // Inspection API (used by smoke tests & F9/F10 debug tools)
    bool IsAudioDeviceActive() const { return m_audioDeviceReady; }
    const std::string& GetActiveRuleId() const { return m_activeRuleId; }
    const std::string& GetActiveTrackId() const { return m_activeTrackId; }
    const std::string& GetLastPlayedSfxId() const { return m_lastPlayedSfxId; }
    size_t GetPreloadedTrackCount() const { return m_musicPool.size(); }
    size_t GetPreloadedSfxCount() const { return m_sfxPool.size(); }
    size_t GetSfxGroupCount() const { return m_sfxGroups.size(); }
    int GetMissingAudioFileCount() const { return m_missingFileCount; }

private:
    struct LoadedMusicEntry {
        Music music{};
        std::string resolvedPath;
        std::shared_ptr<std::vector<uint8_t>> rawBuffer; // Keeps memory alive for LoadMusicStreamFromMemory
        float baseVolume = 0.8f;
        bool loop = true;
        bool valid = false;
    };

    struct LoadedSfxEntry {
        Sound baseSound{};
        std::vector<Sound> aliases; // Zero-copy LoadSoundAlias pool for overlapping max_voices
        size_t nextVoiceIdx = 0;
        std::string resolvedPath;
        float baseVolume = 0.85f;
        float pitchMin = 1.0f;
        float pitchMax = 1.0f;
        float cooldownSec = 0.0f;
        int maxVoices = 4;
        bool isUiBus = false;
        bool valid = false;
    };

    void PreloadStreamsFromConfig();
    void UnloadAllStreams();
    void UnloadSfxEntry(LoadedSfxEntry& entry);
    void ApplyBgmDecision(const AudioBgmDecision& decision);
    float ComputeTrackGain(const std::string& trackId) const;
    void RefreshActiveStreamVolumes();
    std::filesystem::path GetUserSettingsPath() const;

    bool m_audioDeviceReady = false;
    bool m_ownsAudioDevice = false;
    int m_missingFileCount = 0;

    float m_masterVolume = 0.8f;
    float m_bgmVolume = 0.7f;
    float m_sfxVolume = 0.85f;
    float m_uiSfxVolume = 0.85f;
    bool m_masterMuted = false;
    bool m_bgmMuted = false;
    bool m_sfxMuted = false;
    bool m_uiSfxMuted = false;

    std::unordered_map<std::string, LoadedMusicEntry> m_musicPool;
    std::unordered_map<std::string, LoadedSfxEntry> m_sfxPool;
    std::unordered_map<std::string, std::vector<std::string>> m_sfxGroups;
    std::unordered_map<std::string, double> m_sfxLastPlayTime;
    double m_elapsedSec = 10.0; // Starts > max cooldown so first PlaySfx always succeeds
    uint32_t m_sfxRngCounter = 0;
    std::string m_lastPlayedSfxId;

    std::string m_activeRuleId;
    std::string m_activeTrackId;
    std::string m_outgoingTrackId;
    float m_fadeTimer = 0.0f;
    float m_fadeDuration = 0.0f;
};
