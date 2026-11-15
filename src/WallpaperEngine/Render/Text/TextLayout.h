#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

struct FT_FaceRec_;
struct hb_font_t;

namespace WallpaperEngine::Render::Typography {
/** UTF-8 to code points; bytes that are not valid UTF-8 become U+FFFD */
[[nodiscard]] std::u32string decodeUtf8 (const std::string& text);

/**
 * The fonts one text layer draws with: the font it names, then fallbacks for the characters
 * that font lacks (the emoji font shipped with Wallpaper Engine, then whatever the system offers
 * for the character), all set to the same size.
 *
 * Sizes follow Wallpaper Engine: the point size is clamped to 1-256 and set at 300 dpi.
 * `systemfont_*` names are Windows fonts there; here fontconfig picks the nearest installed font.
 */
class FontSet {
public:
    /** Reads a file of the wallpaper or of the assets folder; nothing when it does not exist */
    using Loader = std::function<std::optional<std::vector<uint8_t>> (const std::string& name)>;

    struct Face {
	FT_FaceRec_* face = nullptr;
	hb_font_t* shaper = nullptr;
	/** Bitmap-only fonts come in fixed sizes: glyphs and advances are multiplied by this */
	float scale = 1.0f;
	bool colour = false;
	/** Tells the same font apart from others across text layers (family, style, file size) */
	std::string id;
	std::shared_ptr<const std::vector<uint8_t>> data;
    };

    /** Ink box of a glyph relative to its origin, y up, in pixels */
    struct GlyphBox {
	float left = 0.0f;
	float right = 0.0f;
	float bottom = 0.0f;
	float top = 0.0f;
    };

    FontSet (const std::string& font, float pointSize, Loader loader);
    ~FontSet ();
    FontSet (const FontSet&) = delete;
    FontSet& operator= (const FontSet&) = delete;

    /** False when not even a fallback font could be opened */
    [[nodiscard]] bool valid () const { return !this->m_faces.empty (); }
    /** Index of the first font that has the character (0 when none has) */
    [[nodiscard]] int faceFor (char32_t codepoint);
    [[nodiscard]] const std::vector<Face>& faces () const { return this->m_faces; }
    [[nodiscard]] GlyphBox glyphBox (int face, uint32_t glyph);

    /**
     * A glyph as a multi-channel signed distance field: three bytes per pixel whose median is 128
     * on the outline, more inside and less outside
     */
    struct DistanceGlyph {
	int width = 0;
	int height = 0;
	/** RGB, top row first */
	std::vector<uint8_t> values;
	/** The picture's left and top edge relative to the glyph origin, in its own pixels (top: y up) */
	float left = 0.0f;
	float top = 0.0f;
    };
    /**
     * Makes the distance field of an outline glyph at `pixelsPerEm`, `range` pixels of distance
     * mapped onto 0-255 and half of that as margin around the ink. Nothing for bitmap and colour
     * glyphs, and for glyphs without ink.
     */
    [[nodiscard]] std::optional<DistanceGlyph> distanceGlyph (int face, uint32_t glyph, int pixelsPerEm, int range);

    /** Whole pixels, from the first font: ascender (up), descender (negative), line height */
    [[nodiscard]] float ascender () const { return this->m_ascender; }
    [[nodiscard]] float descender () const { return this->m_descender; }
    [[nodiscard]] float lineHeight () const { return this->m_lineHeight; }
    /** Pixels per em of the first font */
    [[nodiscard]] float pixelSize () const { return this->m_pixelSize; }
    /** Pixels per em one of the fonts is laid out at */
    [[nodiscard]] float pixelSizeOf (int face) const;

    /** The Windows font family a `systemfont_*` name stands for (empty for other names) */
    [[nodiscard]] static std::string systemFamily (const std::string& font);

private:
    bool addFace (std::shared_ptr<const std::vector<uint8_t>> data, int index);
    bool addFile (const std::string& path, int index);
    bool addMatch (const std::string& family, char32_t codepoint);

    Loader m_loader;
    float m_pointSize;
    std::vector<Face> m_faces;
    std::map<char32_t, int> m_faceCache;
    std::map<std::pair<int, uint32_t>, GlyphBox> m_boxes;
    bool m_emojiTried = false;
    float m_ascender = 0.0f;
    float m_descender = 0.0f;
    float m_lineHeight = 0.0f;
    float m_pixelSize = 0.0f;
};

struct LayoutOptions {
    /** Extra advance after every glyph (x) and extra line height (y) */
    glm::vec2 spacing = glm::vec2 (0.0f);
    /** 0 left, 1 centre, 2 right */
    int horizontalAlign = 1;
    /** 0 bottom, 1 centre, 2 top */
    int verticalAlign = 1;
    /** Wrap rows wider than this (0: no wrapping) */
    float maxWidth = 0.0f;
    /** Keep at most this many rows (0: all) */
    int maxRows = 0;
    /** Mark text cut by `maxRows` with an ellipsis */
    bool ellipsis = false;
    /** Rows keep a common left edge; only the block as a whole follows the alignment */
    bool blockAlign = false;
};

struct PlacedGlyph {
    int face = 0;
    uint32_t glyph = 0;
    /** Glyph origin: x to the right, y up, the first row's baseline at 0 */
    float x = 0.0f;
    float y = 0.0f;
};

struct Layout {
    std::vector<PlacedGlyph> glyphs;
    /** Box of the text: the ink sideways, the full rows (or the ink where it sticks out) in height: x0, y0 (bottom),
     * x1, y1 (top) */
    glm::vec4 bounds = glm::vec4 (0.0f);
    /** Distance between baselines */
    float rowAdvance = 0.0f;
    int rows = 0;
    std::vector<float> rowWidths;
    /**
     * Where the centre of the box goes relative to the layer's origin: left-aligned text starts
     * at the origin, right-aligned text ends there; vertically the top of the first row, the
     * bottom of the last row or the middle of the rows sits on the origin, by the font's ascender
     * and descender, not by the ink.
     */
    glm::vec2 pivot = glm::vec2 (0.0f);

    [[nodiscard]] glm::vec2 size () const { return { bounds.z - bounds.x, bounds.w - bounds.y }; }
};

[[nodiscard]] Layout layoutText (FontSet& fonts, const std::u32string& text, const LayoutOptions& options);

struct Bitmap {
    int width = 0;
    int height = 0;
    /** Straight alpha; plain glyphs are white, colour glyphs keep their colours. Top row first. */
    std::vector<uint8_t> rgba;
};

enum class GlyphKind { All, Plain, Colour };

/**
 * Draws the layout's box (at most `maxSide` pixels on a side: the rest is cut off), all glyphs
 * or only the plain or the colour ones
 */
[[nodiscard]] Bitmap rasterize (FontSet& fonts, const Layout& layout, int maxSide, GlyphKind kind = GlyphKind::All);
} // namespace WallpaperEngine::Render::Typography
