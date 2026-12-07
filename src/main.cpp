#include "core/GameManager.h"
#include <cstring>

int main(int argc, char* argv[]) {
    bool smokeTest = false;
    bool rlEnv = false;
    bool devMode = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-test") == 0) {
            smokeTest = true;
        } else if (std::strcmp(argv[i], "--rl-env") == 0) {
            rlEnv = true;
        } else if (std::strcmp(argv[i], "--dev-mode") == 0) {
            devMode = true;
        }
    }
    // Single entry point through the Singleton unified GameManager
    if (rlEnv) {
        return GameManager::Get().RunHeadlessRLEnv();
    }
    if (devMode) {
        GameManager::Get().SetDevModeEnabled(true);
    }
    return GameManager::Get().Run(smokeTest);
}
