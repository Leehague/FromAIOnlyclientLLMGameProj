#include "core/GameManager.h"
#include <cstring>

int main(int argc, char* argv[]) {
    bool smokeTest = false;
    bool rlEnv = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-test") == 0) {
            smokeTest = true;
        } else if (std::strcmp(argv[i], "--rl-env") == 0) {
            rlEnv = true;
        }
    }
    // Single entry point through the Singleton unified GameManager
    if (rlEnv) {
        return GameManager::Get().RunHeadlessRLEnv();
    }
    return GameManager::Get().Run(smokeTest);
}
