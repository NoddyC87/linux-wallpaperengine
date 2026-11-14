#pragma once

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace WallpaperEngine::Render::Shaders {
/**
 * The source-level steps Wallpaper Engine runs on a shader before compiling it, reproduced so the
 * same shader text means the same thing here:
 *
 *  - `#include "file"` at the start of a line is replaced by the file's text, recursively; a
 *    file is only ever included once per shader.
 *  - `#if`, `#ifdef`, `#ifndef`, `#elif`, `#else`, `#endif` are resolved here. The lines of
 *    branches that are not taken, and the directives themselves, are blanked (the line count is
 *    kept). An identifier that is not defined counts as 0 in `#if`.
 *  - `#define` and `#undef` are tracked for those conditions and left in the text.
 *  - Declarations (`uniform`, `varying`, `attribute`, `in`, `out` at the start of a line) can be
 *    collected and moved to the top, because Wallpaper Engine regenerates them there: shader
 *    code may use a uniform that is declared further down, or in a later include.
 */
class ShaderPreprocessor {
public:
    using Defines = std::map<std::string, std::string>;
    /** Returns the text of an include, or nothing when the file does not exist */
    using IncludeLoader = std::function<std::optional<std::string> (const std::string& name)>;

    /** Replaces `#include` lines by the files they name */
    [[nodiscard]] static std::string expandIncludes (const std::string& source, const IncludeLoader& loader);

    /**
     * Resolves conditional directives. `defines` is the starting set (it always gets
     * SHADERVERSION) and holds every definition in effect at the end.
     */
    [[nodiscard]] static std::string resolveConditionals (const std::string& source, Defines& defines);

    /** Value of an `#if` expression */
    [[nodiscard]] static int evaluate (const std::string& expression, const Defines& defines);

    struct Declaration {
	/** attribute, varying, uniform, in or out */
	std::string kind;
	std::string type;
	std::string name;
	/** Text between the brackets, empty when not an array */
	std::string arraySize;
	/** The whole line as written, comment included */
	std::string line;
    };

    /**
     * Takes the declaration lines out of `source` (blanking them) and returns them in order.
     * Run after resolveConditionals, so only declarations that are in effect are found.
     */
    [[nodiscard]] static std::vector<Declaration> extractDeclarations (std::string& source);

private:
    static void expandInto (
	const std::string& source, const IncludeLoader& loader, std::set<std::string>& included, std::string& out,
	int depth
    );
};
} // namespace WallpaperEngine::Render::Shaders
