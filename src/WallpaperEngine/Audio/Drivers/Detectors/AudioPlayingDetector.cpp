#include "AudioPlayingDetector.h"

namespace WallpaperEngine::Audio::Drivers::Detectors {
AudioPlayingDetector::AudioPlayingDetector (
    Application::ApplicationContext& appContext,
    const Render::Drivers::Detectors::FullScreenDetector& fullscreenDetector
) : m_applicationContext (appContext), m_fullscreenDetector (fullscreenDetector) { }

bool AudioPlayingDetector::anythingPlaying () const { return this->m_isPlaying; }

Application::ApplicationContext& AudioPlayingDetector::getApplicationContext () const {
    return this->m_applicationContext;
}

const Render::Drivers::Detectors::FullScreenDetector& AudioPlayingDetector::getFullscreenDetector () const {
    return this->m_fullscreenDetector;
}

void AudioPlayingDetector::setIsPlaying (const bool newState) { this->m_isPlaying = newState; }

void AudioPlayingDetector::update () { }

bool AudioPlayingDetector::otherAudioPlaying () const { return this->m_otherPlaying; }

const std::set<std::string>& AudioPlayingDetector::playingApplications () const { return this->m_playingApplications; }

void AudioPlayingDetector::setWatching (const bool watching) { this->m_watching = watching; }

void AudioPlayingDetector::notePlaying (const std::string& program) {
    this->m_otherPlaying = true;
    if (!program.empty ()) {
	this->m_playingApplications.insert (program);
    }
}

} // namespace WallpaperEngine::Audio::Drivers::Detectors