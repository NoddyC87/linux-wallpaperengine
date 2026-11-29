#pragma once

#include <chrono>

#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

namespace WallpaperEngine::Render::Wallpapers {
using namespace WallpaperEngine::VideoPlayback::MPV;

class CVideo final : public CWallpaper {
public:
    CVideo (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    ~CVideo () override;

    const Data::Model::Video& getVideo () const;

    [[nodiscard]] int getWidth () const override;
    [[nodiscard]] int getHeight () const override;

    void setPause (bool newState) override;
    void setPlaybackRate (float rate) override;
    void setVolume (int volume) override;
    void setPlaysOnce (bool once) override;
    [[nodiscard]] bool takeVideoEnded () override;
    void restartVideo () override;

    [[nodiscard]] bool isReadyForScreenshot () const override;

protected:
    void renderFrame (const glm::ivec4& viewport) override;

    friend class CWallpaper;

private:
    GLPlayerUniquePtr m_player;

    bool m_muted = false;
    /** The volume asked for and the one playing now, 0 to 1: the second glides to the first */
    float m_volume = 0.0f;
    float m_heard = 0.0f;
    std::chrono::steady_clock::time_point m_lastFrame = std::chrono::steady_clock::now ();
};
} // namespace WallpaperEngine::Render::Wallpapers
