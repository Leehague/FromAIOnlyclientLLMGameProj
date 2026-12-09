#pragma once

class GameManager;

// Automated end-to-end verification runner (--smoke-test).
// Isolated under src/dev/ so shipping builds can strip it completely via
// CMake option -DJANGBAEK_ENABLE_SMOKE_TEST=OFF without touching GameManager.
class SmokeTestRunner {
public:
    static int Run(GameManager& gm);

private:
    static int ExecuteVerificationSuite(GameManager& gm);
};
