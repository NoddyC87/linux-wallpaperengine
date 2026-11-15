#pragma once

#include <array>
#include <complex>
#include <memory>
#include <vector>

namespace WallpaperEngine::Audio {
/**
 * The first half of Wallpaper Engine's audio spectrum: what its capture thread makes of the
 * samples. Per channel, every `hop` new samples are transformed (a rectangular window padded
 * with silence to `size`), the first 640 frequency bins (about 23 Hz to 14.7 kHz at any sample
 * rate) are weighted towards the treble and folded into 64 bands, each band keeping its loudest
 * bin. The values are raw: tens for loud music. `SpectrumLevels` brings them to 0-1.
 */
class SpectrumAnalyser {
public:
    static constexpr int Bands = 64;
    /** Frequency bins used, whatever the sample rate */
    static constexpr int Bins = 640;

    explicit SpectrumAnalyser (unsigned sampleRate);
    ~SpectrumAnalyser ();
    SpectrumAnalyser (const SpectrumAnalyser&) = delete;
    SpectrumAnalyser& operator= (const SpectrumAnalyser&) = delete;

    /** Transform size: 1920 at 44.1 kHz, more at higher rates so the bins stay 23 Hz apart */
    [[nodiscard]] int size () const { return this->m_size; }
    /** New samples per transform: two thirds of the size */
    [[nodiscard]] int hop () const { return this->m_hop; }
    [[nodiscard]] unsigned sampleRate () const { return this->m_rate; }
    /** The band a frequency bin (1 to Bins - 1) is folded into */
    [[nodiscard]] int bandOf (int bin) const { return this->m_binBand[bin]; }
    /** The treble weight of a bin's power: 0.002 at the bottom, 0.5 in the middle, 1 at the top */
    [[nodiscard]] static float tilt (int bin);

    /**
     * The 64 bands of `hop ()` samples of one channel (-1 to 1).
     * @param volume the input volume setting as a factor (1 is the default)
     */
    void analyse (const float* samples, float volume, float* bands) const;

private:
    void transform (std::vector<std::complex<float>>& values) const;

    unsigned m_rate;
    int m_size;
    int m_hop;
    std::array<int, Bins> m_binBand = {};
    std::array<float, Bins> m_tilt = {};
    /** Bluestein's algorithm: a transform of any size through one of a power of two */
    int m_padded;
    std::vector<std::complex<float>> m_chirp;
    std::vector<std::complex<float>> m_kernel;
    struct Plans;
    std::unique_ptr<Plans> m_plans;
};

/**
 * The second half: what the scene makes of the raw bands every frame. Output from the speakers is
 * levelled automatically (eight groups of eight bands per channel, each following its own recent
 * peak, none allowed to fall under a third of the loudest) and smoothed; a microphone's is passed
 * on as it is. The 32 and 16 band arrays keep the louder of each pair.
 */
class SpectrumLevels {
public:
    /** Left, right and their mean, one after the other */
    std::array<float, 64 * 3> bands64 = {};
    std::array<float, 32 * 3> bands32 = {};
    std::array<float, 16 * 3> bands16 = {};

    /**
     * @param raw 64 left then 64 right raw bands
     * @param dt seconds since the last frame
     * @param microphone the input is a microphone: no levelling
     */
    void step (const float* raw, float dt, bool microphone);
    void clear ();

private:
    std::array<float, 16> m_peak = {};
    std::array<float, 128> m_smooth = {};
    std::array<float, 128> m_out = {};
};
} // namespace WallpaperEngine::Audio
