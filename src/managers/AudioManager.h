#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <raylib.h>
#include <cstdint>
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

    // Runtime volume controls (0.0 .. 1.0)
    void SetMasterVolumeLevel(float v);
    void SetBgmVolumeLevel(float v);
    void SetSfxVolumeLevel(float v);
    float GetMasterVolumeLevel() const { return m_masterVolume; }
    float GetBgmVolumeLevel() const { return m_bgmVolume; }
    float GetSfxVolumeLevel() const { return m_sfxVolume; }

    // Inspection API (used by smoke tests & F9/F10 debug tools)
    bool IsAudioDeviceActive() const { return m_audioDeviceReady; }
    const std::string& GetActiveRuleId() const { return m_activeRuleId; }
    const std::string& GetActiveTrackId() const { return m_activeTrackId; }
    size_t GetPreloadedTrackCount() const { return m_musicPool.size(); }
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

    void PreloadStreamsFromConfig();
    void UnloadAllStreams();
    void ApplyBgmDecision(const AudioBgmDecision& decision);
    float ComputeTrackGain(const std::string& trackId) const;
    void RefreshActiveStreamVolumes();

    bool m_audioDeviceReady = false;
    bool m_ownsAudioDevice = false;
    int m_missingFileCount = 0;

    float m_masterVolume = 0.8f;
    float m_bgmVolume = 0.7f;
    float m_sfxVolume = 0.85f;

    std::unordered_map<std::string, LoadedMusicEntry> m_musicPool;

    std::string m_activeRuleId;
    std::string m_activeTrackId;
    std::string m_outgoingTrackId;
    float m_fadeTimer = 0.0f;
    float m_fadeDuration = 0.0f;
};
