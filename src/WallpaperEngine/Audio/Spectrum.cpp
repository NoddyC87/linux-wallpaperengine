#include "Spectrum.h"

#include <algorithm>
#include <cmath>
#include <numbers>

extern "C" {
#include "kiss_fft.h"
}

using namespace WallpaperEngine::Audio;

namespace {
constexpr float Pi = std::numbers::pi_v<float>;
/** Bands spread over the bins by the fourth root of the bin's place */
constexpr float Warp = 0.25f;
constexpr float Tilt = 0.501f;
} // namespace

struct SpectrumAnalyser::Plans {
    kiss_fft_cfg forward = nullptr;
    kiss_fft_cfg inverse = nullptr;
    ~Plans () {
	kiss_fft_free (forward);
	kiss_fft_free (inverse);
    }
};

SpectrumAnalyser::SpectrumAnalyser (const unsigned sampleRate) : m_rate (sampleRate) {
    this->m_size = static_cast<int> (std::max (static_cast<float> (sampleRate) / 44100.0f, 1.0f) * 64.0f * 30.0f);
    this->m_hop
	= static_cast<int> (static_cast<float> (this->m_size) - (10.0f / 30.0f) * static_cast<float> (this->m_size));

    // bin to band: by the fourth root of the bin's place, but never more than one band on from
    // the bin before, so the lowest bands get a bin each
    int previous = 0;
    this->m_binBand[0] = 0;
    this->m_tilt[0] = 0.0f;
    for (int bin = 1; bin < Bins; bin++) {
	const float place = static_cast<float> (bin - 1) / static_cast<float> (Bins - 1);
	const int target = static_cast<int> (std::pow (place, Warp) * 64.0f) & 63;
	previous = std::min (previous + 1, target);
	this->m_binBand[bin] = previous;
	this->m_tilt[bin] = tilt (bin);
    }

    // Bluestein: X[k] = conj(c[k]) * sum(x[n] conj(c[n]) c[k - n]) with c[n] = exp(i pi n^2 / N)
    this->m_padded = 1;
    while (this->m_padded < 2 * this->m_size - 1) {
	this->m_padded *= 2;
    }
    this->m_chirp.resize (this->m_size);
    for (int n = 0; n < this->m_size; n++) {
	// n^2 modulo 2N keeps the angle small enough for a float
	const auto squared = static_cast<long long> (n) * n % (2LL * this->m_size);
	const double angle = std::numbers::pi * static_cast<double> (squared) / this->m_size;
	this->m_chirp[n] = { static_cast<float> (std::cos (angle)), static_cast<float> (std::sin (angle)) };
    }
    this->m_plans = std::make_unique<Plans> ();
    this->m_plans->forward = kiss_fft_alloc (this->m_padded, 0, nullptr, nullptr);
    this->m_plans->inverse = kiss_fft_alloc (this->m_padded, 1, nullptr, nullptr);

    std::vector<kiss_fft_cpx> kernel (this->m_padded, kiss_fft_cpx { 0.0f, 0.0f });
    for (int n = 0; n < this->m_size; n++) {
	kernel[n] = { this->m_chirp[n].real (), this->m_chirp[n].imag () };
	if (n > 0) {
	    kernel[this->m_padded - n] = kernel[n];
	}
    }
    std::vector<kiss_fft_cpx> spectrum (this->m_padded);
    kiss_fft (this->m_plans->forward, kernel.data (), spectrum.data ());
    this->m_kernel.resize (this->m_padded);
    for (int i = 0; i < this->m_padded; i++) {
	this->m_kernel[i] = { spectrum[i].r, spectrum[i].i };
    }
}

SpectrumAnalyser::~SpectrumAnalyser () = default;

float SpectrumAnalyser::tilt (const int bin) {
    const float place = static_cast<float> (bin - 1) / static_cast<float> (Bins - 1);
    return Tilt - std::cos (Pi * place) * (1.0f - Tilt);
}

void SpectrumAnalyser::transform (std::vector<std::complex<float>>& values) const {
    std::vector<kiss_fft_cpx> work (this->m_padded, kiss_fft_cpx { 0.0f, 0.0f });
    for (int n = 0; n < this->m_size; n++) {
	const std::complex<float> v = values[n] * std::conj (this->m_chirp[n]);
	work[n] = { v.real (), v.imag () };
    }
    std::vector<kiss_fft_cpx> spectrum (this->m_padded);
    kiss_fft (this->m_plans->forward, work.data (), spectrum.data ());
    for (int i = 0; i < this->m_padded; i++) {
	const std::complex<float> v = std::complex<float> (spectrum[i].r, spectrum[i].i) * this->m_kernel[i];
	spectrum[i] = { v.real (), v.imag () };
    }
    kiss_fft (this->m_plans->inverse, spectrum.data (), work.data ());
    const float scale = 1.0f / static_cast<float> (this->m_padded);
    for (int k = 0; k < this->m_size; k++) {
	values[k] = std::complex<float> (work[k].r, work[k].i) * scale * std::conj (this->m_chirp[k]);
    }
}

void SpectrumAnalyser::analyse (const float* samples, const float volume, float* bands) const {
    // Each sample s becomes the complex number (x, 1/x) with x = 127 s + 127; what is left of the
    // window is silence put through the same mapping. (Why the engine adds 1/x is not known; it
    // changes little: the result is very nearly 127 times an ordinary spectrum.) Silence is the
    // same number everywhere, which only reaches bin 0, and bin 0 is not used: it is taken off
    // here, so the small differences that matter are not lost in rounding.
    std::vector<std::complex<float>> values (this->m_size, { 0.0f, 0.0f });
    for (int n = 0; n < this->m_hop; n++) {
	const float x = 127.0f * samples[n] + 127.0f;
	values[n] = { 127.0f * samples[n], 1.0f / x - 1.0f / 127.0f };
    }
    this->transform (values);

    std::fill (bands, bands + Bands, 0.0f);
    for (int bin = 1; bin < Bins; bin++) {
	float power = std::norm (values[bin]);
	if (!std::isfinite (power)) {
	    power = 0.0f;
	}
	const float level = std::sqrt (std::max (this->m_tilt[bin] * power, 0.0f));
	float& band = bands[this->m_binBand[bin]];
	band = std::max (band, level);
    }
    const float scale = volume * 0.001f * (static_cast<float> (Bins) / (static_cast<float> (this->m_size) * 0.5f));
    for (int band = 0; band < Bands; band++) {
	bands[band] *= scale;
    }
}

void SpectrumLevels::clear () {
    this->bands64.fill (0.0f);
    this->bands32.fill (0.0f);
    this->bands16.fill (0.0f);
    this->m_smooth.fill (0.0f);
    this->m_out.fill (0.0f);
}

void SpectrumLevels::step (const float* raw, float dt, const bool microphone) {
    dt = std::clamp (dt, 0.0f, 0.25f);
    std::array<float, 128> levels;
    std::copy (raw, raw + 128, levels.begin ());

    if (!microphone) {
	// sixteen groups of eight bands (eight per channel), each levelled by its own recent peak
	std::array<float, 16> loudest;
	float overall = 0.0f;
	for (int group = 0; group < 16; group++) {
	    loudest[group] = *std::max_element (levels.begin () + group * 8, levels.begin () + group * 8 + 8);
	    overall = std::max (overall, loudest[group]);
	}
	if (this->m_peak[0] <= 0.0001f && overall >= 0.0001f) {
	    this->m_peak.fill (1.0f);
	}
	for (int group = 0; group < 16; group++) {
	    // a quiet group is not raised above a third of the loudest one
	    const float target = std::max (loudest[group], 0.333f * overall);
	    const float difference = target - this->m_peak[group];
	    if (std::abs (difference) <= 0.0001f) {
		this->m_peak[group] = target;
	    } else {
		// up at full speed, down at half
		this->m_peak[group]
		    += std::min (std::abs (difference), std::min (dt, 1.0f)) * (difference > 0.0f ? 1.0f : -0.5f);
	    }
	    this->m_peak[group] = std::max (this->m_peak[group], 0.001f);
	}

	if (overall < 0.0001f) {
	    levels.fill (0.0f);
	    this->m_smooth.fill (0.0f);
	    this->m_out.fill (0.0f);
	} else {
	    const float follow = std::min (1.0f, dt * 20.0f);
	    const float fastest = std::min (1.0f, dt * 40.0f);
	    for (int i = 0; i < 128; i++) {
		const float level = levels[i] / this->m_peak[i / 8];
		this->m_smooth[i] += (level - this->m_smooth[i]) * follow;
		const float change = std::clamp (this->m_smooth[i] - this->m_out[i], -fastest, fastest);
		this->m_out[i] += change;
		levels[i] = this->m_out[i];
	    }
	}
    }

    for (int i = 0; i < 64; i++) {
	this->bands64[i] = levels[i];
	this->bands64[64 + i] = levels[64 + i];
	this->bands64[128 + i] = (levels[i] + levels[64 + i]) * 0.5f;
    }
    for (size_t i = 0; i < this->bands32.size (); i++) {
	this->bands32[i] = std::max (this->bands64[2 * i], this->bands64[2 * i + 1]);
    }
    for (size_t i = 0; i < this->bands16.size (); i++) {
	this->bands16[i] = std::max (this->bands32[2 * i], this->bands32[2 * i + 1]);
    }
}
