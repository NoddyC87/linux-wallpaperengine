#include "TextureCache.h"
#include <set>

#include "AlbumTexture.h"
#include "WallpaperEngine/FileSystem/Container.h"

#include "CTexture.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Parsers/TextureParser.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Assets;

TextureCache::TextureCache (RenderContext& context) : Helpers::ContextAware (context) {
    // these textures are special cases, so make sure they're created only upon request
    this->m_currentThumbnail = std::make_shared<AlbumTexture> (this->getContext ());

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_currentThumbnail->getTextureID (0), -1, "$mediaThumbnail");
#endif

    this->m_previousThumbnail = std::make_shared<AlbumTexture> (this->getContext ());

#if !NDEBUG
    glObjectLabel (GL_TEXTURE, this->m_previousThumbnail->getTextureID (0), -1, "$mediaPreviousThumbnail");
#endif

    // load the latest texture (if available)
    this->m_currentThumbnail->load ();

    // add these to the cache and return the right one
    this->store ("$mediaThumbnail", this->m_currentThumbnail);
    this->store ("$mediaPreviousThumbnail", this->m_previousThumbnail);

    this->m_mediaCallback = this->getContext ().getMediaSource ().addAlbumArtListener (
	[this] (const Media::MediaSource::MediaInfo& data) {
	    if (this->m_currentThumbnail->isReady ()) {
		// copy over pixel data and setup the new texture with the new data
		this->m_previousThumbnail->copyContents (*this->m_currentThumbnail);
	    }

	    // load the next image
	    this->m_currentThumbnail->load ();
	}
    );
}

TextureCache::~TextureCache () { this->m_mediaCallback (); }

std::shared_ptr<const TextureProvider> TextureCache::resolve (const std::string& filename) {
    if (const auto found = this->m_textureCache.find (filename); found != this->m_textureCache.end ()) {
	return found->second;
    }

    // search for the texture in all the different containers just in case
    // the wallpaper being loaded first: it is not in the list of backgrounds until it is complete
    std::vector<const Data::Model::Project*> projects;
    if (const auto* loading = this->getContext ().getApp ().getLoadingProject (); loading != nullptr) {
	projects.push_back (loading);
    }
    for (const auto& background : this->getContext ().getApp ().getBackgrounds () | std::views::values) {
	projects.push_back (background.get ());
    }

    for (const auto* project : projects) {
	try {
	    const auto contents = project->assetLocator->texture (filename);
	    auto stream = BinaryReader (contents);

	    // Create metadata loader lambda that captures the assetLocator
	    // so we need to construct the full path here
	    auto metadataLoader = [project] (const std::string& metaFilename) -> std::string {
		std::filesystem::path fullPath = std::filesystem::path ("materials") / metaFilename;
		return project->assetLocator->readString (fullPath);
	    };

	    auto parsedTexture = TextureParser::parse (stream, filename, metadataLoader);
	    auto texture = std::make_shared<CTexture> (this->getContext (), std::move (parsedTexture));

#if !NDEBUG
	    glObjectLabel (GL_TEXTURE, texture->getTextureID (0), -1, filename.c_str ());
#endif

	    this->store (filename, texture);

	    return texture;
	} catch (AssetLoadException&) {
	    // ignored, this happens if we're looking at the wrong background
	}
    }

    // no compiled .tex: ordinary image files are read as they are (Wallpaper Engine compiles them
    // when it loads them), and image / GIF wallpapers bring their one picture from disk
    for (const auto* project : projects) {
	std::string contents;
	if (!project->sourceImage.empty () && filename == project->sourceImageTexture) {
	    std::ifstream file (project->sourceImage, std::ios::binary);
	    contents.assign (std::istreambuf_iterator<char> (file), std::istreambuf_iterator<char> ());
	} else {
	    for (const char* extension : { ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".tga" }) {
		try {
		    contents = project->assetLocator->readString (
			std::filesystem::path ("materials") / (filename + extension)
		    );
		    break;
		} catch (const std::exception&) {
		    // not this one
		}
	    }
	}
	if (contents.empty ()) {
	    continue;
	}

	std::string metadata;
	try {
	    metadata
		= project->assetLocator->readString (std::filesystem::path ("materials") / (filename + ".tex-json"));
	} catch (const std::exception&) {
	    // optional
	}

	try {
	    auto texture = std::make_shared<CTexture> (
		this->getContext (), TextureParser::fromImage (contents.data (), contents.size (), metadata)
	    );
	    this->store (filename, texture);
	    return texture;
	} catch (const std::runtime_error& e) {
	    sLog.error ("Cannot use image for texture ", filename, ": ", e.what ());
	}
    }

    // TODO: FILL IN WITH A CHECKERED PATTERN TEXTURE INSTEAD?
    throw AssetLoadException ("Cannot find file", filename, std::error_code ());
}

std::shared_ptr<const TextureProvider>
TextureCache::resolveFile (const std::filesystem::path& file, const float aspect) {
    const std::string key = "$user:" + file.string () + ":" + std::to_string (static_cast<int> (aspect * 1000.0f));
    if (const auto found = this->m_textureCache.find (key); found != this->m_textureCache.end ()) {
	return found->second;
    }
    std::ifstream stream (file, std::ios::binary);
    if (!stream) {
	sLog.error ("Cannot read the picture ", file.string ());
	return nullptr;
    }
    std::string contents ((std::istreambuf_iterator<char> (stream)), std::istreambuf_iterator<char> ());
    std::string extension = file.extension ().string ();
    std::ranges::transform (extension, extension.begin (), [] (unsigned char c) { return std::tolower (c); });
    static const std::set<std::string> videos = { ".mp4", ".m4v", ".mov", ".webm", ".mkv", ".avi", ".wmv" };
    try {
	// a video plays as a video texture (from memory, like the packaged MP4 textures); keepaspect
	// is not applied to videos (the frame fills the texture)
	auto texture = videos.contains (extension)
	    ? std::make_shared<CTexture> (this->getContext (), TextureParser::fromVideo (std::move (contents)))
	    : std::make_shared<CTexture> (
		  this->getContext (), TextureParser::fromImage (contents.data (), contents.size (), "", aspect)
	      );
	this->store (key, texture);
	return texture;
    } catch (const std::exception& e) {
	sLog.error ("Cannot use ", file.string (), " as a texture: ", e.what ());
	return nullptr;
    }
}

void TextureCache::purge () {
    // names repeat between wallpapers ("materials/background"): a new wallpaper must not get the
    // previous one's textures. Wallpapers still on screen keep theirs through their own references
    std::erase_if (this->m_textureCache, [] (const auto& entry) { return !entry.first.starts_with ("$media"); });
}

void TextureCache::store (const std::string& name, std::shared_ptr<const TextureProvider> texture) {
    this->m_textureCache.insert_or_assign (name, texture);
}
