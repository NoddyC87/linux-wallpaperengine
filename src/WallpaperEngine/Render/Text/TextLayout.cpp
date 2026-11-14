#include "TextLayout.h"

#include <algorithm>
#include <cmath>
#include <fstream>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <fontconfig/fontconfig.h>
#include <hb-ft.h>
#include <hb.h>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Render::Typography;

namespace {
FT_Library library () {
    static FT_Library instance = nullptr;
    if (instance == nullptr && FT_Init_FreeType (&instance) != 0) {
	instance = nullptr;
    }
    return instance;
}

/** Text sizes are set at this resolution, so one point is 300 / 72 pixels */
constexpr int kResolution = 300;

bool isSpace (const char32_t c) { return c == 9 || c == 13 || c == 32; }

/** Characters that belong to the one before them, whatever font that one came from */
bool joinsPrevious (const char32_t c) {
    return c == 0x200D || (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0x0300 && c <= 0x036F)
	|| (c >= 0xE0020 && c <= 0xE007F) || c == 0x20E3;
}

struct Shaped {
    int face = 0;
    uint32_t glyph = 0;
    char32_t codepoint = 0;
    float advance = 0.0f;
    float xOffset = 0.0f;
    float yOffset = 0.0f;
};

void shapeRun (
    FontSet& fonts, const int face, const std::u32string& run, const float spacing, std::vector<Shaped>& out
) {
    if (run.empty ()) {
	return;
    }
    const auto& font = fonts.faces ()[face];
    hb_buffer_t* buffer = hb_buffer_create ();
    hb_buffer_add_utf32 (
	buffer, reinterpret_cast<const uint32_t*> (run.data ()), static_cast<int> (run.size ()), 0,
	static_cast<int> (run.size ())
    );
    hb_buffer_guess_segment_properties (buffer);
    hb_shape (font.shaper, buffer, nullptr, 0);

    unsigned int count = 0;
    const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos (buffer, &count);
    const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions (buffer, &count);
    for (unsigned int i = 0; i < count; i++) {
	const uint32_t cluster = std::min<uint32_t> (infos[i].cluster, static_cast<uint32_t> (run.size () - 1));
	out.push_back (
	    {
		.face = face,
		.glyph = infos[i].codepoint,
		.codepoint = run[cluster],
		// whole pixels, as the engine advances its pen
		.advance = static_cast<float> (positions[i].x_advance >> 6) * font.scale + spacing,
		.xOffset = static_cast<float> (positions[i].x_offset) / 64.0f * font.scale,
		.yOffset = static_cast<float> (positions[i].y_offset) / 64.0f * font.scale,
	    }
	);
    }
    hb_buffer_destroy (buffer);
}

/** Splits a line into stretches drawn by one font each and shapes them */
std::vector<Shaped> shapeLine (FontSet& fonts, const std::u32string& line, const float spacing) {
    std::vector<Shaped> out;
    std::u32string run;
    int runFace = 0;
    for (char32_t c : line) {
	if (c == 9) {
	    c = 32;
	} else if (c < 32) {
	    continue;
	}
	int face = runFace;
	if (run.empty () || !joinsPrevious (c)) {
	    // spaces stay with the font in use (when it has one), so they do not split a word's run
	    const bool keep = c == 32 && !run.empty () && FT_Get_Char_Index (fonts.faces ()[runFace].face, c) != 0;
	    face = keep ? runFace : fonts.faceFor (c);
	}
	if (face != runFace && !run.empty ()) {
	    shapeRun (fonts, runFace, run, spacing, out);
	    run.clear ();
	}
	runFace = face;
	run += c;
    }
    shapeRun (fonts, runFace, run, spacing, out);
    return out;
}

float widthOf (const std::vector<Shaped>& row) {
    float width = 0.0f;
    for (const auto& glyph : row) {
	width += glyph.advance;
    }
    return width;
}

void trimTrailingSpace (std::vector<Shaped>& row) {
    while (!row.empty () && isSpace (row.back ().codepoint)) {
	row.pop_back ();
    }
}
} // namespace

std::u32string WallpaperEngine::Render::Typography::decodeUtf8 (const std::string& text) {
    std::u32string out;
    out.reserve (text.size ());
    const size_t size = text.size ();
    for (size_t i = 0; i < size;) {
	const auto lead = static_cast<uint8_t> (text[i]);
	int extra = 0;
	char32_t value = 0;
	if (lead < 0x80) {
	    value = lead;
	} else if ((lead & 0xE0) == 0xC0) {
	    extra = 1;
	    value = lead & 0x1F;
	} else if ((lead & 0xF0) == 0xE0) {
	    extra = 2;
	    value = lead & 0x0F;
	} else if ((lead & 0xF8) == 0xF0) {
	    extra = 3;
	    value = lead & 0x07;
	} else {
	    out += U'�';
	    i++;
	    continue;
	}
	bool good = i + extra < size;
	for (int k = 1; good && k <= extra; k++) {
	    const auto next = static_cast<uint8_t> (text[i + k]);
	    if ((next & 0xC0) != 0x80) {
		good = false;
	    } else {
		value = (value << 6) | (next & 0x3F);
	    }
	}
	// overlong forms, surrogates and values past the last code point are not characters
	static const char32_t smallest[] = { 0, 0x80, 0x800, 0x10000 };
	if (good && (value < smallest[extra] || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))) {
	    good = false;
	}
	if (!good) {
	    out += U'�';
	    i++;
	    continue;
	}
	out += value;
	i += extra + 1;
    }
    return out;
}

std::string FontSet::systemFamily (const std::string& font) {
    static const std::map<std::string, std::string> families = {
	{ "systemfont_arial", "Arial" },       { "systemfont_calibri", "Calibri" },
	{ "systemfont_cambria", "Cambria" },   { "systemfont_comicsans", "Comic Sans MS" },
	{ "systemfont_consolas", "Consolas" }, { "systemfont_sansserif", "Microsoft Sans Serif" },
	{ "systemfont_segoe", "Segoe UI" },    { "systemfont_verdana", "Verdana" },
    };
    const auto found = families.find (font);
    return found == families.end () ? std::string () : found->second;
}

FontSet::FontSet (const std::string& font, const float pointSize, Loader loader) :
    m_loader (std::move (loader)),
    m_pointSize (std::clamp (std::isfinite (pointSize) ? pointSize : 32.0f, 1.0f, 256.0f)) {
    if (library () == nullptr) {
	sLog.error ("Text: FreeType could not be started");
	return;
    }

    const std::string family = systemFamily (font);
    if (!family.empty ()) {
	this->addMatch (family, 0);
    } else if (!font.empty () && font.rfind ("systemfont_", 0) != 0) {
	bool loaded = false;
	if (this->m_loader) {
	    if (auto data = this->m_loader (font); data.has_value ()) {
		loaded = this->addFace (std::make_shared<const std::vector<uint8_t>> (std::move (*data)), 0);
	    }
	}
	if (!loaded) {
	    sLog.error ("Text: cannot load font '", font, "', using a system font");
	}
    }
    if (this->m_faces.empty ()) {
	// the engine's own last resort is Arial
	this->addMatch ("Arial", 0);
    }
    if (this->m_faces.empty ()) {
	sLog.error ("Text: no usable font found");
	return;
    }

    const auto& first = this->m_faces.front ();
    const auto& metrics = first.face->size->metrics;
    this->m_ascender = std::floor (static_cast<float> (metrics.ascender >> 6) * first.scale);
    this->m_descender = std::ceil (static_cast<float> (metrics.descender >> 6) * first.scale);
    this->m_lineHeight = std::floor (static_cast<float> (metrics.height >> 6) * first.scale);
    this->m_pixelSize = static_cast<float> (metrics.y_ppem) * first.scale;
}

FontSet::~FontSet () {
    for (auto& face : this->m_faces) {
	if (face.shaper != nullptr) {
	    hb_font_destroy (face.shaper);
	}
	if (face.face != nullptr) {
	    FT_Done_Face (face.face);
	}
    }
}

bool FontSet::addFace (std::shared_ptr<const std::vector<uint8_t>> data, const int index) {
    FT_Face face = nullptr;
    if (data == nullptr || data->empty ()
	|| FT_New_Memory_Face (library (), data->data (), static_cast<FT_Long> (data->size ()), index, &face) != 0) {
	return false;
    }
    FT_Select_Charmap (face, FT_ENCODING_UNICODE);

    float scale = 1.0f;
    const float wanted = this->m_pointSize * static_cast<float> (kResolution) / 72.0f;
    if (FT_IS_SCALABLE (face)) {
	if (FT_Set_Char_Size (face, 0, static_cast<FT_F26Dot6> (this->m_pointSize * 64.0f), kResolution, kResolution)
	    != 0) {
	    FT_Done_Face (face);
	    return false;
	}
    } else {
	// fixed sizes only: take the nearest and scale it
	int best = -1;
	float bestDistance = 0.0f;
	for (int i = 0; i < face->num_fixed_sizes; i++) {
	    const float distance = std::abs (static_cast<float> (face->available_sizes[i].y_ppem) / 64.0f - wanted);
	    if (best < 0 || distance < bestDistance) {
		best = i;
		bestDistance = distance;
	    }
	}
	if (best < 0 || FT_Select_Size (face, best) != 0) {
	    FT_Done_Face (face);
	    return false;
	}
	scale = wanted / (static_cast<float> (face->available_sizes[best].y_ppem) / 64.0f);
    }

    const bool colour = FT_HAS_COLOR (face);
    hb_font_t* shaper = hb_ft_font_create_referenced (face);
    hb_ft_font_set_load_flags (shaper, colour ? FT_LOAD_COLOR : FT_LOAD_NO_BITMAP);
    std::string id = std::string (face->family_name != nullptr ? face->family_name : "?") + "/"
	+ (face->style_name != nullptr ? face->style_name : "?") + "/" + std::to_string (data->size ());
    this->m_faces.push_back (
	{ .face = face,
	  .shaper = shaper,
	  .scale = scale,
	  .colour = colour,
	  .id = std::move (id),
	  .data = std::move (data) }
    );
    return true;
}

bool FontSet::addFile (const std::string& path, const int index) {
    std::ifstream file (path, std::ios::binary);
    if (!file) {
	return false;
    }
    std::vector<uint8_t> data ((std::istreambuf_iterator<char> (file)), std::istreambuf_iterator<char> ());
    return this->addFace (std::make_shared<const std::vector<uint8_t>> (std::move (data)), index);
}

bool FontSet::addMatch (const std::string& family, const char32_t codepoint) {
    FcPattern* pattern = FcPatternCreate ();
    if (!family.empty ()) {
	FcPatternAddString (pattern, FC_FAMILY, reinterpret_cast<const FcChar8*> (family.c_str ()));
    }
    if (codepoint != 0) {
	FcCharSet* characters = FcCharSetCreate ();
	FcCharSetAddChar (characters, codepoint);
	FcPatternAddCharSet (pattern, FC_CHARSET, characters);
	FcCharSetDestroy (characters);
    }
    FcConfigSubstitute (nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute (pattern);

    FcResult result = FcResultNoMatch;
    FcPattern* match = FcFontMatch (nullptr, pattern, &result);
    bool added = false;
    if (match != nullptr) {
	FcChar8* file = nullptr;
	int index = 0;
	if (FcPatternGetString (match, FC_FILE, 0, &file) == FcResultMatch) {
	    FcPatternGetInteger (match, FC_INDEX, 0, &index);
	    added = this->addFile (reinterpret_cast<const char*> (file), index);
	}
	FcPatternDestroy (match);
    }
    FcPatternDestroy (pattern);

    if (added && codepoint != 0 && FT_Get_Char_Index (this->m_faces.back ().face, codepoint) == 0) {
	// not what was asked for
	hb_font_destroy (this->m_faces.back ().shaper);
	FT_Done_Face (this->m_faces.back ().face);
	this->m_faces.pop_back ();
	added = false;
    }
    return added;
}

int FontSet::faceFor (const char32_t codepoint) {
    if (const auto cached = this->m_faceCache.find (codepoint); cached != this->m_faceCache.end ()) {
	return cached->second;
    }
    const auto search = [this, codepoint] (const size_t from) {
	for (size_t i = from; i < this->m_faces.size (); i++) {
	    if (FT_Get_Char_Index (this->m_faces[i].face, codepoint) != 0) {
		return static_cast<int> (i);
	    }
	}
	return -1;
    };

    int face = search (0);
    if (face < 0 && !this->m_emojiTried) {
	// the emoji font Wallpaper Engine ships
	this->m_emojiTried = true;
	const size_t before = this->m_faces.size ();
	if (this->m_loader) {
	    if (auto data = this->m_loader ("fonts/TwemojiMozilla.ttf"); data.has_value ()) {
		this->addFace (std::make_shared<const std::vector<uint8_t>> (std::move (*data)), 0);
	    }
	}
	face = search (before);
    }
    if (face < 0 && this->addMatch ("", codepoint)) {
	face = static_cast<int> (this->m_faces.size ()) - 1;
    }
    if (face < 0) {
	face = 0;
    }
    this->m_faceCache[codepoint] = face;
    return face;
}

float FontSet::pixelSizeOf (const int face) const {
    const auto& font = this->m_faces[face];
    return static_cast<float> (font.face->size->metrics.y_ppem) * font.scale;
}

FontSet::GlyphBox FontSet::glyphBox (const int face, const uint32_t glyph) {
    const auto key = std::make_pair (face, glyph);
    if (const auto cached = this->m_boxes.find (key); cached != this->m_boxes.end ()) {
	return cached->second;
    }
    GlyphBox box;
    const auto& font = this->m_faces[face];
    if (font.colour) {
	// layered and bitmap colour glyphs only have a size once drawn
	if (FT_Load_Glyph (font.face, glyph, FT_LOAD_COLOR | FT_LOAD_RENDER) == 0) {
	    const FT_GlyphSlot slot = font.face->glyph;
	    box.left = static_cast<float> (slot->bitmap_left) * font.scale;
	    box.right = static_cast<float> (slot->bitmap_left + static_cast<int> (slot->bitmap.width)) * font.scale;
	    box.top = static_cast<float> (slot->bitmap_top) * font.scale;
	    box.bottom = static_cast<float> (slot->bitmap_top - static_cast<int> (slot->bitmap.rows)) * font.scale;
	}
    } else if (FT_Load_Glyph (font.face, glyph, FT_LOAD_NO_BITMAP) == 0) {
	const auto& metrics = font.face->glyph->metrics;
	box.left = static_cast<float> (metrics.horiBearingX) / 64.0f * font.scale;
	box.right = static_cast<float> (metrics.horiBearingX + metrics.width) / 64.0f * font.scale;
	box.top = static_cast<float> (metrics.horiBearingY) / 64.0f * font.scale;
	box.bottom = static_cast<float> (metrics.horiBearingY - metrics.height) / 64.0f * font.scale;
    }
    this->m_boxes[key] = box;
    return box;
}

namespace {
constexpr float kFar = 1e20f;

/** Squared distance transform of one row or column (Felzenszwalb and Huttenlocher) */
void distanceTransform1D (const float* f, const int n, float* d, int* v, float* z) {
    int k = 0;
    v[0] = 0;
    z[0] = -kFar;
    z[1] = kFar;
    for (int q = 1; q < n; q++) {
	float s;
	while (true) {
	    const int p = v[k];
	    s = ((f[q] + static_cast<float> (q) * static_cast<float> (q))
		 - (f[p] + static_cast<float> (p) * static_cast<float> (p)))
		/ (2.0f * static_cast<float> (q - p));
	    if (s > z[k] || k == 0) {
		break;
	    }
	    k--;
	}
	if (s <= z[k]) {
	    // only reachable with k == 0: the new parabola replaces the first one
	    v[0] = q;
	    z[0] = -kFar;
	    z[1] = kFar;
	    continue;
	}
	k++;
	v[k] = q;
	z[k] = s;
	z[k + 1] = kFar;
    }
    k = 0;
    for (int q = 0; q < n; q++) {
	while (z[k + 1] < static_cast<float> (q)) {
	    k++;
	}
	const auto delta = static_cast<float> (q - v[k]);
	d[q] = delta * delta + f[v[k]];
    }
}

/** Distance from every cell to the nearest cell where `inside` equals `target` (0 on those cells) */
std::vector<float>
distanceTo (const std::vector<uint8_t>& inside, const int width, const int height, const bool target) {
    std::vector<float> grid (static_cast<size_t> (width) * height);
    for (size_t i = 0; i < grid.size (); i++) {
	grid[i] = (inside[i] != 0) == target ? 0.0f : kFar;
    }
    const int longest = std::max (width, height);
    std::vector<float> f (longest), d (longest), z (longest + 1);
    std::vector<int> v (longest);
    for (int x = 0; x < width; x++) {
	for (int y = 0; y < height; y++) {
	    f[y] = grid[static_cast<size_t> (y) * width + x];
	}
	distanceTransform1D (f.data (), height, d.data (), v.data (), z.data ());
	for (int y = 0; y < height; y++) {
	    grid[static_cast<size_t> (y) * width + x] = d[y];
	}
    }
    for (int y = 0; y < height; y++) {
	float* row = &grid[static_cast<size_t> (y) * width];
	std::copy_n (row, width, f.data ());
	distanceTransform1D (f.data (), width, d.data (), v.data (), z.data ());
	for (int x = 0; x < width; x++) {
	    row[x] = std::sqrt (d[x]);
	}
    }
    return grid;
}
} // namespace

std::optional<FontSet::DistanceGlyph>
FontSet::distanceGlyph (const int face, const uint32_t glyph, const int pixelsPerEm, const int range) {
    const auto& font = this->m_faces[face];
    if (font.colour || !FT_IS_SCALABLE (font.face)) {
	return std::nullopt;
    }
    // The glyph is drawn several times larger and reduced afterwards, so the field is finer than
    // whole pixels. The face is set back to the layout size before returning.
    constexpr int kSuper = 4;
    const int margin = (range + 1) / 2;
    std::optional<DistanceGlyph> result;
    if (FT_Set_Pixel_Sizes (font.face, 0, static_cast<FT_UInt> (pixelsPerEm * kSuper)) == 0
	&& FT_Load_Glyph (font.face, glyph, FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING | FT_LOAD_RENDER) == 0
	&& font.face->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY && font.face->glyph->bitmap.width > 0
	&& font.face->glyph->bitmap.rows > 0) {
	const FT_GlyphSlot slot = font.face->glyph;
	const int inkWidth = static_cast<int> (slot->bitmap.width);
	const int inkHeight = static_cast<int> (slot->bitmap.rows);
	DistanceGlyph out;
	out.width = (inkWidth + kSuper - 1) / kSuper + 2 * margin;
	out.height = (inkHeight + kSuper - 1) / kSuper + 2 * margin;
	const int width = out.width * kSuper;
	const int height = out.height * kSuper;
	const int offset = margin * kSuper;

	std::vector<uint8_t> inside (static_cast<size_t> (width) * height, 0);
	for (int y = 0; y < inkHeight; y++) {
	    const uint8_t* row = slot->bitmap.buffer + static_cast<ptrdiff_t> (y) * slot->bitmap.pitch;
	    for (int x = 0; x < inkWidth; x++) {
		inside[static_cast<size_t> (y + offset) * width + x + offset] = row[x] > 127 ? 1 : 0;
	    }
	}
	const std::vector<float> toInside = distanceTo (inside, width, height, true);
	const std::vector<float> toOutside = distanceTo (inside, width, height, false);

	out.values.resize (static_cast<size_t> (out.width) * out.height);
	for (int y = 0; y < out.height; y++) {
	    for (int x = 0; x < out.width; x++) {
		float sum = 0.0f;
		for (int sy = 0; sy < kSuper; sy++) {
		    for (int sx = 0; sx < kSuper; sx++) {
			const size_t at = static_cast<size_t> (y * kSuper + sy) * width + x * kSuper + sx;
			// the outline runs between cells: half a cell from either side
			sum += inside[at] != 0 ? toOutside[at] - 0.5f : -(toInside[at] - 0.5f);
		    }
		}
		const float distance = sum / static_cast<float> (kSuper * kSuper * kSuper);
		const float value = 0.5f + distance / static_cast<float> (range);
		out.values[static_cast<size_t> (y) * out.width + x]
		    = static_cast<uint8_t> (std::lround (std::clamp (value, 0.0f, 1.0f) * 255.0f));
	    }
	}
	out.left = static_cast<float> (slot->bitmap_left) / static_cast<float> (kSuper) - static_cast<float> (margin);
	out.top = static_cast<float> (slot->bitmap_top) / static_cast<float> (kSuper) + static_cast<float> (margin);
	result = std::move (out);
    }

    FT_Set_Char_Size (font.face, 0, static_cast<FT_F26Dot6> (this->m_pointSize * 64.0f), kResolution, kResolution);
    hb_ft_font_changed (font.shaper);
    return result;
}

Layout WallpaperEngine::Render::Typography::layoutText (
    FontSet& fonts, const std::u32string& text, const LayoutOptions& options
) {
    Layout layout;
    if (!fonts.valid ()) {
	return layout;
    }

    std::vector<std::vector<Shaped>> rows;
    bool cut = false;
    const auto full
	= [&rows, &options] () { return options.maxRows > 0 && static_cast<int> (rows.size ()) >= options.maxRows; };

    size_t start = 0;
    while (start <= text.size () && !cut) {
	size_t end = text.find (U'\n', start);
	if (end == std::u32string::npos) {
	    end = text.size ();
	}
	if (full ()) {
	    cut = true;
	    break;
	}
	const std::vector<Shaped> shaped = shapeLine (fonts, text.substr (start, end - start), options.spacing.x);
	start = end + 1;

	std::vector<Shaped> row;
	float pen = 0.0f;
	// index in `row` of the first glyph after the last space: a row may be split there
	size_t lastBreak = 0;
	for (size_t i = 0; i < shaped.size (); i++) {
	    const Shaped& glyph = shaped[i];
	    const bool space = isSpace (glyph.codepoint);
	    if (options.maxWidth > 0.0f && !row.empty () && !space
		&& pen + glyph.xOffset + fonts.glyphBox (glyph.face, glyph.glyph).right > options.maxWidth) {
		std::vector<Shaped> carried;
		if (lastBreak > 0) {
		    carried.assign (row.begin () + static_cast<long> (lastBreak), row.end ());
		    row.resize (lastBreak);
		}
		trimTrailingSpace (row);
		rows.push_back (std::move (row));
		if (full ()) {
		    cut = true;
		    break;
		}
		row = std::move (carried);
		pen = widthOf (row);
		lastBreak = 0;
	    }
	    row.push_back (glyph);
	    pen += glyph.advance;
	    if (space) {
		lastBreak = row.size ();
	    }
	}
	if (!cut) {
	    rows.push_back (std::move (row));
	}
    }

    if (cut && options.ellipsis && !rows.empty ()) {
	const std::vector<Shaped> dots = shapeLine (fonts, U"...", options.spacing.x);
	auto& last = rows.back ();
	trimTrailingSpace (last);
	while (options.maxWidth > 0.0f && !last.empty () && widthOf (last) + widthOf (dots) > options.maxWidth) {
	    last.pop_back ();
	    trimTrailingSpace (last);
	}
	last.insert (last.end (), dots.begin (), dots.end ());
    }

    layout.rows = static_cast<int> (rows.size ());
    layout.rowAdvance = fonts.lineHeight () + options.spacing.y;

    float widest = 0.0f;
    for (const auto& row : rows) {
	layout.rowWidths.push_back (widthOf (row));
	widest = std::max (widest, layout.rowWidths.back ());
    }

    bool ink = false;
    glm::vec4 bounds (0.0f);
    for (size_t r = 0; r < rows.size (); r++) {
	float pen = 0.0f;
	if (!options.blockAlign) {
	    if (options.horizontalAlign == 1) {
		pen = std::floor ((widest - layout.rowWidths[r]) * 0.5f);
	    } else if (options.horizontalAlign == 2) {
		pen = widest - layout.rowWidths[r];
	    }
	}
	const float baseline = -static_cast<float> (r) * layout.rowAdvance;
	for (const auto& glyph : rows[r]) {
	    const PlacedGlyph placed {
		.face = glyph.face, .glyph = glyph.glyph, .x = pen + glyph.xOffset, .y = baseline + glyph.yOffset
	    };
	    pen += glyph.advance;
	    const auto box = fonts.glyphBox (glyph.face, glyph.glyph);
	    if (box.right <= box.left || box.top <= box.bottom) {
		continue;
	    }
	    layout.glyphs.push_back (placed);
	    const glm::vec4 glyphBounds (
		placed.x + box.left, placed.y + box.bottom, placed.x + box.right, placed.y + box.top
	    );
	    if (!ink) {
		bounds = glyphBounds;
		ink = true;
	    } else {
		bounds = { std::min (bounds.x, glyphBounds.x), std::min (bounds.y, glyphBounds.y),
			   std::max (bounds.z, glyphBounds.z), std::max (bounds.w, glyphBounds.w) };
	    }
	}
    }
    // The box is as tall as the rows themselves (ascender of the first to descender of the last),
    // not just the ink: effects such as Perspective need that room above and below the glyphs.
    const float rowsBottom
	= fonts.descender () - static_cast<float> (std::max (layout.rows - 1, 0)) * layout.rowAdvance;
    if (!ink) {
	// nothing to draw (spaces only)
	bounds = { 0.0f, rowsBottom, widest, fonts.ascender () };
    } else {
	bounds.y = std::min (bounds.y, rowsBottom);
	bounds.w = std::max (bounds.w, fonts.ascender ());
    }
    // whole pixels, so the picture of the text lines up with them
    layout.bounds = { std::floor (bounds.x), std::floor (bounds.y), std::ceil (bounds.z), std::ceil (bounds.w) };

    const glm::vec2 size = layout.size ();
    if (options.horizontalAlign == 0) {
	layout.pivot.x = size.x * 0.5f;
    } else if (options.horizontalAlign == 2) {
	layout.pivot.x = -size.x * 0.5f;
    }
    const float middle = (layout.bounds.y + layout.bounds.w) * 0.5f;
    const float below = static_cast<float> (std::max (layout.rows - 1, 0)) * layout.rowAdvance;
    float reference = middle;
    if (options.verticalAlign == 0) {
	reference = fonts.descender () - below;
    } else if (options.verticalAlign == 1) {
	reference = (fonts.ascender () - below) * 0.5f;
    } else if (options.verticalAlign == 2) {
	reference = fonts.ascender ();
    }
    layout.pivot.y = middle - reference;
    return layout;
}

Bitmap WallpaperEngine::Render::Typography::rasterize (
    FontSet& fonts, const Layout& layout, const int maxSide, const GlyphKind kind
) {
    Bitmap bitmap;
    const glm::vec2 size = layout.size ();
    bitmap.width = std::clamp (static_cast<int> (size.x), 1, std::max (maxSide, 1));
    bitmap.height = std::clamp (static_cast<int> (size.y), 1, std::max (maxSide, 1));
    bitmap.rgba.assign (static_cast<size_t> (bitmap.width) * bitmap.height * 4, 0);
    // plain glyphs only add coverage: start from white so edges do not darken when filtered
    for (size_t i = 0; i < bitmap.rgba.size (); i += 4) {
	bitmap.rgba[i] = bitmap.rgba[i + 1] = bitmap.rgba[i + 2] = 255;
    }

    const auto put = [&bitmap] (const int x, const int y, const glm::vec3& rgb, const float alpha) {
	if (x < 0 || y < 0 || x >= bitmap.width || y >= bitmap.height || alpha <= 0.0f) {
	    return;
	}
	uint8_t* pixel = &bitmap.rgba[(static_cast<size_t> (y) * bitmap.width + x) * 4];
	const float under = static_cast<float> (pixel[3]) / 255.0f;
	const float out = alpha + under * (1.0f - alpha);
	for (int c = 0; c < 3; c++) {
	    const float mixed
		= (rgb[c] * alpha + static_cast<float> (pixel[c]) / 255.0f * under * (1.0f - alpha)) / out;
	    pixel[c] = static_cast<uint8_t> (std::clamp (mixed, 0.0f, 1.0f) * 255.0f + 0.5f);
	}
	pixel[3] = static_cast<uint8_t> (std::clamp (out, 0.0f, 1.0f) * 255.0f + 0.5f);
    };

    for (const auto& placed : layout.glyphs) {
	const auto& font = fonts.faces ()[placed.face];
	if ((kind == GlyphKind::Plain && font.colour) || (kind == GlyphKind::Colour && !font.colour)) {
	    continue;
	}
	const FT_Int32 flags = FT_LOAD_RENDER | (font.colour ? FT_LOAD_COLOR : FT_LOAD_NO_BITMAP);
	if (FT_Load_Glyph (font.face, placed.glyph, flags) != 0) {
	    continue;
	}
	const FT_GlyphSlot slot = font.face->glyph;
	const FT_Bitmap& source = slot->bitmap;
	if (source.width == 0 || source.rows == 0) {
	    continue;
	}
	const bool bgra = source.pixel_mode == FT_PIXEL_MODE_BGRA;
	if (!bgra && source.pixel_mode != FT_PIXEL_MODE_GRAY) {
	    continue;
	}
	const auto texel = [&source, bgra] (int x, int y) {
	    x = std::clamp (x, 0, static_cast<int> (source.width) - 1);
	    y = std::clamp (y, 0, static_cast<int> (source.rows) - 1);
	    const uint8_t* p = source.buffer + static_cast<ptrdiff_t> (y) * source.pitch + x * (bgra ? 4 : 1);
	    if (!bgra) {
		// premultiplied white
		const float a = static_cast<float> (p[0]) / 255.0f;
		return glm::vec4 (a, a, a, a);
	    }
	    return glm::vec4 (p[2], p[1], p[0], p[3]) / 255.0f;
	};

	// top left of the glyph picture in the bitmap (y down)
	const float left = placed.x + static_cast<float> (slot->bitmap_left) * font.scale - layout.bounds.x;
	const float top = layout.bounds.w - (placed.y + static_cast<float> (slot->bitmap_top) * font.scale);
	const int width = std::max (1, static_cast<int> (std::lround (static_cast<float> (source.width) * font.scale)));
	const int height = std::max (1, static_cast<int> (std::lround (static_cast<float> (source.rows) * font.scale)));
	const int originX = static_cast<int> (std::lround (left));
	const int originY = static_cast<int> (std::lround (top));
	for (int y = 0; y < height; y++) {
	    for (int x = 0; x < width; x++) {
		glm::vec4 colour;
		if (font.scale == 1.0f) {
		    colour = texel (x, y);
		} else {
		    // bilinear read of the fixed-size picture
		    const float sx = (static_cast<float> (x) + 0.5f) / font.scale - 0.5f;
		    const float sy = (static_cast<float> (y) + 0.5f) / font.scale - 0.5f;
		    const int x0 = static_cast<int> (std::floor (sx));
		    const int y0 = static_cast<int> (std::floor (sy));
		    const float tx = sx - static_cast<float> (x0);
		    const float ty = sy - static_cast<float> (y0);
		    colour = glm::mix (
			glm::mix (texel (x0, y0), texel (x0 + 1, y0), tx),
			glm::mix (texel (x0, y0 + 1), texel (x0 + 1, y0 + 1), tx), ty
		    );
		}
		if (colour.a <= 0.0f) {
		    continue;
		}
		put (originX + x, originY + y, glm::vec3 (colour) / colour.a, colour.a);
	    }
	}
    }
    return bitmap;
}
