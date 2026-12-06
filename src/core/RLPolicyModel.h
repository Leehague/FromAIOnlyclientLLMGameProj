#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

struct RLModelMetadata {
    std::string format;
    std::string modelId;
    std::string arena;
    int obsDim = 0;
    int actionDim = 0;
    std::string activation = "tanh";
    int trainingEpisodes = 0;
    int eloRating = 1200;
    float winRatePct = 50.0f;
};

struct RLDenseLayer {
    int inDim = 0;
    int outDim = 0;
    std::vector<float> weights; // Row-major [outDim * inDim]
    std::vector<float> bias;    // [outDim]
};

// Pure C++17 MLP Inference Engine (zero external ML runtime dependencies).
// Loads exported PyTorch MaskablePPO policy weights from data/rl_models/*.json
// and executes masked forward inference in <5 microseconds on CPU.
class RLPolicyModel {
public:
    bool LoadFromFile(const std::string& path);
    bool LoadFromJson(const nlohmann::json& j);
    void Clear();

    bool IsLoaded() const { return m_loaded; }
    int ObsDim() const { return m_meta.obsDim; }
    int ActionDim() const { return m_meta.actionDim; }
    const RLModelMetadata& Metadata() const { return m_meta; }

    std::vector<float> ForwardLogits(const float* obs, int obsDim) const;
    std::vector<float> ComputeMaskedProbabilities(const float* obs, int obsDim,
                                                  const bool* actionMask, int actionDim,
                                                  float temperature = 1.0f) const;

    // Selects a discrete action respecting boolean actionMask.
    // temperature <= 0.0001f -> deterministic greedy argmax over valid actions.
    // temperature >  0.0001f -> temperature-scaled softmax sampling over valid actions.
    int SelectAction(const float* obs, int obsDim, const bool* actionMask, int actionDim,
                     float temperature = 0.0f) const;

private:
    bool m_loaded = false;
    RLModelMetadata m_meta;
    std::vector<float> m_obsMean;
    std::vector<float> m_obsStd;
    float m_obsClip = 5.0f;
    std::vector<RLDenseLayer> m_layers;
};
