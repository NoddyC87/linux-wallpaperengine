#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <memory>

#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Text/TextLayout.h"

// Forward-declare FreeType types to avoid leaking the header into users.
struct FT_LibraryRec_;
struct FT_FaceRec_;
typedef struct FT_LibraryRec_* FT_Library;
typedef struct FT_FaceRec_* FT_Face;

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
using namespace WallpaperEngine::Data::Model;

/**
 * A text layer.
 *
 * The text is laid out by Typography (fonts, shaping, rows, pivot) and drawn with the `font`
 * shader that ships with Wallpaper Engine, the way its own font materials use it:
 *
 *  - plain text is one picture of the glyphs' coverage, drawn by the shader's basic path;
 *  - text with an outline, blur or drop shadow (or the `msdf` switch) is drawn glyph by glyph
 *    from a shared atlas of signed distance fields, by the shader's distance path;
 *  - colour glyphs (emoji) are a second picture drawn with the COLORFONT option.
 *
 * A text layer with effects draws into its own render target and an image layer built by the
 * parser runs the effects on it.
 */
class CText final : public CObject {
public:
    CText (Wallpapers::CScene& scene, const Text& text);
    ~CText () override;

    void setup () override;
    void render () override;
    /** A script changed the font, the alignment or a limit: lay the text out again */
    void layoutChanged () { m_layoutChanged = true; }
    /** The layer that draws the text through its effects; null for a text without effects */
    [[nodiscard]] CImage* effectLayer () const { return m_effectLayer.get (); }
    [[nodiscard]] bool isOwnVisible () const override;

private:
    /** Lays the text out again and rebuilds what is drawn from it */
    void rebuild (const std::string& text);
    void buildPictures ();
    void buildGlyphMesh ();
    void uploadQuadVertices ();
    /** Outline, blur or shadow in use (or `msdf` set): glyphs are drawn from distance fields */
    bool m_layoutChanged = false;
    /** The text to draw now: what the scene, a user property or a script last gave */
    [[nodiscard]] std::string currentText () const;
    [[nodiscard]] bool distanceMode () const;
    /** Background panel, then the glyphs; `mvp` takes the text's own space (y up, box centred) */
    void draw (const glm::mat4& mvp, const glm::vec4& color);

    /** Shift (scene space) that keeps an anchored layer on its edge of the visible screen */
    [[nodiscard]] glm::vec3 anchorShift () const;

    const Text& m_text;
    std::string m_lastRenderedText;
    float m_lastPointSize = 0.0f;
    bool m_lastDistanceMode = false;
    uint64_t m_atlasGeneration = 0;

    std::unique_ptr<Typography::FontSet> m_fonts;
    Typography::Layout m_layout;

    /** Coverage of the plain glyphs and the colour glyphs, each the size of the text's box */
    GLuint m_plainTexture = 0;
    GLuint m_colourTexture = 0;
    bool m_hasPlain = false;
    bool m_hasColour = false;
    /** One quad the size of the pictures */
    GLuint m_quadVao = 0;
    GLuint m_quadVbo = 0;
    /** One quad per glyph, reading the distance atlas */
    GLuint m_glyphVao = 0;
    GLuint m_glyphVbo = 0;
    GLsizei m_glyphVertices = 0;

    glm::ivec2 m_textureSize = { 0, 0 };
    glm::vec2 m_quadSize = { 0.0f, 0.0f };
    // moves the quad off center when clipped text keeps only its start
    glm::vec2 m_quadOffset = { 0.0f, 0.0f };

    bool m_valid = false;

    // Text with effects: glyphs go into this render target, then the effect layer (an image
    // layer built by the parser) runs the effect chain and composites it into the scene.
    std::shared_ptr<const CFBO> m_target;
    std::unique_ptr<class CImage> m_effectLayer;
    glm::ivec2 m_targetSize = { 0, 0 };
    void ensureEffectLayer ();
    void renderIntoTarget (const glm::vec4& color, float alpha);
};
} // namespace WallpaperEngine::Render::Objects
