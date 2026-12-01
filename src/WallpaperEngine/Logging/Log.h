#pragma once

#include <iostream>
#include <memory>
#include <ostream>
#include <sstream>
#include <vector>

namespace WallpaperEngine::Logging {
/**
 * Singleton class, simplifies logging for the whole app
 */
class Log {
public:
    void addOutput (std::ostream* stream);
    void addError (std::ostream* stream);

    /**
     * How much is written, as Wallpaper Engine's loglevel setting: 0 nothing, 1 errors only,
     * 2 errors and information (the default)
     */
    void setLevel (int level) { this->mLevel = level; }
    /** none | error | warning | info | debug, as the setting's values; false for anything else */
    bool setLevel (const std::string& name) {
	if (name == "none") {
	    this->mLevel = 0;
	} else if (name == "error" || name == "warning") {
	    this->mLevel = 1;
	} else if (name == "info" || name == "debug") {
	    this->mLevel = 2;
	} else {
	    return false;
	}
	return true;
    }

    template <typename... Data> void out (Data... data) {
	if (this->mLevel < 2) {
	    return;
	}
	std::string str = this->buildBuffer (data...);

	// then send it to all the outputs configured
	for (const auto cur : this->mOutputs) {
	    *cur << str << std::endl;
	}
    }

    template <typename... Data> void debug (Data... data) {
#if (!NDEBUG) && (!ERRORONLY)
	std::string str = this->buildBuffer (data...);

	// then send it to all the outputs configured
	for (const auto cur : this->mOutputs) {
	    *cur << str << std::endl;
	}
#endif /* DEBUG */
    }

    template <typename... Data> void debugerror (Data... data) {
#if (!NDEBUG) && (ERRORONLY)
	std::string str = this->buildBuffer (data...);

	// then send it to all the outputs configured
	for (const auto cur : this->mOutputs) {
	    *cur << str << std::endl;
	}
#endif /* DEBUG */
    }

    template <typename... Data> void error (Data... data) {
	if (this->mLevel < 1) {
	    return;
	}
	std::string str = this->buildBuffer (data...);

	// then send it to all the outputs configured
	for (const auto cur : this->mErrors) {
	    *cur << str << std::endl;
	}
    }

    template <class EX, typename... Data> [[noreturn]] void exception (Data... data) {
	std::string str = this->buildBuffer (data...);
	// then send it to all the outputs configured
	for (const auto cur : this->mErrors) {
	    *cur << str << std::endl;
	}

	// now throw the exception
	throw EX (str);
    }

    template <typename... Data> [[noreturn]] void exception (Data... data) {
	this->exception<std::runtime_error> (data...);
    }

    static Log& get ();

private:
    Log ();

    template <typename... Data> std::string buildBuffer (Data... data) {
	// buffer the string first
	std::stringbuf buffer;
	std::ostream bufferStream (&buffer);

	((bufferStream << std::forward<Data> (data)), ...);

	return buffer.str ();
    }

    std::vector<std::ostream*> mOutputs = {};
    std::vector<std::ostream*> mErrors = {};
    int mLevel = 2;
    static std::unique_ptr<Log> sInstance;
};
} // namespace WallpaperEngine::Logging

#define sLog (WallpaperEngine::Logging::Log::get ())