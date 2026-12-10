#include "managers/AudioManager.h"
#include "managers/DataManager.h"
#include "managers/MapManager.h"
#include "managers/EntityManager.h"
#include "managers/QuestManager.h"
#include "core/GameManager.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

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
    m_uiSfxVolume = cfg.defaults.uiSfxVolume;
    m_masterMuted = false;
    m_bgmMuted = false;
    m_sfxMuted = false;
    m_uiSfxMuted = false;

    if (!gm.IsHeadless() && !gm.IsSmokeTest()) {
        LoadUserSettings();
    }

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
            SetMasterVolume(m_masterMuted ? 0.0f : m_masterVolume);
        } else {
            std::cerr << "[AudioManager] Audio device unavailable; continuing silently.\n";
        }
    } else {
        m_audioDeviceReady = false;
    }

    PreloadStreamsFromConfig();

    if (!gm.IsHeadless()) {
        std::cout << "[AudioManager] Configured " << cfg.tracks.size() << " audio tracks & "
                  << cfg.routing.size() << " BGM routing rules (bgm_preloaded=" << m_musicPool.size()
                  << ", sfx_preloaded=" << m_sfxPool.size()
                  << ", sfx_groups=" << m_sfxGroups.size()
                  << ", missing=" << m_missingFileCount
                  << ", hw=" << (m_audioDeviceReady ? "on" : "silent") << ")\n";
    }
    return true;
}

void AudioManager::UnloadSfxEntry(LoadedSfxEntry& entry) {
    if (m_audioDeviceReady && entry.valid) {
        for (Sound& alias : entry.aliases) {
            StopSound(alias);
            UnloadSoundAlias(alias);
        }
        StopSound(entry.baseSound);
        UnloadSound(entry.baseSound);
    }
    entry.aliases.clear();
    entry.valid = false;
}

void AudioManager::PreloadStreamsFromConfig() {
    auto& gm = GameManager::Get();
    const auto& cfg = gm.Data().GetAudioConfig();
    const auto& vfs = gm.Vfs();
    m_missingFileCount = 0;
    m_sfxGroups.clear();

    for (const auto& track : cfg.tracks) {
        std::string normPath = AssetPackVfs::NormalizeRelPath(track.path);

        if (track.category == "sfx") {
            if (!vfs.Exists(normPath)) {
                ++m_missingFileCount;
                std::cerr << "[AudioManager] Missing SFX file for track '" << track.id << "': " << normPath << "\n";
                continue;
            }
            m_sfxGroups[track.id].push_back(track.id);
            if (!track.variantOf.empty() && track.variantOf != track.id) {
                m_sfxGroups[track.variantOf].push_back(track.id);
            }
            if (!m_audioDeviceReady) {
                continue;
            }
            const bool trackIsUiBus = (track.bus == "ui" || track.targetType == "ui");
            auto it = m_sfxPool.find(track.id);
            if (it != m_sfxPool.end() && it->second.valid && it->second.resolvedPath == normPath) {
                it->second.baseVolume = track.volume;
                it->second.pitchMin = track.pitchMin;
                it->second.pitchMax = track.pitchMax;
                it->second.cooldownSec = track.cooldownSec;
                it->second.isUiBus = trackIsUiBus;
                continue;
            }
            if (it != m_sfxPool.end()) {
                UnloadSfxEntry(it->second);
                m_sfxPool.erase(it);
            }

            std::vector<uint8_t> rawBuf;
            if (!vfs.ReadBytes(normPath, rawBuf) || rawBuf.empty()) {
                ++m_missingFileCount;
                std::cerr << "[AudioManager] Failed to read SFX bytes '" << track.id << "': " << normPath << "\n";
                continue;
            }
            std::string ext = fs::path(normPath).extension().string();
            if (ext.empty()) ext = ".wav";
            Wave wave = LoadWaveFromMemory(ext.c_str(), rawBuf.data(), static_cast<int>(rawBuf.size()));
            if (wave.data == nullptr || wave.frameCount == 0) {
                ++m_missingFileCount;
                std::cerr << "[AudioManager] Failed to decode SFX wave '" << track.id << "': " << normPath << "\n";
                continue;
            }
            Sound snd = LoadSoundFromWave(wave);
            UnloadWave(wave);
            if (snd.stream.buffer != nullptr) {
                LoadedSfxEntry entry;
                entry.baseSound = snd;
                entry.resolvedPath = normPath;
                entry.baseVolume = track.volume;
                entry.pitchMin = track.pitchMin;
                entry.pitchMax = track.pitchMax;
                entry.cooldownSec = track.cooldownSec;
                entry.maxVoices = std::clamp(track.maxVoices, 1, 8);
                entry.isUiBus = trackIsUiBus;
                entry.aliases.reserve(static_cast<size_t>(std::max(0, entry.maxVoices - 1)));
                for (int v = 1; v < entry.maxVoices; ++v) {
                    Sound al = LoadSoundAlias(entry.baseSound);
                    if (al.stream.buffer != nullptr) {
                        entry.aliases.push_back(al);
                    }
                }
                entry.valid = true;
                m_sfxPool[track.id] = std::move(entry);
            } else {
                ++m_missingFileCount;
                std::cerr << "[AudioManager] Failed to load SFX sound '" << track.id << "': " << normPath << "\n";
            }
            continue;
        }

        if (track.category != "bgm" && track.category != "ambient") continue;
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
    for (auto& kv : m_sfxPool) {
        UnloadSfxEntry(kv.second);
    }
    m_musicPool.clear();
    m_sfxPool.clear();
    m_sfxGroups.clear();
    m_sfxLastPlayTime.clear();
    m_lastPlayedSfxId.clear();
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

    // Unload streams & SFX whose track IDs were removed or paths changed
    if (m_audioDeviceReady) {
        for (auto it = m_musicPool.begin(); it != m_musicPool.end();) {
            const AudioTrackSpec* spec = gm.Data().GetAudioTrack(it->first);
            if (!spec || spec->category == "sfx" || AssetPackVfs::NormalizeRelPath(spec->path) != it->second.resolvedPath) {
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
        for (auto it = m_sfxPool.begin(); it != m_sfxPool.end();) {
            const AudioTrackSpec* spec = gm.Data().GetAudioTrack(it->first);
            if (!spec || spec->category != "sfx" || AssetPackVfs::NormalizeRelPath(spec->path) != it->second.resolvedPath) {
                UnloadSfxEntry(it->second);
                it = m_sfxPool.erase(it);
            } else {
                ++it;
            }
        }
    }

    m_masterVolume = cfg.defaults.masterVolume;
    m_bgmVolume = cfg.defaults.bgmVolume;
    m_sfxVolume = cfg.defaults.sfxVolume;
    m_uiSfxVolume = cfg.defaults.uiSfxVolume;
    m_masterMuted = false;
    m_bgmMuted = false;
    m_sfxMuted = false;
    m_uiSfxMuted = false;

    if (!gm.IsHeadless() && !gm.IsSmokeTest()) {
        LoadUserSettings();
    }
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
    if (m_masterMuted || m_bgmMuted) return 0.0f;
    auto it = m_musicPool.find(trackId);
    float trackVol = (it != m_musicPool.end()) ? it->second.baseVolume : 0.8f;
    return std::clamp(m_bgmVolume * trackVol, 0.0f, 1.0f);
}

float AudioManager::GetEffectiveBgmGain() const {
    if (m_masterMuted || m_bgmMuted) return 0.0f;
    return std::clamp(m_masterVolume * m_bgmVolume, 0.0f, 1.0f);
}

float AudioManager::GetEffectiveSfxGain(bool uiBus) const {
    if (m_masterMuted) return 0.0f;
    if (uiBus) {
        return m_uiSfxMuted ? 0.0f : std::clamp(m_masterVolume * m_uiSfxVolume, 0.0f, 1.0f);
    }
    return m_sfxMuted ? 0.0f : std::clamp(m_masterVolume * m_sfxVolume, 0.0f, 1.0f);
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
    m_elapsedSec += static_cast<double>(std::max(0.0f, dt));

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
    SetMasterVolume(m_masterMuted ? 0.0f : m_masterVolume);
    if (m_fadeDuration <= 0.0f && !m_activeTrackId.empty()) {
        auto it = m_musicPool.find(m_activeTrackId);
        if (it != m_musicPool.end() && it->second.valid) {
            SetMusicVolume(it->second.music, ComputeTrackGain(m_activeTrackId));
        }
    }
}

std::filesystem::path AudioManager::GetUserSettingsPath() const {
    return fs::path(GameManager::Get().GetBasePath()) / "saves" / "audio_settings.json";
}

bool AudioManager::SaveUserSettings(const std::string& overridePath) const {
    fs::path path = overridePath.empty() ? GetUserSettingsPath() : fs::path(overridePath);
    try {
        if (path.has_parent_path()) {
            std::error_code ec;
            fs::create_directories(path.parent_path(), ec);
        }
        nlohmann::json j;
        j["version"] = 1;
        j["master_volume"] = m_masterVolume;
        j["bgm_volume"] = m_bgmVolume;
        j["sfx_volume"] = m_sfxVolume;
        j["ui_sfx_volume"] = m_uiSfxVolume;
        j["master_muted"] = m_masterMuted;
        j["bgm_muted"] = m_bgmMuted;
        j["sfx_muted"] = m_sfxMuted;
        j["ui_sfx_muted"] = m_uiSfxMuted;

        fs::path tmpPath = path;
        tmpPath += ".tmp";
        {
            std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) return false;
            ofs << j.dump(2) << "\n";
            ofs.flush();
            if (!ofs.good()) return false;
        }
        std::error_code ec;
        fs::rename(tmpPath, path, ec);
        if (ec) {
            fs::copy_file(tmpPath, path, fs::copy_options::overwrite_existing, ec);
            fs::remove(tmpPath, ec);
            if (ec) return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool AudioManager::LoadUserSettings(const std::string& overridePath) {
    fs::path path = overridePath.empty() ? GetUserSettingsPath() : fs::path(overridePath);
    std::error_code ec;
    if (!fs::exists(path, ec)) return false;
    try {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) return false;
        nlohmann::json j = nlohmann::json::parse(ifs);
        if (!j.is_object()) return false;

        m_masterVolume = std::clamp(j.value("master_volume", m_masterVolume), 0.0f, 1.0f);
        m_bgmVolume = std::clamp(j.value("bgm_volume", m_bgmVolume), 0.0f, 1.0f);
        m_sfxVolume = std::clamp(j.value("sfx_volume", m_sfxVolume), 0.0f, 1.0f);
        m_uiSfxVolume = std::clamp(j.value("ui_sfx_volume", m_uiSfxVolume), 0.0f, 1.0f);
        m_masterMuted = j.value("master_muted", false);
        m_bgmMuted = j.value("bgm_muted", false);
        m_sfxMuted = j.value("sfx_muted", false);
        m_uiSfxMuted = j.value("ui_sfx_muted", false);
        RefreshActiveStreamVolumes();
        return true;
    } catch (...) {
        return false;
    }
}

void AudioManager::SetMasterVolumeLevel(float v, bool persist) {
    m_masterVolume = std::clamp(v, 0.0f, 1.0f);
    RefreshActiveStreamVolumes();
    if (persist) SaveUserSettings();
}

void AudioManager::SetBgmVolumeLevel(float v, bool persist) {
    m_bgmVolume = std::clamp(v, 0.0f, 1.0f);
    RefreshActiveStreamVolumes();
    if (persist) SaveUserSettings();
}

void AudioManager::SetSfxVolumeLevel(float v, bool persist) {
    m_sfxVolume = std::clamp(v, 0.0f, 1.0f);
    if (persist) SaveUserSettings();
}

void AudioManager::SetUiSfxVolumeLevel(float v, bool persist) {
    m_uiSfxVolume = std::clamp(v, 0.0f, 1.0f);
    if (persist) SaveUserSettings();
}

void AudioManager::SetMasterMuted(bool muted, bool persist) {
    m_masterMuted = muted;
    RefreshActiveStreamVolumes();
    if (persist) SaveUserSettings();
}

void AudioManager::SetBgmMuted(bool muted, bool persist) {
    m_bgmMuted = muted;
    RefreshActiveStreamVolumes();
    if (persist) SaveUserSettings();
}

void AudioManager::SetSfxMuted(bool muted, bool persist) {
    m_sfxMuted = muted;
    if (persist) SaveUserSettings();
}

void AudioManager::SetUiSfxMuted(bool muted, bool persist) {
    m_uiSfxMuted = muted;
    if (persist) SaveUserSettings();
}

void AudioManager::ResetVolumeSettings(bool persist) {
    const auto& d = GameManager::Get().Data().GetAudioConfig().defaults;
    m_masterVolume = d.masterVolume;
    m_bgmVolume = d.bgmVolume;
    m_sfxVolume = d.sfxVolume;
    m_uiSfxVolume = d.uiSfxVolume;
    m_masterMuted = false;
    m_bgmMuted = false;
    m_sfxMuted = false;
    m_uiSfxMuted = false;
    RefreshActiveStreamVolumes();
    if (persist) SaveUserSettings();
}

bool AudioManager::HasSfx(const std::string& idOrGroup) const {
    auto it = m_sfxGroups.find(idOrGroup);
    return it != m_sfxGroups.end() && !it->second.empty();
}

bool AudioManager::PlaySfx(const std::string& idOrGroup, float volumeScale) {
    if (idOrGroup.empty()) return false;
    auto git = m_sfxGroups.find(idOrGroup);
    if (git == m_sfxGroups.end() || git->second.empty()) {
        return false;
    }

    const auto& candidates = git->second;
    const size_t pickIdx = (candidates.size() == 1)
                               ? 0
                               : static_cast<size_t>((m_sfxRngCounter++) % static_cast<uint32_t>(candidates.size()));
    const std::string& chosenId = candidates[pickIdx];

    // Enforce per-group cooldown_sec spam guard
    float cooldown = 0.0f;
    if (const AudioTrackSpec* spec = GameManager::Get().Data().GetAudioTrack(chosenId)) {
        cooldown = spec->cooldownSec;
    }
    if (cooldown > 0.0f) {
        auto lastIt = m_sfxLastPlayTime.find(idOrGroup);
        if (lastIt != m_sfxLastPlayTime.end() && (m_elapsedSec - lastIt->second) < static_cast<double>(cooldown)) {
            return false;
        }
    }
    m_sfxLastPlayTime[idOrGroup] = m_elapsedSec;
    m_lastPlayedSfxId = chosenId;

    if (!m_audioDeviceReady) {
        return true;
    }

    auto pit = m_sfxPool.find(chosenId);
    if (pit == m_sfxPool.end() || !pit->second.valid) {
        return false;
    }

    LoadedSfxEntry& entry = pit->second;
    const size_t totalVoices = 1 + entry.aliases.size();
    Sound* chosenVoice = nullptr;
    for (size_t offset = 0; offset < totalVoices; ++offset) {
        size_t idx = (entry.nextVoiceIdx + offset) % totalVoices;
        Sound& cand = (idx == 0) ? entry.baseSound : entry.aliases[idx - 1];
        if (!IsSoundPlaying(cand)) {
            chosenVoice = &cand;
            entry.nextVoiceIdx = (idx + 1) % totalVoices;
            break;
        }
    }
    if (!chosenVoice) {
        size_t idx = entry.nextVoiceIdx % totalVoices;
        chosenVoice = (idx == 0) ? &entry.baseSound : &entry.aliases[idx - 1];
        entry.nextVoiceIdx = (idx + 1) % totalVoices;
        StopSound(*chosenVoice);
    }

    const float busGain = entry.isUiBus
                              ? (m_uiSfxMuted ? 0.0f : m_uiSfxVolume)
                              : (m_sfxMuted ? 0.0f : m_sfxVolume);
    const float vol = m_masterMuted ? 0.0f : std::clamp(busGain * entry.baseVolume * volumeScale, 0.0f, 1.0f);
    if (vol <= 0.0001f) {
        return true;
    }
    float pitch = entry.pitchMin;
    if (entry.pitchMax > entry.pitchMin + 0.0001f) {
        float u = static_cast<float>(GetRandomValue(0, 1000)) * 0.001f;
        pitch = entry.pitchMin + (entry.pitchMax - entry.pitchMin) * u;
    }
    SetSoundVolume(*chosenVoice, vol);
    SetSoundPitch(*chosenVoice, pitch);
    PlaySound(*chosenVoice);
    return true;
}
