#include "FBOProvider.h"
#include <algorithm>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

FBOProvider::FBOProvider (const FBOProvider* parent) : m_parent (parent) { }

glm::ivec2 FBOProvider::targetSize (const FBO& base, const glm::vec2 layerSize) {
    // start from the layer's size (never under 4), or from the sizes the effect fixes
    const int layerWidth = std::max (4, static_cast<int> (layerSize.x));
    const int layerHeight = std::max (4, static_cast<int> (layerSize.y));
    int width = base.width.has_value () && *base.width <= 0x1000 ? *base.width : layerWidth;
    int height = base.height.has_value () && *base.height <= 0x1000 ? *base.height : layerHeight;

    // "fit": the longer side becomes that many pixels (or stays, when it is shorter), the other
    // follows the aspect ratio
    if (base.fit.has_value () && *base.fit <= 0x1000 && width > 0 && height > 0) {
	if (width < height) {
	    const int fit = std::min (*base.fit, height);
	    width = static_cast<int> (
		static_cast<float> (width) / static_cast<float> (height) * static_cast<float> (fit)
	    );
	    height = fit;
	} else {
	    const int fit = std::min (*base.fit, width);
	    height = static_cast<int> (
		static_cast<float> (height) / static_cast<float> (width) * static_cast<float> (fit)
	    );
	    width = fit;
	}
    }

    // then the scale divisor; a target is never smaller than 2 x 2
    const int scale = std::max (1, static_cast<int> (base.scale));
    return { std::max (2, width / scale), std::max (2, height / scale) };
}

TextureFormat FBOProvider::targetFormat (const std::string& name) {
    static const std::map<std::string, TextureFormat> formats = {
	{ "rgba8888", TextureFormat_ARGB8888 },
	{ "rgb888", TextureFormat_RGB888 },
	{ "rg88", TextureFormat_RG88 },
	{ "r8", TextureFormat_R8 },
	{ "rg1616f", TextureFormat_RG1616f },
	{ "r16f", TextureFormat_R16f },
	{ "rgba1010102", TextureFormat_RGBa1010102 },
	{ "rgba16161616f", TextureFormat_RGBA16161616f },
	{ "rgb161616f", TextureFormat_RGB161616f },
	// the format of the screen: 8-bit while scenes are not rendered in HDR
	{ "rgba_backbuffer", TextureFormat_ARGB8888 },
	{ "rgb_backbuffer", TextureFormat_RGB888 },
    };
    const auto found = formats.find (name);
    // names this build cannot render to fall back to plain RGBA, as unknown names do
    return found == formats.end () ? TextureFormat_ARGB8888 : found->second;
}

std::shared_ptr<CFBO> FBOProvider::create (const FBO& base, uint32_t flags, const glm::vec2 size) {
    const glm::ivec2 target = targetSize (base, size);
    // effect targets are filtered and clamp at their edges unless the effect asks for repeat;
    // the layer's own flags do not apply to them
    const uint32_t targetFlags = base.repeat ? TextureFlags_NoFlags : TextureFlags_ClampUVs;

    auto fbo = std::make_shared<CFBO> (
	base.name, targetFormat (base.format), targetFlags, base.scale, target.x, target.y, target.x, target.y
    );
    if (base.clear.has_value ()) {
	fbo->clear (*base.clear);
    }
    return this->m_fbos[base.name] = fbo;
}

std::shared_ptr<CFBO> FBOProvider::create (
    const std::string& name, TextureFormat format, uint32_t flags, float scale, glm::vec2 realSize,
    glm::vec2 textureSize
) {
    return this->m_fbos[name] = std::make_shared<CFBO> (
	       name, TextureFormat_ARGB8888, flags, scale, realSize.x, realSize.y, textureSize.x, textureSize.y
	   );
}

std::shared_ptr<CFBO> FBOProvider::alias (const std::string& newName, const std::string& original) {
    return this->m_fbos[newName] = this->m_fbos[original];
}

std::shared_ptr<CFBO> FBOProvider::find (const std::string& name) const {
    if (const auto it = this->m_fbos.find (name); it != this->m_fbos.end ()) {
	return it->second;
    }

    if (this->m_parent == nullptr) {
	return nullptr;
    }

    return this->m_parent->find (name);
}