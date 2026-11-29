#include "SystemState.h"

#include <algorithm>
#include <cctype>
#include <fstream>

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace WallpaperEngine::Application::SystemState {
namespace {
    std::string readFirstLine (const std::filesystem::path& file) {
	std::ifstream stream (file);
	std::string line;
	std::getline (stream, line);
	return line;
    }

    std::string lower (std::string text) {
	std::ranges::transform (text, text.begin (), [] (const unsigned char c) {
	    return static_cast<char> (std::tolower (c));
	});
	return text;
    }

    // ioprio_set has no glibc wrapper
    constexpr int IOPRIO_WHO_PROCESS = 1;
    constexpr int IOPRIO_CLASS_BE = 2;
    constexpr int IOPRIO_CLASS_SHIFT = 13;
} // namespace

bool onBattery (const std::filesystem::path& powerSupplies) {
    std::error_code error;
    bool mains = false;
    for (const auto& supply : std::filesystem::directory_iterator (powerSupplies, error)) {
	if (readFirstLine (supply.path () / "type") != "Mains") {
	    continue;
	}
	mains = true;
	if (readFirstLine (supply.path () / "online") == "1") {
	    return false;
	}
    }
    // a desktop has no mains supply listed at all
    return mains;
}

std::set<std::string> runningPrograms (const std::filesystem::path& proc) {
    std::set<std::string> programs;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator (proc, error)) {
	const std::string name = entry.path ().filename ().string ();
	if (name.empty () || !std::ranges::all_of (name, [] (const unsigned char c) { return std::isdigit (c); })) {
	    continue;
	}
	if (std::string comm = readFirstLine (entry.path () / "comm"); !comm.empty ()) {
	    programs.insert (lower (std::move (comm)));
	}
    }
    return programs;
}

std::string programOf (const int pid) {
    if (pid <= 0) {
	return "";
    }
    return lower (readFirstLine (std::filesystem::path ("/proc") / std::to_string (pid) / "comm"));
}

bool setProcessPriority (const std::string& priority) {
    const bool low = priority == "belownormal";
    const int nice = low ? 10 : 0;
    const int io = (IOPRIO_CLASS_BE << IOPRIO_CLASS_SHIFT) | (low ? 7 : 4);

    // on Linux the nice value belongs to each thread, so every thread is set
    bool all = true;
    std::error_code error;
    for (const auto& task : std::filesystem::directory_iterator ("/proc/self/task", error)) {
	const int tid = std::atoi (task.path ().filename ().c_str ());
	if (tid <= 0) {
	    continue;
	}
	all = setpriority (PRIO_PROCESS, static_cast<id_t> (tid), nice) == 0 && all;
	all = syscall (SYS_ioprio_set, IOPRIO_WHO_PROCESS, tid, io) == 0 && all;
    }
    return all;
}
} // namespace WallpaperEngine::Application::SystemState
