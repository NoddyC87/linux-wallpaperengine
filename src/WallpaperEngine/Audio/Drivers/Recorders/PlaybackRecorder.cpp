#include "PlaybackRecorder.h"

#include <algorithm>
#include <cmath>

extern float g_Time;

namespace WallpaperEngine::Audio::Drivers::Recorders {
void PlaybackRecorder::update () { }

void SyntheticPlaybackRecorder::update () {
    if (!this->enabled) {
	return;
    }
    const float centre = 32.0f + 28.0f * std::sin (g_Time * 1.7f);
    for (int band = 0; band < 64; band++) {
	const float floor = 0.35f * std::exp (-static_cast<float> (band) / 20.0f);
	const float distance = (static_cast<float> (band) - centre) / 6.0f;
	const float bump = 0.6f * std::exp (-distance * distance);
	const float beat = 0.5f + 0.5f * std::sin (g_Time * 6.0f + static_cast<float> (band) * 0.3f);
	this->audio64Left[band] = std::min (1.0f, floor * (0.6f + 0.4f * beat) + bump);
	this->audio64Right[band] = std::min (1.0f, floor * (1.0f - 0.4f * beat) + bump * 0.8f);
    }
    // web pages get the bands before levelling: here the same numbers
    for (int band = 0; band < 64; band++) {
	this->rawBands[band] = this->audio64Left[band];
	this->rawBands[64 + band] = this->audio64Right[band];
    }
    // the smaller arrays keep the loudest of the bands they cover, as the real recorder does
    for (int band = 0; band < 32; band++) {
	this->audio32Left[band] = std::max (this->audio64Left[band * 2], this->audio64Left[band * 2 + 1]);
	this->audio32Right[band] = std::max (this->audio64Right[band * 2], this->audio64Right[band * 2 + 1]);
    }
    for (int band = 0; band < 16; band++) {
	this->audio16Left[band] = std::max (this->audio32Left[band * 2], this->audio32Left[band * 2 + 1]);
	this->audio16Right[band] = std::max (this->audio32Right[band * 2], this->audio32Right[band * 2 + 1]);
    }
}

} // namespace WallpaperEngine::Audio::Drivers::Recorders
