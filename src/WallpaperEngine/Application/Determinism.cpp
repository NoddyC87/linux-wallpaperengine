#include "Determinism.h"

#include <algorithm>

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

bool Determinism::pointerAt (const double seconds, double& x, double& y, bool& down) const {
    if (this->pointerPath.empty ()) {
	return false;
    }
    const PointerKey* before = &this->pointerPath.front ();
    const PointerKey* after = before;
    for (const auto& key : this->pointerPath) {
	after = &key;
	if (key.time > seconds) {
	    break;
	}
	before = &key;
    }
    const double span = after->time - before->time;
    const double along = span > 0.0 && seconds > before->time ? std::min (1.0, (seconds - before->time) / span) : 0.0;
    x = before->x + (after->x - before->x) * along;
    y = before->y + (after->y - before->y) * along;
    down = before->down;
    return true;
}
