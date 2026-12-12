#include "core/GameManager.h"
#include "dev/AdminToolModule.h"
#ifdef JANGBAEK_ENABLE_SMOKE_TEST
#include "dev/SmokeTestRunner.h"
#endif
#ifdef JANGBAEK_ENABLE_RL_ENV
#include "dev/HeadlessRLEnvRunner.h"
#endif
#include <cstring>
#include <iostream>

int main(int argc, char* argv[]) {
    bool smokeTest = false;
    bool rlEnv = false;
    bool devMode = false;
    std::string manifestUrlOverride;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-test") == 0) {
            smokeTest = true;
        } else if (std::strcmp(argv[i], "--rl-env") == 0) {
            rlEnv = true;
        } else if (std::strcmp(argv[i], "--dev-mode") == 0) {
            devMode = true;
        } else if (std::strcmp(argv[i], "--manifest-url") == 0 && (i + 1) < argc) {
            manifestUrlOverride = argv[++i];
        }
    }
    if (!manifestUrlOverride.empty()) {
        GameManager::Get().SetManifestUrlOverride(manifestUrlOverride);
    }

    // Single entry point through the Singleton unified GameManager
    if (rlEnv) {
#ifdef JANGBAEK_ENABLE_RL_ENV
        return HeadlessRLEnvRunner::Run(GameManager::Get());
#else
        std::cerr << "[JangbaekRPG] --rl-env is disabled in this shipping build.\n";
        return 2;
#endif
    }

    if (smokeTest) {
#ifdef JANGBAEK_ENABLE_SMOKE_TEST
        return SmokeTestRunner::Run(GameManager::Get());
#else
        std::cerr << "[JangbaekRPG] --smoke-test is disabled in this shipping build.\n";
        return 2;
#endif
    }

#ifdef JANGBAEK_ENABLE_ADMIN_MODE
    if (devMode) {
        AdminToolModule::Get().SetOpen(true);
    }
#else
    (void)devMode;
#endif
    return GameManager::Get().Run();
}
