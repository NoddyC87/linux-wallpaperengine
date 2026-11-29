#include "CVideo.h"

#include <algorithm>
#include <chrono>

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;
using namespace WallpaperEngine::VideoPlayback::MPV;

CVideo::CVideo (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) : CWallpaper (wallpaper, context, audioContext, scalingMode, clampMode) {
    // setup framebuffers
    this->setupFramebuffers ();

    const std::filesystem::path videopath
	= this->getVideo ().project.assetLocator->physicalPath (this->getVideo ().filename);

    // create a player with a small framebuffer
    // this will be changed after mpv starts playback and sees the video resolution
    this->m_player = std::make_unique<GLPlayer> (
	this->getContext (), this->CWallpaper::getWallpaperTexture (), videopath, 64, 64,
	this->CWallpaper::getWallpaperFramebuffer ()
    );
    // --silent disables audio (audio.enabled = false) and must mute video wallpapers too;
    // a volume of 0 mutes the mpv backend (matching what --volume 0 already does).
    const auto& audioSettings = this->getContext ().getApp ().getContext ().settings.audio;
    this->m_volume = audioSettings.enabled ? static_cast<float> (audioSettings.volume) / 128.0f : 0.0f;
    this->m_heard = this->m_volume;
    this->m_player->setVolume (this->m_heard * 100.0);
    this->m_player->setSpeed (this->getContext ().getApp ().getContext ().settings.render.display.rate / 100.0);
    // make sure the video has at least one usage marked, this ensures the video plays
    this->m_player->incrementUsageCount ();
}

CVideo::~CVideo () { this->m_player->decrementUsageCount (); }

void CVideo::renderFrame (const glm::ivec4& viewport) {
    // the video's sound gives way while another application plays audio
    if (this->getContext ().getApp ().getContext ().settings.audio.enabled) {
	this->m_muted = this->getAudioContext ().getDriver ().getAudioDetector ().anythingPlaying ();
    }

    // the volume glides to where it should be, as in Wallpaper Engine (steps of 25 ms: up by
    // 1% of the volume plus 0.01, down by 3% plus 0.02)
    const auto now = std::chrono::steady_clock::now ();
    const float elapsed = std::min (std::chrono::duration<float> (now - this->m_lastFrame).count (), 0.25f);
    this->m_lastFrame = now;
    const float wanted = this->m_muted ? 0.0f : this->m_volume;
    if (this->m_heard != wanted) {
	const float steps = elapsed / 0.025f;
	if (this->m_heard < wanted) {
	    this->m_heard = std::min (wanted, this->m_heard + (this->m_volume * 0.01f + 0.01f) * steps);
	} else {
	    this->m_heard = std::max (wanted, this->m_heard - (this->m_volume * 0.03f + 0.02f) * steps);
	}
	this->m_player->setVolume (this->m_heard * 100.0);
    }

    this->m_player->render ();
}

bool CVideo::isReadyForScreenshot () const { return this->m_player->hasFrame (); }

const Data::Model::Video& CVideo::getVideo () const { return *this->getWallpaperData ().as<Data::Model::Video> (); }

void CVideo::setPlaybackRate (const float rate) { this->m_player->setSpeed (rate); }

void CVideo::setVolume (const int volume) { this->m_volume = static_cast<float> (volume) / 128.0f; }

void CVideo::setPlaysOnce (const bool once) {
    if (this->m_player->getLoop () == once) {
	this->m_player->setLoop (!once);
    }
}

bool CVideo::takeVideoEnded () { return this->m_player->takeEnded (); }

void CVideo::restartVideo () { this->m_player->seek (0.0); }

void CVideo::setPause (bool newState) {
    if (newState) {
	this->m_player->setPaused ();
    } else {
	// the sound comes back in gently
	this->m_heard = 0.0f;
	this->m_player->setVolume (0.0);
	this->m_player->clearPaused ();
    }
}

int CVideo::getWidth () const { return this->m_player ? this->m_player->getWidth () : 16; }

int CVideo::getHeight () const { return this->m_player ? this->m_player->getHeight () : 16; }
