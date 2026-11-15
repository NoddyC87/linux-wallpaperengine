#pragma once

#include <memory>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

namespace WallpaperEngine::Render::Shaders {
class GLSLContext {
public:
    /**
     * Types of shaders
     */
    enum UnitType { UnitType_Vertex = 0, UnitType_Fragment = 1 };

    GLSLContext ();
    ~GLSLContext ();

    [[nodiscard]] std::pair<std::string, std::string> toGlsl (const std::string& vertex, const std::string& fragment);

    /** Translated sources of one program; all empty when anything failed to compile or link */
    struct Program {
	std::string vertex;
	std::string fragment;
	/** Empty when the program has no geometry stage */
	std::string geometry;
    };

    /**
     * Same as toGlsl with an optional geometry stage between vertex and fragment
     * (pass an empty string for none)
     */
    [[nodiscard]] Program toGlsl (const std::string& vertex, const std::string& fragment, const std::string& geometry);

private:
    /** The translation itself; toGlsl keeps its results */
    [[nodiscard]] Program
    translate (const std::string& vertex, const std::string& fragment, const std::string& geometry);

public:
    [[nodiscard]] static GLSLContext& get ();

private:
    static std::unique_ptr<GLSLContext> sInstance;
};
} // namespace WallpaperEngine::Render::Shaders