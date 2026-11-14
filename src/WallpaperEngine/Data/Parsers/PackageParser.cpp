#include "PackageParser.h"

#include "WallpaperEngine/Data/Utils/BinaryReader.h"
#include "WallpaperEngine/Logging/Log.h"

#include "WallpaperEngine/Data/Assets/Package.h"

#include <fstream>
#include <memory>

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Assets;
using namespace WallpaperEngine::Data::Utils;

PackageUniquePtr PackageParser::parse (ReadStreamSharedPtr stream) {
    auto reader = std::make_unique<BinaryReader> (std::move (stream));

    const std::string header = reader->nextSizedString ();
    if (header.starts_with ("PKGV") == false) {
	sLog.exception ("Expected header to start with PKGV, got ", header);
    }
    // Wallpaper Engine 2.8 refuses packages newer than version 24. The layout has not changed
    // between versions so far, so a newer one is still tried, with a warning.
    if (const int version = std::atoi (header.c_str () + 4); version > 24) {
	sLog.error ("Package version ", version, " is newer than the newest known (24); it may not load correctly");
    }

    auto result = std::make_unique<Package> (Package {
	.file = std::move (reader),
    });

    result->files = parseFileList (*result->file);
    result->baseOffset = result->file->base ().tellg ();

    return result;
}

FileEntryList PackageParser::parseFileList (const BinaryReader& stream) {
    FileEntryList result = {};
    const uint32_t filesCount = stream.nextUInt32 ();

    result.reserve (filesCount);

    for (uint32_t i = 0; i < filesCount; i++) {
	result.push_back (
	    std::make_unique<FileEntry> (FileEntry {
		.filename = stream.nextSizedString (), .offset = stream.nextUInt32 (), .length = stream.nextUInt32 () })
	);
    }

    return result;
}
