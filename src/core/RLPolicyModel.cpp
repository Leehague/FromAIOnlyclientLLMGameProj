#include "core/RLPolicyModel.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>

void RLPolicyModel::Clear() {
    m_loaded = false;
    m_meta = RLModelMetadata{};
    m_obsMean.clear();
    m_obsStd.clear();
    m_obsClip = 5.0f;
    m_layers.clear();
}

bool RLPolicyModel::LoadFromFile(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return false;
    }
    try {
        nlohmann::json j;
        ifs >> j;
        return LoadFromJson(j);
    } catch (const std::exception& e) {
        std::cerr << "[RLPolicyModel] Failed to parse " << path << ": " << e.what() << "\n";
        Clear();
        return false;
    }
}

bool RLPolicyModel::LoadFromJson(const nlohmann::json& j) {
    Clear();
    if (!j.is_object() || !j.contains("layers") || !j["layers"].is_array() || j["layers"].empty()) {
        return false;
    }

    m_meta.format = j.value("format", "jangbaek_mlp_v1");
    m_meta.modelId = j.value("model_id", "unnamed");
    m_meta.arena = j.value("arena", "mindscape");
    m_meta.obsDim = j.value("obs_dim", 0);
    m_meta.actionDim = j.value("action_dim", 0);
    m_meta.activation = j.value("activation", "tanh");
    m_meta.trainingEpisodes = j.value("training_episodes", 0);
    m_meta.eloRating = j.value("elo_rating", 1200);
    m_meta.winRatePct = j.value("win_rate_pct", 50.0f);
    m_obsClip = j.value("obs_clip", 5.0f);

    if (j.contains("obs_mean") && j["obs_mean"].is_array() &&
        j.contains("obs_std") && j["obs_std"].is_array() &&
        j["obs_mean"].size() == j["obs_std"].size()) {
        m_obsMean.reserve(j["obs_mean"].size());
        m_obsStd.reserve(j["obs_std"].size());
        for (size_t i = 0; i < j["obs_mean"].size(); ++i) {
            m_obsMean.push_back(j["obs_mean"][i].get<float>());
            float s = j["obs_std"][i].get<float>();
            m_obsStd.push_back((std::abs(s) > 1e-6f) ? s : 1.0f);
        }
    }

    for (const auto& lj : j["layers"]) {
        if (!lj.is_object() || !lj.contains("weight") || !lj.contains("bias")) {
            Clear();
            return false;
        }
        const auto& wj = lj["weight"];
        const auto& bj = lj["bias"];
        if (!wj.is_array() || !bj.is_array() || wj.empty()) {
            Clear();
            return false;
        }
        RLDenseLayer layer;
        layer.outDim = static_cast<int>(wj.size());
        if (!wj[0].is_array() || wj[0].empty() || static_cast<int>(bj.size()) != layer.outDim) {
            Clear();
            return false;
        }
        layer.inDim = static_cast<int>(wj[0].size());
        layer.weights.reserve(static_cast<size_t>(layer.outDim) * static_cast<size_t>(layer.inDim));
        layer.bias.reserve(static_cast<size_t>(layer.outDim));

        for (int r = 0; r < layer.outDim; ++r) {
            if (!wj[r].is_array() || static_cast<int>(wj[r].size()) != layer.inDim) {
                Clear();
                return false;
            }
            for (int c = 0; c < layer.inDim; ++c) {
                layer.weights.push_back(wj[r][c].get<float>());
            }
            layer.bias.push_back(bj[r].get<float>());
        }
        m_layers.push_back(std::move(layer));
    }

    if (m_meta.obsDim <= 0) m_meta.obsDim = m_layers.front().inDim;
    if (m_meta.actionDim <= 0) m_meta.actionDim = m_layers.back().outDim;

    // Validate layer chain dimensions
    if (m_layers.front().inDim != m_meta.obsDim || m_layers.back().outDim != m_meta.actionDim) {
        Clear();
        return false;
    }
    for (size_t i = 1; i < m_layers.size(); ++i) {
        if (m_layers[i - 1].outDim != m_layers[i].inDim) {
            Clear();
            return false;
        }
    }

    m_loaded = true;
    return true;
}

std::vector<float> RLPolicyModel::ForwardLogits(const float* obs, int obsDim) const {
    if (!m_loaded || !obs || obsDim != m_meta.obsDim) {
        return std::vector<float>(static_cast<size_t>(std::max(1, m_meta.actionDim)), 0.0f);
    }

    std::vector<float> cur(static_cast<size_t>(obsDim));
    bool hasNorm = (static_cast<int>(m_obsMean.size()) == obsDim && static_cast<int>(m_obsStd.size()) == obsDim);
    for (int i = 0; i < obsDim; ++i) {
        float v = obs[i];
        if (hasNorm) {
            v = std::clamp((v - m_obsMean[i]) / m_obsStd[i], -m_obsClip, m_obsClip);
        }
        cur[i] = v;
    }

    const bool useRelu = (m_meta.activation == "relu");
    std::vector<float> next;

    for (size_t li = 0; li < m_layers.size(); ++li) {
        const auto& layer = m_layers[li];
        const bool isLast = (li + 1 == m_layers.size());
        next.assign(static_cast<size_t>(layer.outDim), 0.0f);

        for (int r = 0; r < layer.outDim; ++r) {
            float sum = layer.bias[r];
            const float* wRow = layer.weights.data() + static_cast<size_t>(r) * static_cast<size_t>(layer.inDim);
            for (int c = 0; c < layer.inDim; ++c) {
                sum += wRow[c] * cur[c];
            }
            if (!isLast) {
                sum = useRelu ? std::max(0.0f, sum) : std::tanh(sum);
            }
            next[r] = sum;
        }
        cur.swap(next);
    }

    return cur;
}

std::vector<float> RLPolicyModel::ComputeMaskedProbabilities(const float* obs, int obsDim,
                                                             const bool* actionMask, int actionDim,
                                                             float temperature) const {
    std::vector<float> probs(static_cast<size_t>(std::max(0, actionDim)), 0.0f);
    if (!m_loaded || actionDim <= 0) return probs;
    std::vector<float> logits = ForwardLogits(obs, obsDim);
    int n = std::min(actionDim, static_cast<int>(logits.size()));
    if (n <= 0) return probs;

    bool anyValid = false;
    for (int i = 0; i < n; ++i) {
        if (!actionMask || actionMask[i]) {
            anyValid = true;
            break;
        }
    }
    float maxLogit = -std::numeric_limits<float>::infinity();
    for (int i = 0; i < n; ++i) {
        if (anyValid && actionMask && !actionMask[i]) continue;
        maxLogit = std::max(maxLogit, logits[i]);
    }
    float invT = 1.0f / std::max(1e-4f, temperature);
    float sumExp = 0.0f;
    for (int i = 0; i < n; ++i) {
        if (anyValid && actionMask && !actionMask[i]) continue;
        float e = std::exp(std::clamp((logits[i] - maxLogit) * invT, -40.0f, 0.0f));
        probs[static_cast<size_t>(i)] = e;
        sumExp += e;
    }
    if (sumExp > 0.0f) {
        for (int i = 0; i < n; ++i) probs[static_cast<size_t>(i)] /= sumExp;
    }
    return probs;
}

int RLPolicyModel::SelectAction(const float* obs, int obsDim, const bool* actionMask, int actionDim,
                                float temperature) const {
    if (!m_loaded || actionDim <= 0) return 0;
    std::vector<float> logits = ForwardLogits(obs, obsDim);
    int n = std::min(actionDim, static_cast<int>(logits.size()));
    if (n <= 0) return 0;

    bool anyValid = false;
    for (int i = 0; i < n; ++i) {
        if (!actionMask || actionMask[i]) {
            anyValid = true;
            break;
        }
    }

    // Greedy argmax when temperature <= 1e-4
    if (temperature <= 1e-4f) {
        int bestIdx = 0;
        float bestVal = -std::numeric_limits<float>::infinity();
        for (int i = 0; i < n; ++i) {
            if (anyValid && actionMask && !actionMask[i]) continue;
            if (logits[i] > bestVal) {
                bestVal = logits[i];
                bestIdx = i;
            }
        }
        return bestIdx;
    }

    // Numerically stable temperature-scaled softmax sampling
    float maxLogit = -std::numeric_limits<float>::infinity();
    for (int i = 0; i < n; ++i) {
        if (anyValid && actionMask && !actionMask[i]) continue;
        maxLogit = std::max(maxLogit, logits[i]);
    }

    std::vector<float> probs(static_cast<size_t>(n), 0.0f);
    float sumExp = 0.0f;
    float invT = 1.0f / std::max(1e-4f, temperature);
    for (int i = 0; i < n; ++i) {
        if (anyValid && actionMask && !actionMask[i]) continue;
        float e = std::exp(std::clamp((logits[i] - maxLogit) * invT, -40.0f, 0.0f));
        probs[i] = e;
        sumExp += e;
    }
    if (sumExp <= 0.0f) return 0;

    static thread_local std::mt19937 rng(std::random_device{}());
    std::uniform_real_distribution<float> dist(0.0f, sumExp);
    float r = dist(rng);
    float accum = 0.0f;
    int lastValid = 0;
    for (int i = 0; i < n; ++i) {
        if (anyValid && actionMask && !actionMask[i]) continue;
        lastValid = i;
        accum += probs[i];
        if (r <= accum) return i;
    }
    return lastValid;
}
