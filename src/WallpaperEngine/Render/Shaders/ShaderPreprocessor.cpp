#include "ShaderPreprocessor.h"

#include <cctype>
#include <cstdint>
#include <regex>
#include <sstream>

using namespace WallpaperEngine::Render::Shaders;

namespace {
bool isIdentifierStart (const char c) { return std::isalpha (static_cast<unsigned char> (c)) != 0 || c == '_'; }
bool isIdentifierPart (const char c) { return std::isalnum (static_cast<unsigned char> (c)) != 0 || c == '_'; }

/**
 * `#if` expressions: signed 32-bit integers, C operators without `?:`, `defined X` and
 * `defined(X)`. Defined identifiers are replaced by their text; anything else is 0.
 */
class Expression {
public:
    Expression (const std::string& text, const ShaderPreprocessor::Defines& defines) : m_defines (defines) {
	m_stack.push_back ({ text, 0 });
	this->next ();
    }

    int parse () { return this->logicalOr (); }

private:
    enum class Kind { End, Number, Identifier, Open, Close, Operator, Other };
    struct Token {
	Kind kind = Kind::End;
	std::string text;
	int value = 0;
    };
    struct Source {
	std::string text;
	size_t position;
    };

    const ShaderPreprocessor::Defines& m_defines;
    std::vector<Source> m_stack;
    Token m_token;
    /** Set while reading the operand of `defined`, which must not be replaced by its value */
    bool m_noExpand = false;

    [[nodiscard]] bool is (const char* op) const { return m_token.kind == Kind::Operator && m_token.text == op; }

    void next () {
	for (;;) {
	    if (m_stack.empty ()) {
		m_token = {};
		return;
	    }
	    auto& [text, pos] = m_stack.back ();

	    // blanks and comments
	    for (;;) {
		while (pos < text.size () && std::isspace (static_cast<unsigned char> (text[pos])) != 0) {
		    pos++;
		}
		if (text.compare (pos, 2, "//") == 0) {
		    pos = text.size ();
		} else if (text.compare (pos, 2, "/*") == 0) {
		    const auto close = text.find ("*/", pos + 2);
		    pos = close == std::string::npos ? text.size () : close + 2;
		} else {
		    break;
		}
	    }

	    if (pos >= text.size ()) {
		// the end of a macro's text: carry on where the macro was used
		m_stack.pop_back ();
		continue;
	    }

	    const char c = text[pos];
	    if (std::isdigit (static_cast<unsigned char> (c)) != 0) {
		int64_t value = 0;
		if (c == '0' && pos + 1 < text.size () && (text[pos + 1] == 'x' || text[pos + 1] == 'X')) {
		    pos += 2;
		    while (pos < text.size () && std::isxdigit (static_cast<unsigned char> (text[pos])) != 0) {
			const char d = static_cast<char> (std::tolower (static_cast<unsigned char> (text[pos++])));
			value = value * 16 + (d >= 'a' ? d - 'a' + 10 : d - '0');
		    }
		} else {
		    while (pos < text.size () && std::isdigit (static_cast<unsigned char> (text[pos])) != 0) {
			value = value * 10 + (text[pos++] - '0');
		    }
		    // a fraction is read past and dropped
		    if (pos < text.size () && text[pos] == '.') {
			pos++;
			while (pos < text.size () && std::isdigit (static_cast<unsigned char> (text[pos])) != 0) {
			    pos++;
			}
		    }
		}
		while (pos < text.size () && std::string ("uUfFlL").find (text[pos]) != std::string::npos) {
		    pos++;
		}
		m_token = { Kind::Number, "", static_cast<int> (value) };
		return;
	    }

	    if (isIdentifierStart (c)) {
		const size_t start = pos;
		while (pos < text.size () && isIdentifierPart (text[pos])) {
		    pos++;
		}
		std::string name = text.substr (start, pos - start);
		if (name != "defined" && !m_noExpand) {
		    if (const auto found = m_defines.find (name); found != m_defines.end () && m_stack.size () < 99) {
			m_stack.push_back ({ found->second, 0 });
			continue;
		    }
		}
		m_token = { Kind::Identifier, std::move (name), 0 };
		return;
	    }

	    if (c == '(') {
		pos++;
		m_token = { Kind::Open, "(", 0 };
		return;
	    }
	    if (c == ')') {
		pos++;
		m_token = { Kind::Close, ")", 0 };
		return;
	    }

	    for (const char* op : { "==", "!=", "<=", ">=", "&&", "||", "<<", ">>" }) {
		if (text.compare (pos, 2, op) == 0) {
		    pos += 2;
		    m_token = { Kind::Operator, op, 0 };
		    return;
		}
	    }
	    if (std::string ("!<>+-*/%&|^~").find (c) != std::string::npos) {
		pos++;
		m_token = { Kind::Operator, std::string (1, c), 0 };
		return;
	    }

	    pos++;
	    m_token = { Kind::Other, std::string (1, c), 0 };
	    return;
	}
    }

    int logicalOr () {
	int value = this->logicalAnd ();
	while (this->is ("||")) {
	    this->next ();
	    const int right = this->logicalAnd ();
	    value = (value != 0 || right != 0) ? 1 : 0;
	}
	return value;
    }

    int logicalAnd () {
	int value = this->bitOr ();
	while (this->is ("&&")) {
	    this->next ();
	    const int right = this->bitOr ();
	    value = (value != 0 && right != 0) ? 1 : 0;
	}
	return value;
    }

    int bitOr () {
	int value = this->bitXor ();
	while (this->is ("|")) {
	    this->next ();
	    value |= this->bitXor ();
	}
	return value;
    }

    int bitXor () {
	int value = this->bitAnd ();
	while (this->is ("^")) {
	    this->next ();
	    value ^= this->bitAnd ();
	}
	return value;
    }

    int bitAnd () {
	int value = this->equality ();
	while (this->is ("&")) {
	    this->next ();
	    value &= this->equality ();
	}
	return value;
    }

    int equality () {
	int value = this->relational ();
	while (this->is ("==") || this->is ("!=")) {
	    const bool equal = this->is ("==");
	    this->next ();
	    const int right = this->relational ();
	    value = (equal ? value == right : value != right) ? 1 : 0;
	}
	return value;
    }

    int relational () {
	int value = this->shift ();
	while (this->is ("<") || this->is ("<=") || this->is (">") || this->is (">=")) {
	    const std::string op = m_token.text;
	    this->next ();
	    const int right = this->shift ();
	    value = (op == "<"        ? value < right
			 : op == "<=" ? value <= right
			 : op == ">"  ? value > right
				      : value >= right)
		? 1
		: 0;
	}
	return value;
    }

    int shift () {
	int value = this->additive ();
	while (this->is ("<<") || this->is (">>")) {
	    const bool left = this->is ("<<");
	    this->next ();
	    const int amount = this->additive ();
	    if (amount < 0 || amount >= 32) {
		value = 0;
	    } else {
		value = left ? static_cast<int> (static_cast<uint32_t> (value) << amount) : value >> amount;
	    }
	}
	return value;
    }

    int additive () {
	int value = this->multiplicative ();
	while (this->is ("+") || this->is ("-")) {
	    const bool add = this->is ("+");
	    this->next ();
	    const int right = this->multiplicative ();
	    value = static_cast<int> (
		add ? static_cast<uint32_t> (value) + static_cast<uint32_t> (right)
		    : static_cast<uint32_t> (value) - static_cast<uint32_t> (right)
	    );
	}
	return value;
    }

    int multiplicative () {
	int value = this->unary ();
	while (this->is ("*") || this->is ("/") || this->is ("%")) {
	    const char op = m_token.text[0];
	    this->next ();
	    const int right = this->unary ();
	    if (op == '*') {
		value = static_cast<int> (static_cast<uint32_t> (value) * static_cast<uint32_t> (right));
	    } else if (right == 0 || (value == INT32_MIN && right == -1)) {
		// dividing by zero gives 0 instead of an error
		value = 0;
	    } else {
		value = op == '/' ? value / right : value % right;
	    }
	}
	return value;
    }

    int unary () {
	if (this->is ("!")) {
	    this->next ();
	    return this->unary () == 0 ? 1 : 0;
	}
	if (this->is ("~")) {
	    this->next ();
	    return ~this->unary ();
	}
	if (this->is ("-")) {
	    this->next ();
	    return static_cast<int> (0u - static_cast<uint32_t> (this->unary ()));
	}
	if (this->is ("+")) {
	    this->next ();
	    return this->unary ();
	}
	return this->primary ();
    }

    int primary () {
	if (m_token.kind == Kind::Number) {
	    const int value = m_token.value;
	    this->next ();
	    return value;
	}
	if (m_token.kind == Kind::Identifier && m_token.text == "defined") {
	    // defined X or defined(X): the name is taken as written
	    m_noExpand = true;
	    this->next ();
	    const bool parenthesised = m_token.kind == Kind::Open;
	    if (parenthesised) {
		this->next ();
	    }
	    const bool known = m_token.kind == Kind::Identifier && m_defines.contains (m_token.text);
	    m_noExpand = false;
	    this->next ();
	    if (parenthesised && m_token.kind == Kind::Close) {
		this->next ();
	    }
	    return known ? 1 : 0;
	}
	if (m_token.kind == Kind::Identifier) {
	    // not defined: 0
	    this->next ();
	    return 0;
	}
	if (m_token.kind == Kind::Open) {
	    this->next ();
	    const int value = this->logicalOr ();
	    if (m_token.kind == Kind::Close) {
		this->next ();
	    }
	    return value;
	}
	// anything unexpected is skipped and counts as 0
	if (m_token.kind != Kind::End) {
	    this->next ();
	}
	return 0;
    }
};

std::string trim (const std::string& text) {
    const auto first = text.find_first_not_of (" \t\r\n");
    if (first == std::string::npos) {
	return "";
    }
    return text.substr (first, text.find_last_not_of (" \t\r\n") - first + 1);
}
} // namespace

int ShaderPreprocessor::evaluate (const std::string& expression, const Defines& defines) {
    return Expression (expression, defines).parse ();
}

std::string ShaderPreprocessor::expandIncludes (const std::string& source, const IncludeLoader& loader) {
    std::set<std::string> included;
    std::string out;
    out.reserve (source.size () * 2);
    expandInto (source, loader, included, out, 0);
    return out;
}

void ShaderPreprocessor::expandInto (
    const std::string& source, const IncludeLoader& loader, std::set<std::string>& included, std::string& out,
    const int depth
) {
    std::istringstream lines (source);
    std::string line;
    while (std::getline (lines, line)) {
	if (!line.empty () && line.back () == '\r') {
	    line.pop_back ();
	}
	// only at the very start of a line, as Wallpaper Engine reads it
	if (line.compare (0, 8, "#include") == 0) {
	    const auto open = line.find ('"');
	    const auto close = open == std::string::npos ? open : line.find ('"', open + 1);
	    if (close != std::string::npos) {
		const std::string name = line.substr (open + 1, close - open - 1);
		if (included.insert (name).second && depth < 32) {
		    if (const auto text = loader (name); text.has_value ()) {
			out += "// include " + name + "\n";
			expandInto (*text, loader, included, out, depth + 1);
			out += "// end of include " + name + "\n";
			continue;
		    }
		    out += "// include " + name + " not found\n";
		    continue;
		}
		out += "// include " + name + " already included\n";
		continue;
	    }
	}
	out += line;
	out += '\n';
    }
}

std::string ShaderPreprocessor::resolveConditionals (const std::string& source, Defines& defines) {
    defines.insert_or_assign ("SHADERVERSION", "69");

    struct Block {
	/** This branch is the one being kept */
	bool active;
	/** Some branch of this #if chain has been kept already */
	bool taken;
	/** Everything around this block is being kept */
	bool parentActive;
    };
    std::vector<Block> blocks;
    const auto active = [&blocks] () { return blocks.empty () || blocks.back ().active; };

    static const std::regex directive (R"(^[ \t]*#[ \t]*(\w+)[ \t]*(.*)$)");

    std::string out;
    out.reserve (source.size ());
    bool inComment = false;

    std::istringstream lines (source);
    std::string line;
    while (std::getline (lines, line)) {
	if (!line.empty () && line.back () == '\r') {
	    line.pop_back ();
	}

	// the line without block comments, cut at a line comment: this is what a directive is read from
	std::string code;
	code.reserve (line.size ());
	for (size_t i = 0; i < line.size (); i++) {
	    if (inComment) {
		if (line.compare (i, 2, "*/") == 0) {
		    inComment = false;
		    i++;
		}
		code += ' ';
		continue;
	    }
	    if (line.compare (i, 2, "/*") == 0) {
		inComment = true;
		i++;
		code += ' ';
		continue;
	    }
	    if (line.compare (i, 2, "//") == 0) {
		break;
	    }
	    code += line[i];
	}

	std::smatch match;
	if (!std::regex_match (code, match, directive)) {
	    // ordinary text: kept in a branch that is taken, blanked otherwise
	    out += active () ? line : std::string (line.size (), ' ');
	    out += '\n';
	    continue;
	}

	const std::string name = match[1].str ();
	const std::string rest = trim (match[2].str ());
	bool blank = true;

	if (name == "ifdef" || name == "ifndef" || name == "if") {
	    const bool parentActive = active ();
	    bool condition = false;
	    if (parentActive) {
		if (name == "if") {
		    condition = evaluate (rest, defines) != 0;
		} else {
		    const std::string symbol = rest.substr (0, rest.find_first_of (" \t"));
		    condition = defines.contains (symbol) == (name == "ifdef");
		}
	    }
	    blocks.push_back ({ parentActive && condition, parentActive && condition, parentActive });
	} else if (name == "elif" || name == "else") {
	    if (!blocks.empty ()) {
		auto& block = blocks.back ();
		const bool condition
		    = block.parentActive && !block.taken && (name == "else" || evaluate (rest, defines) != 0);
		block.active = condition;
		block.taken = block.taken || condition;
	    }
	} else if (name == "endif") {
	    if (!blocks.empty ()) {
		blocks.pop_back ();
	    }
	} else if (name == "define" && active ()) {
	    const auto split = rest.find_first_of (" \t");
	    const std::string symbol = rest.substr (0, split);
	    const std::string value = split == std::string::npos ? "" : trim (rest.substr (split));
	    // a macro with parameters is kept under its own odd name and never matters to #if
	    defines.insert_or_assign (symbol, value.empty () ? "1" : value);
	    blank = false;
	} else if (name == "undef" && active ()) {
	    defines.erase (rest.substr (0, rest.find_first_of (" \t")));
	    blank = false;
	} else {
	    // any other directive passes through when its branch is taken
	    blank = !active ();
	}

	out += blank ? std::string (line.size (), ' ') : line;
	out += '\n';
    }

    return out;
}

std::vector<ShaderPreprocessor::Declaration> ShaderPreprocessor::extractDeclarations (std::string& source) {
    // qualifier at the very start of the line, optional precision or interpolation words, a type,
    // a name, an optional array size, then ";" and whatever comment follows
    static const std::regex declaration (
	R"(^(attribute|varying|uniform|in|out)[ \t]+((?:(?:lowp|mediump|highp|flat|smooth|noperspective|centroid|const)[ \t]+)*)(\w+)[ \t]+(\w+)[ \t]*(?:\[[ \t]*([\w \t+*/-]+?)[ \t]*\])?[ \t]*;(.*)$)"
    );

    std::vector<Declaration> found;
    std::string out;
    out.reserve (source.size ());

    std::istringstream lines (source);
    std::string line;
    while (std::getline (lines, line)) {
	std::smatch match;
	if (std::regex_match (line, match, declaration)) {
	    found.push_back (
		{
		    .kind = match[1].str (),
		    .type = match[3].str (),
		    .name = match[4].str (),
		    .arraySize = match[5].str (),
		    .line = line,
		}
	    );
	    out += std::string (line.size (), ' ');
	} else {
	    out += line;
	}
	out += '\n';
    }

    source = std::move (out);
    return found;
}
