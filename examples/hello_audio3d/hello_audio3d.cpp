// ============================================================================
// RFE SDK Example 3: hello_audio3d
//   Headless OpenAL Soft 3D Spatial Audio + EFX Mountain Reverb + Doppler Demo
//   Demonstrates rfe::AudioEngine without requiring an X11 window:
//     - Orbiting 3D Rescue Helicopter with real OpenAL Doppler velocity
//     - EFX alpine valley echo & acoustic 331.3 m/s thunder delay
//     - 3D soaring Alpine Chough & Himalayan Bearded Vulture calls
// ============================================================================
#include <rfe/RFE.hpp>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>

int main(int argc, char** argv) {
    float durationSec = 4.0f;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            durationSec = std::max(0.2f, static_cast<float>(std::atof(argv[++i])));
        }
    }

    std::cout << "=== RFE SDK Example: hello_audio3d (v" << RFE_VERSION_STRING << ") ===\n";

    rfe::AudioEngine audio;
    if (!audio.init()) {
        std::cout << "[hello_audio3d] No audio playback device available (headless container) — exiting cleanly.\n";
        return 0;
    }

    std::cout << "[Audio] HRTF=" << (audio.isHrtfActive() ? "ON" : "STEREO-3D")
              << " | EFX-Reverb=" << (audio.isEfxActive() ? "ON" : "OFF") << "\n";

    audio.setMasterVolume(0.75f);
    audio.setEnvironmentReverb(0.72f); // Deep Khumbu valley echo
    audio.setListener({0.0f, 5364.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
    audio.setState(5364.0f, 0.0f, 95.0f, false, 0.0f, 14.0f, 100.0f);

    // Schedule 3D events across the valley
    audio.triggerBirdCallAt({25.0f, 5395.0f, -35.0f}, {-8.0f, 0.5f, 4.0f}, false);
    audio.triggerThunderAt({140.0f, 5580.0f, -210.0f}, true);

    bool vultureTriggered = false;
    auto tStart = std::chrono::steady_clock::now();
    auto tPrev = tStart;
    while (true) {
        auto tNow = std::chrono::steady_clock::now();
        float elapsed = std::chrono::duration<float>(tNow - tStart).count();
        float dt = std::chrono::duration<float>(tNow - tPrev).count();
        tPrev = tNow;
        if (elapsed >= durationSec) break;

        // Fly a virtual rescue helicopter past the listener from left to right for real Doppler shift!
        float x = -110.0f + (elapsed / durationSec) * 220.0f;
        glm::vec3 heliPos(x, 5408.0f, -42.0f);
        glm::vec3 heliVel(220.0f / durationSec, 0.0f, 0.0f);
        audio.setHelicopterAudio(heliPos, heliVel, true);

        if (!vultureTriggered && elapsed > durationSec * 0.45f) {
            vultureTriggered = true;
            audio.triggerBirdCallAt({-38.0f, 5430.0f, -55.0f}, {12.0f, -1.0f, 6.0f}, true);
        }

        audio.update(dt);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    audio.shutdown();
    std::cout << "[hello_audio3d] Completed " << durationSec << "s 3D spatial audio pass cleanly.\n";
    return 0;
}
