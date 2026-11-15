#include <SDL.h>

#include "CSound.h"

#include "WallpaperEngine/Application/Determinism.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/FileSystem/Container.h"

using namespace WallpaperEngine::Render::Objects;

extern float g_Time;

CSound::CSound (Wallpapers::CScene& scene, const Sound& sound) : CObject (scene, sound), m_sound (sound) {
    const std::string mode = sound.playbackmode.value_or ("loop");
    m_mode = mode == "random" ? Mode::Random : mode == "single" ? Mode::Single : Mode::Loop;
    const auto& determinism = WallpaperEngine::Application::Determinism::get ();
    m_random.seed (
	determinism.enabled ? determinism.seedFor (static_cast<uint32_t> (sound.id)) : std::random_device {}()
    );
    m_lastTime = g_Time;

    if (!sound.startSilent) {
	this->play ();
    }
}

CSound::~CSound () { this->clear (); }

float CSound::gain () const {
    const float volume = m_sound.volume != nullptr ? m_sound.volume->value->getFloat () : 1.0f;
    return std::max (0.0f, volume * volume);
}

void CSound::clear () {
    for (const auto& voice : m_voices) {
	this->getScene ().getAudioContext ().removeStream (voice.id);
	delete voice.stream;
    }
    m_voices.clear ();
}

void CSound::start (const std::string& file, const bool repeat) {
    if (!this->getContext ().getApp ().getContext ().settings.audio.enabled) {
	return;
    }
    try {
	auto* stream
	    = new Audio::AudioStream (this->getScene ().getAudioContext (), this->getAssetLocator ().read (file));
	stream->setRepeat (repeat);
	stream->setVolume (this->gain ());
	// add the stream to the context so it can be played
	m_voices.push_back ({ this->getScene ().getAudioContext ().addStream (stream), stream });
    } catch (const std::exception& error) {
	sLog.error ("Cannot play ", file, " of the sound layer ", m_sound.name, ": ", error.what ());
    }
}

void CSound::startNext () {
    if (m_sound.sounds.empty ()) {
	return;
    }
    std::uniform_int_distribution<size_t> pick (0, m_sound.sounds.size () - 1);
    this->start (m_sound.sounds[pick (m_random)], false);
}

void CSound::play () {
    if (m_paused && !m_voices.empty ()) {
	// on from where it was paused
	m_paused = false;
	for (const auto& voice : m_voices) {
	    voice.stream->setPaused (false);
	}
	m_running = true;
	return;
    }
    this->clear ();
    m_paused = false;
    m_running = true;
    m_wait = 0.0f;
    if (m_mode == Mode::Random) {
	this->startNext ();
    } else {
	for (const auto& file : m_sound.sounds) {
	    this->start (file, m_mode == Mode::Loop);
	}
    }
}

void CSound::stop () {
    this->clear ();
    m_running = false;
    m_paused = false;
}

void CSound::pause () {
    m_paused = true;
    for (const auto& voice : m_voices) {
	voice.stream->setPaused (true);
    }
}

bool CSound::isPlaying () const { return m_running && !m_paused && !m_voices.empty (); }

void CSound::render () {
    const float dt = std::max (0.0f, g_Time - m_lastTime);
    m_lastTime = g_Time;

    // sounds that played to their end are done with
    for (auto it = m_voices.begin (); it != m_voices.end ();) {
	if (it->stream->isFinished ()) {
	    this->getScene ().getAudioContext ().removeStream (it->id);
	    delete it->stream;
	    it = m_voices.erase (it);
	    if (m_mode == Mode::Random && m_voices.empty ()) {
		std::uniform_real_distribution<float> gap (
		    std::min (m_sound.minTime, m_sound.maxTime), std::max (m_sound.minTime, m_sound.maxTime)
		);
		m_wait = std::max (0.0f, gap (m_random));
	    }
	} else {
	    ++it;
	}
    }
    const float gain = this->gain ();
    for (const auto& voice : m_voices) {
	voice.stream->setVolume (gain);
    }

    if (!m_running || m_paused || !m_voices.empty ()) {
	return;
    }
    if (m_mode == Mode::Random) {
	// the pause between two sounds only runs while the layer can be heard
	if (gain > 0.0f) {
	    m_wait -= dt;
	}
	if (m_wait <= 0.0f) {
	    this->startNext ();
	}
    } else if (m_mode == Mode::Single) {
	m_running = false;
    }
}
