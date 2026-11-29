#pragma once

#include <filesystem>
#include <set>
#include <string>

namespace WallpaperEngine::Application::SystemState {
/**
 * @param powerSupplies The kernel's power supply folder (/sys/class/power_supply)
 * @return Whether the machine runs on battery: it has a mains supply and none is online
 */
[[nodiscard]] bool onBattery (const std::filesystem::path& powerSupplies = "/sys/class/power_supply");
/** @return Lower-case names of every running program (from /proc/<pid>/comm) */
[[nodiscard]] std::set<std::string> runningPrograms (const std::filesystem::path& proc = "/proc");
/** @return Lower-case program name of a process, or nothing when it is gone */
[[nodiscard]] std::string programOf (int pid);
/**
 * Sets the CPU and disk priority of every thread of this process: belownormal is nice 10 and the
 * lowest best-effort disk priority; normal goes back to nice 0 where the system allows it.
 *
 * @return Whether every thread took it
 */
bool setProcessPriority (const std::string& priority);
} // namespace WallpaperEngine::Application::SystemState
