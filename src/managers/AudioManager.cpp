#include "managers/AudioManager.h"
#include "managers/DataManager.h"
#include "managers/MapManager.h"
#include "managers/EntityManager.h"
#include "managers/QuestManager.h"
#include "core/GameManager.h"

#include <algorithm>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;

namespace {

std::string ScreenToName(GameScreen s) {
    switch (s) {
        case GameScreen::Title:    return "title";
        case GameScreen::Playing:  return "playing";
        case GameScreen::GameOver: return "gameover";
        case GameScreen::Victory:  return "victory";
        default:                   return "playing";
    }
}

bool ContainsString(const std::vector<std::string>& list, const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

} // namespace

bool AudioManager::Init() {
    auto& gm = GameManager::Get();
    const auto& cfg = gm.Data().GetAudioConfig();
    m_masterVolume = cfg.defaults.masterVolume;
    m_bgmVolume = cfg.defaults.bgmVolume;
    m_sfxVolume = cfg.defaults.sfxVolume;

    m_activeRuleId.clear();
    m_activeTrackId.clear();
    m_outgoingTrackId.clear();
    m_fadeTimer = 0.0f;
    m_fadeDuration = 0.0f;

    // Skip opening OS audio hardware in headless RL or automated smoke-test mode,
    // while still validating disk files and running the full BGM routing state machine.
    const bool enableAudioHardware = !gm.IsHeadless() && !gm.IsSmokeTest();
    if (enableAudioHardware) {
        if (!IsAudioDeviceReady()) {
            InitAudioDevice();
            if (IsAudioDeviceReady()) {
                m_ownsAudioDevice = true;
            }
        }
        m_audioDeviceReady = IsAudioDeviceReady();
        if (m_audioDeviceReady) {
            SetMasterVolume(m_masterVolume);
        } else {
            std::cerr << "[AudioManager] Audio device unavailable; continuing silently.\n";
        }
    } else {
        m_audioDeviceReady = false;
    }

    PreloadStreamsFromConfig();

    if (!gm.IsHeadless()) {
        std::cout << "[AudioManager] Configured " << cfg.tracks.size() << " audio tracks & "
                  << cfg.routing.size() << " BGM routing rules (preloaded=" << m_musicPool.size()
                  << ", missing=" << m_missingFileCount
                  << ", hw=" << (m_audioDeviceReady ? "on" : "silent") << ")\n";
    }
    return true;
}

void AudioManager::PreloadStreamsFromConfig() {
    auto& gm = GameManager::Get();
    const auto& cfg = gm.Data().GetAudioConfig();
    const auto& vfs = gm.Vfs();
    m_missingFileCount = 0;

    for (const auto& track : cfg.tracks) {
        if (track.category != "bgm" && track.category != "ambient") continue;
        std::string normPath = AssetPackVfs::NormalizeRelPath(track.path);
        if (!vfs.Exists(normPath)) {
            ++m_missingFileCount;
            std::cerr << "[AudioManager] Missing audio file for track '" << track.id << "': " << normPath << "\n";
            continue;
        }
        if (!m_audioDeviceReady) {
            continue;
        }
        auto it = m_musicPool.find(track.id);
        if (it != m_musicPool.end() && it->second.valid && it->second.resolvedPath == normPath) {
            it->second.baseVolume = track.volume;
            it->second.loop = track.loop;
            it->second.music.looping = track.loop;
            continue;
        }
        if (it != m_musicPool.end() && it->second.valid) {
            StopMusicStream(it->second.music);
            UnloadMusicStream(it->second.music);
            m_musicPool.erase(it);
        }

        auto rawBuf = std::make_shared<std::vector<uint8_t>>();
        if (!vfs.ReadBytes(normPath, *rawBuf) || rawBuf->empty()) {
            ++m_missingFileCount;
            std::cerr << "[AudioManager] Failed to read audio bytes '" << track.id << "': " << normPath << "\n";
            continue;
        }
        std::string ext = fs::path(normPath).extension().string();
        if (ext.empty()) ext = ".ogg";
        Music mus = LoadMusicStreamFromMemory(ext.c_str(), rawBuf->data(), static_cast<int>(rawBuf->size()));
        if (mus.stream.buffer != nullptr) {
            mus.looping = track.loop;
            LoadedMusicEntry entry;
            entry.music = mus;
            entry.resolvedPath = normPath;
            entry.rawBuffer = std::move(rawBuf);
            entry.baseVolume = track.volume;
            entry.loop = track.loop;
            entry.valid = true;
            m_musicPool[track.id] = std::move(entry);
        } else {
            ++m_missingFileCount;
            std::cerr << "[AudioManager] Failed to preload music stream '" << track.id << "': " << normPath << "\n";
        }
    }
}

void AudioManager::UnloadAllStreams() {
    if (m_audioDeviceReady) {
        for (auto& kv : m_musicPool) {
            if (kv.second.valid) {
                StopMusicStream(kv.second.music);
                UnloadMusicStream(kv.second.music);
            }
        }
    }
    m_musicPool.clear();
    m_activeRuleId.clear();
    m_activeTrackId.clear();
    m_outgoingTrackId.clear();
    m_fadeTimer = 0.0f;
    m_fadeDuration = 0.0f;
}

void AudioManager::Shutdown() {
    UnloadAllStreams();
    if (m_ownsAudioDevice && IsAudioDeviceReady()) {
        CloseAudioDevice();
    }
    m_ownsAudioDevice = false;
    m_audioDeviceReady = false;
}

bool AudioManager::ReloadFromData() {
    auto& gm = GameManager::Get();
    const auto& cfg = gm.Data().GetAudioConfig();

    // Unload streams whose track IDs were removed or paths changed
    if (m_audioDeviceReady) {
        for (auto it = m_musicPool.begin(); it != m_musicPool.end();) {
            const AudioTrackSpec* spec = gm.Data().GetAudioTrack(it->first);
            if (!spec || AssetPackVfs::NormalizeRelPath(spec->path) != it->second.resolvedPath) {
                if (it->first == m_activeTrackId) m_activeTrackId.clear();
                if (it->first == m_outgoingTrackId) m_outgoingTrackId.clear();
                if (it->second.valid) {
                    StopMusicStream(it->second.music);
                    UnloadMusicStream(it->second.music);
                }
                it = m_musicPool.erase(it);
            } else {
                ++it;
            }
        }
    }

    m_masterVolume = cfg.defaults.masterVolume;
    m_bgmVolume = cfg.defaults.bgmVolume;
    m_sfxVolume = cfg.defaults.sfxVolume;
    if (m_audioDeviceReady) {
        SetMasterVolume(m_masterVolume);
    }

    PreloadStreamsFromConfig();
    SyncBgmImmediate();
    return true;
}

AudioBgmDecision AudioManager::EvaluateDesiredBgm() const {
    auto& gm = GameManager::Get();
    const auto& cfg = gm.Data().GetAudioConfig();
    const std::string curScreen = ScreenToName(gm.GetScreen());
    const std::string& curMap = gm.Map().GetCurrentMapId();
    const auto& quests = gm.Quests();
    const auto& entities = gm.Entities();

    // 1. Evaluate explicit priority-sorted routing rules from data/audio.json
    for (const auto& rule : cfg.routing) {
        if (!rule.enabled) continue;
        if (rule.screen != "any" && rule.screen != curScreen) continue;
        if (!rule.mapIds.empty() && !ContainsString(rule.mapIds, curMap)) continue;

        bool matched = false;
        if (rule.condition == "captain_alerted") {
            bool flagOk = rule.worldFlag.empty() || quests.HasWorldFlag(rule.worldFlag);
            matched = flagOk && entities.IsCaptainAlertActive(rule.targetMonsterId);
        } else if (rule.condition == "guard_chasing") {
            bool flagOk = rule.worldFlag.empty() || quests.HasWorldFlag(rule.worldFlag);
            matched = flagOk && entities.HasChasingGuard();
        } else if (rule.condition == "world_flag") {
            matched = !rule.worldFlag.empty() && quests.HasWorldFlag(rule.worldFlag);
        } else if (rule.condition == "world_flag_absent") {
            matched = !rule.worldFlag.empty() && !quests.HasWorldFlag(rule.worldFlag);
        } else if (rule.condition == "boss_active") {
            matched = entities.IsBossAliveOnCurrentMap(rule.targetMonsterId);
        } else if (rule.condition == "screen") {
            matched = true;
        } else if (rule.condition == "map_default") {
            matched = true;
        }

        if (matched) {
            return AudioBgmDecision{rule.id, rule.trackId, rule.transitionSec};
        }
    }

    // 2. Automatic metadata fallback using tracks[].target_type & target_ids
    if (gm.GetScreen() == GameScreen::Playing) {
        // Boss-specific metadata tracks first
        for (const auto& tr : cfg.tracks) {
            if (tr.category != "bgm" || tr.targetType != "boss") continue;
            for (const auto& bid : tr.targetIds) {
                if (entities.IsBossAliveOnCurrentMap(bid)) {
                    return AudioBgmDecision{"meta_boss:" + bid, tr.id, 0.0f};
                }
            }
        }
        // Map-specific metadata tracks next
        for (const auto& tr : cfg.tracks) {
            if (tr.category != "bgm" || tr.targetType != "map") continue;
            if (ContainsString(tr.targetIds, curMap)) {
                return AudioBgmDecision{"meta_map:" + curMap, tr.id, cfg.defaults.bgmFadeSec};
            }
        }
    }

    // Screen/state fallback tracks (e.g. title, gameover, victory)
    for (const auto& tr : cfg.tracks) {
        if (tr.category != "bgm" || tr.targetType != "state") continue;
        if (ContainsString(tr.targetIds, curScreen)) {
            return AudioBgmDecision{"meta_state:" + curScreen, tr.id, cfg.defaults.bgmFadeSec};
        }
    }

    return AudioBgmDecision{"", "", cfg.defaults.bgmFadeSec};
}

float AudioManager::ComputeTrackGain(const std::string& trackId) const {
    if (trackId.empty()) return 0.0f;
    auto it = m_musicPool.find(trackId);
    float trackVol = (it != m_musicPool.end()) ? it->second.baseVolume : 0.8f;
    return std::clamp(m_bgmVolume * trackVol, 0.0f, 1.0f);
}

void AudioManager::ApplyBgmDecision(const AudioBgmDecision& decision) {
    m_activeRuleId = decision.ruleId;

    // Seamless continuation if the resolved audio track is unchanged!
    if (decision.trackId == m_activeTrackId) {
        if (m_audioDeviceReady && !m_activeTrackId.empty()) {
            auto it = m_musicPool.find(m_activeTrackId);
            if (it != m_musicPool.end() && it->second.valid && !IsMusicStreamPlaying(it->second.music)) {
                SetMusicVolume(it->second.music, ComputeTrackGain(m_activeTrackId));
                PlayMusicStream(it->second.music);
                UpdateMusicStream(it->second.music);
            }
        }
        return;
    }

    const bool instantSwitch = (decision.transitionSec <= 0.01f);

    if (!m_audioDeviceReady) {
        m_outgoingTrackId.clear();
        m_activeTrackId = decision.trackId;
        m_fadeTimer = 0.0f;
        m_fadeDuration = 0.0f;
        return;
    }

    // Stop any previous outgoing track cleanly
    if (!m_outgoingTrackId.empty() && m_outgoingTrackId != decision.trackId) {
        auto outIt = m_musicPool.find(m_outgoingTrackId);
        if (outIt != m_musicPool.end() && outIt->second.valid) {
            StopMusicStream(outIt->second.music);
        }
        m_outgoingTrackId.clear();
    }

    if (instantSwitch) {
        // ZERO-DELAY CUT: immediately stop old track and pump first buffer of preloaded new track!
        if (!m_activeTrackId.empty()) {
            auto prevIt = m_musicPool.find(m_activeTrackId);
            if (prevIt != m_musicPool.end() && prevIt->second.valid) {
                StopMusicStream(prevIt->second.music);
            }
        }
        m_activeTrackId = decision.trackId;
        m_fadeTimer = 0.0f;
        m_fadeDuration = 0.0f;

        if (!m_activeTrackId.empty()) {
            auto nextIt = m_musicPool.find(m_activeTrackId);
            if (nextIt != m_musicPool.end() && nextIt->second.valid) {
                StopMusicStream(nextIt->second.music);
                SeekMusicStream(nextIt->second.music, 0.0f);
                SetMusicVolume(nextIt->second.music, ComputeTrackGain(m_activeTrackId));
                PlayMusicStream(nextIt->second.music);
                UpdateMusicStream(nextIt->second.music);
            }
        }
    } else {
        // PARALLEL CROSSFADE (zero silent gap): keep outgoing playing while ramping incoming up
        m_outgoingTrackId = m_activeTrackId;
        m_activeTrackId = decision.trackId;
        m_fadeDuration = decision.transitionSec;
        m_fadeTimer = 0.0f;

        if (!m_activeTrackId.empty()) {
            auto nextIt = m_musicPool.find(m_activeTrackId);
            if (nextIt != m_musicPool.end() && nextIt->second.valid) {
                if (!IsMusicStreamPlaying(nextIt->second.music)) {
                    SeekMusicStream(nextIt->second.music, 0.0f);
                    PlayMusicStream(nextIt->second.music);
                }
                SetMusicVolume(nextIt->second.music, 0.001f);
                UpdateMusicStream(nextIt->second.music);
            }
        }
    }
}

void AudioManager::SyncBgmImmediate() {
    AudioBgmDecision decision = EvaluateDesiredBgm();
    ApplyBgmDecision(decision);
}

void AudioManager::Update(float dt) {
    // 1. Re-evaluate BGM state every frame (fast O(N_rules) check)
    AudioBgmDecision decision = EvaluateDesiredBgm();
    ApplyBgmDecision(decision);

    if (!m_audioDeviceReady) return;

    // 2. Advance parallel crossfade if active
    if (m_fadeDuration > 0.0f) {
        m_fadeTimer += dt;
        float t = std::clamp(m_fadeTimer / m_fadeDuration, 0.0f, 1.0f);

        if (!m_outgoingTrackId.empty()) {
            auto outIt = m_musicPool.find(m_outgoingTrackId);
            if (outIt != m_musicPool.end() && outIt->second.valid) {
                SetMusicVolume(outIt->second.music, ComputeTrackGain(m_outgoingTrackId) * (1.0f - t));
                UpdateMusicStream(outIt->second.music);
                if (t >= 1.0f) {
                    StopMusicStream(outIt->second.music);
                }
            }
        }
        if (!m_activeTrackId.empty()) {
            auto inIt = m_musicPool.find(m_activeTrackId);
            if (inIt != m_musicPool.end() && inIt->second.valid) {
                SetMusicVolume(inIt->second.music, ComputeTrackGain(m_activeTrackId) * t);
                UpdateMusicStream(inIt->second.music);
            }
        }
        if (t >= 1.0f) {
            m_outgoingTrackId.clear();
            m_fadeDuration = 0.0f;
            m_fadeTimer = 0.0f;
        }
    } else if (!m_activeTrackId.empty()) {
        auto it = m_musicPool.find(m_activeTrackId);
        if (it != m_musicPool.end() && it->second.valid) {
            UpdateMusicStream(it->second.music);
        }
    }
}

void AudioManager::RefreshActiveStreamVolumes() {
    if (!m_audioDeviceReady) return;
    SetMasterVolume(m_masterVolume);
    if (m_fadeDuration <= 0.0f && !m_activeTrackId.empty()) {
        auto it = m_musicPool.find(m_activeTrackId);
        if (it != m_musicPool.end() && it->second.valid) {
            SetMusicVolume(it->second.music, ComputeTrackGain(m_activeTrackId));
        }
    }
}

void AudioManager::SetMasterVolumeLevel(float v) {
    m_masterVolume = std::clamp(v, 0.0f, 1.0f);
    RefreshActiveStreamVolumes();
}

void AudioManager::SetBgmVolumeLevel(float v) {
    m_bgmVolume = std::clamp(v, 0.0f, 1.0f);
    RefreshActiveStreamVolumes();
}

void AudioManager::SetSfxVolumeLevel(float v) {
    m_sfxVolume = std::clamp(v, 0.0f, 1.0f);
}
