#include "Determinism.h"

extern float g_Time;

using namespace WallpaperEngine::Application;

Determinism& Determinism::get () {
    static Determinism instance;
    return instance;
}

uint32_t Determinism::seedFor (uint32_t salt) const {
    // splitmix-style mix so neighbouring ids do not give neighbouring streams
    uint32_t x = this->seed + 0x9e3779b9u * (salt + 1u);
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

std::chrono::steady_clock::time_point Determinism::now () {
    if (!get ().enabled) {
	return std::chrono::steady_clock::now ();
    }
    return std::chrono::steady_clock::time_point (
	std::chrono::duration_cast<std::chrono::steady_clock::duration> (std::chrono::duration<double> (g_Time))
    );
}

double Determinism::scriptEpochMs () {
    return Determinism::get ().clockStart * 1000.0 + static_cast<double> (g_Time) * 1000.0;
}
