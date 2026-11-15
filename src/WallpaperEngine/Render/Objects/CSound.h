#pragma once

#include <random>
#include <vector>

#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Render/CObject.h"

#include "WallpaperEngine/Data/Model/Object.h"

namespace WallpaperEngine::Render::Objects {
using namespace WallpaperEngine::Data::Model;

/**
 * A sound layer. "loop" plays all its sounds over and over, "single" plays them once, "random"
 * plays one picked at random, waits between `mintime` and `maxtime` seconds once it has ended,
 * and picks again. The gain is the square of the layer's volume (times the master volume).
 * A layer marked `startsilent` waits for a script to start it.
 */
class CSound final : public CObject {
public:
    CSound (Wallpapers::CScene& scene, const Sound& sound);
    ~CSound () override;

    void render () override;

    /** What scripts do with the layer */
    void play ();
    void stop ();
    void pause ();
    [[nodiscard]] bool isPlaying () const;

private:
    enum class Mode { Loop, Random, Single };
    struct Voice {
	int id;
	Audio::AudioStream* stream;
    };

    void start (const std::string& file, bool repeat);
    void startNext ();
    void clear ();
    [[nodiscard]] float gain () const;

    std::vector<Voice> m_voices = {};
    const Sound& m_sound;
    Mode m_mode = Mode::Loop;
    /** Started and not stopped: "random" keeps picking sounds */
    bool m_running = false;
    bool m_paused = false;
    /** "random": seconds until the next sound starts */
    float m_wait = 0.0f;
    float m_lastTime = 0.0f;
    std::mt19937 m_random;
};
} // namespace WallpaperEngine::Render::Objects
