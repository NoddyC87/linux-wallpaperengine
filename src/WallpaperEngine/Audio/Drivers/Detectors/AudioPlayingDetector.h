#pragma once

#include <set>
#include <string>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Render/Drivers/Detectors/FullScreenDetector.h"

namespace WallpaperEngine {
namespace Application {
    class ApplicationContext;
}

namespace Render::Drivers::Detectors {
    class FullScreenDetector;
}

namespace Audio::Drivers::Detectors {
    /**
     * Base class for any implementation of audio playing detection
     */
    class AudioPlayingDetector {
    public:
	AudioPlayingDetector (
	    Application::ApplicationContext& appContext,
	    const Render::Drivers::Detectors::FullScreenDetector& fullscreenDetector
	);

	virtual ~AudioPlayingDetector () = default;

	/**
	 * @return If any kind of sound is currently playing on the default audio device
	 */
	[[nodiscard]] bool anythingPlaying () const;

	/**
	 * Updates the playing status to the specified value
	 *
	 * @param newState
	 */
	void setIsPlaying (bool newState);

	/**
	 * @return Whether another application plays sound, whatever the auto-mute setting (only known
	 * while watching or auto-muting)
	 */
	[[nodiscard]] bool otherAudioPlaying () const;
	/** @return Program names (lower case) of the applications playing sound */
	[[nodiscard]] const std::set<std::string>& playingApplications () const;
	/** Keeps looking for playing applications even with auto-mute off (playback rules need it) */
	void setWatching (bool watching);
	/** Records an application found playing sound */
	void notePlaying (const std::string& program);

	/**
	 * Checks if any audio is playing and updates state accordingly
	 */
	virtual void update ();

    protected:
	/**
	 * @return The application context using this detector
	 */
	[[nodiscard]] Application::ApplicationContext& getApplicationContext () const;
	/**
	 * @return The fullscreen detector used
	 */
	[[nodiscard]] const Render::Drivers::Detectors::FullScreenDetector& getFullscreenDetector () const;

    protected:
	bool m_watching = false;
	bool m_otherPlaying = false;
	std::set<std::string> m_playingApplications = {};

    private:
	bool m_isPlaying = false;

	Application::ApplicationContext& m_applicationContext;
	const Render::Drivers::Detectors::FullScreenDetector& m_fullscreenDetector;
    };
} // namespace Audio::Drivers::Detectors
} // namespace WallpaperEngine
