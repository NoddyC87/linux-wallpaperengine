#pragma once

#include <glm/vec2.hpp>

#include "CFBO.h"
#include "WallpaperEngine/Data/Model/Effect.h"

namespace WallpaperEngine::Render {
using namespace WallpaperEngine::Data::Model;

class FBOProvider {
public:
    explicit FBOProvider (const FBOProvider* parent);

    std::shared_ptr<CFBO> create (const FBO& base, uint32_t flags, glm::vec2 size);
    /** Pixel size of an effect's target on a layer of the given size (width, height, fit, scale) */
    [[nodiscard]] static glm::ivec2 targetSize (const FBO& base, glm::vec2 layerSize);
    /** The texture format behind a target's format name */
    [[nodiscard]] static TextureFormat targetFormat (const std::string& name);
    std::shared_ptr<CFBO> create (
	const std::string& name, TextureFormat format, uint32_t flags, float scale, glm::vec2 realSize,
	glm::vec2 textureSize
    );
    std::shared_ptr<CFBO> alias (const std::string& newName, const std::string& original);
    [[nodiscard]] std::shared_ptr<CFBO> find (const std::string& name) const;

private:
    const FBOProvider* m_parent;
    std::map<std::string, std::shared_ptr<CFBO>> m_fbos = {};
};
}
