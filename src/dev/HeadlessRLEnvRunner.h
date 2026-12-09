#pragma once

class GameManager;

// Headless CPU-only JSONL Reinforcement Learning bridge (--rl-env).
// Used offline by tools/rl_env/ (Track A Balance QA, Track B In-Game PPO, Track C MAP-Elites).
// Isolated under src/dev/ so shipping builds can strip it via
// CMake option -DJANGBAEK_ENABLE_RL_ENV=OFF while keeping pure-C++ RLPolicyModel inference.
class HeadlessRLEnvRunner {
public:
    static int Run(GameManager& gm);
};
