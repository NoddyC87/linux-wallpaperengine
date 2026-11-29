#include "PlaybackRules.h"

#include <algorithm>
#include <cctype>

namespace WallpaperEngine::Application::PlaybackRules {
Action parseAction (std::string_view name) {
    if (name == "mute") {
	return Action::Mute;
    }
    if (name == "pause") {
	return Action::Pause;
    }
    if (name == "pauseall") {
	return Action::PauseAll;
    }
    if (name == "stop") {
	return Action::Stop;
    }
    return Action::Run;
}

const char* actionName (const Action action) {
    switch (action) {
	case Action::Mute:
	    return "mute";
	case Action::Pause:
	    return "pause";
	case Action::PauseAll:
	    return "pauseall";
	case Action::Stop:
	    return "stop";
	default:
	    return "run";
    }
}

std::string normaliseExecutable (std::string_view name) {
    if (const size_t slash = name.find_last_of ("/\\"); slash != std::string_view::npos) {
	name.remove_prefix (slash + 1);
    }
    std::string out (name);
    std::ranges::transform (out, out.begin (), [] (const unsigned char c) {
	return static_cast<char> (std::tolower (c));
    });
    if (out.size () > 4 && out.ends_with (".exe")) {
	out.resize (out.size () - 4);
    }
    return out;
}

std::optional<AppRule> parseAppRule (
    const std::string& executable, const std::string& condition, const std::string& action, const std::string& file
) {
    if (executable.empty () || action.empty ()) {
	return std::nullopt;
    }

    AppRule rule;
    rule.executable = normaliseExecutable (executable);
    rule.condition = condition == "focused" ? Condition::Focused
	: condition == "maximized"          ? Condition::Maximized
	: condition == "fullscreen"         ? Condition::Fullscreen
	: condition == "playingaudio"       ? Condition::PlayingAudio
					    : Condition::Running;
    if (action == "loadwallpaper" || action == "loadplaylist" || action == "loadprofile") {
	// the load actions need something to load
	if (file.empty ()) {
	    return std::nullopt;
	}
	rule.load = action;
	rule.file = file;
    } else {
	rule.action = parseAction (action);
    }
    return rule;
}

bool Outcome::pausesEverything (const std::set<std::string>& screens) const {
    return !screens.empty ()
	&& std::ranges::all_of (screens, [this] (const std::string& screen) { return this->paused.contains (screen); });
}

namespace {
    /** fullscreen and maximised: one screen's window pauses that screen, or every screen in shared layouts */
    void applyCoveringRule (
	const Action action, const std::set<std::string>& detected, const Inputs& inputs, Outcome& outcome
    ) {
	if (detected.empty ()) {
	    return;
	}
	switch (action) {
	    case Action::Mute:
		outcome.mute = true;
		break;
	    case Action::Pause:
		if (!inputs.sharedLayout) {
		    outcome.paused.insert (detected.begin (), detected.end ());
		} else if (std::ranges::all_of (inputs.screens, [&detected] (const std::string& screen) {
			       return detected.contains (screen);
			   })) {
		    // one wallpaper across the screens: it pauses only when every screen is covered
		    outcome.paused = inputs.screens;
		}
		break;
	    case Action::PauseAll:
		outcome.paused = inputs.screens;
		break;
	    case Action::Stop:
		outcome.stop = true;
		break;
	    default:
		break;
	}
    }

    bool appMatches (const AppRule& rule, const AppState& app) {
	switch (rule.condition) {
	    case Condition::Running:
		return true;
	    case Condition::Focused:
		return !app.focused.empty ();
	    case Condition::Maximized:
		return !app.maximized.empty ();
	    case Condition::Fullscreen:
		return !app.fullscreen.empty ();
	    case Condition::PlayingAudio:
		return app.playingAudio;
	}
	return false;
    }

    /** Screens a rule's "pause" holds: where the program's window is, or all for running/audio rules */
    std::set<std::string> appScreens (const AppRule& rule, const AppState& app, const Inputs& inputs) {
	switch (rule.condition) {
	    case Condition::Focused:
		return app.focused;
	    case Condition::Maximized:
		return app.maximized;
	    case Condition::Fullscreen:
		return app.fullscreen;
	    default:
		return inputs.screens;
	}
    }
} // namespace

Outcome evaluate (const Settings& settings, const Inputs& inputs) {
    Outcome outcome;

    // in span and duplicate layouts a fullscreen window also counts as maximised
    std::set<std::string> maximized = inputs.maximized;
    if (inputs.sharedLayout) {
	maximized.insert (inputs.fullscreen.begin (), inputs.fullscreen.end ());
    }

    applyCoveringRule (settings.fullscreen, inputs.fullscreen, inputs, outcome);
    applyCoveringRule (settings.maximized, maximized, inputs, outcome);

    // focus: any focused window; "stop" is not honoured
    if (!inputs.focused.empty ()) {
	switch (settings.focus) {
	    case Action::Mute:
		outcome.mute = true;
		break;
	    case Action::Pause:
		if (inputs.sharedLayout) {
		    outcome.paused = inputs.screens;
		} else {
		    outcome.paused.insert (inputs.focused.begin (), inputs.focused.end ());
		}
		break;
	    case Action::PauseAll:
		outcome.paused = inputs.screens;
		break;
	    default:
		break;
	}
    }

    // other applications playing sound: mute, or pause everything
    if (inputs.audioPlaying) {
	if (settings.audio == Action::Mute) {
	    outcome.mute = true;
	} else if (settings.audio == Action::Pause || settings.audio == Action::PauseAll) {
	    outcome.paused = inputs.screens;
	}
    }

    // battery: stop, or pause everything
    if (inputs.onBattery) {
	if (settings.onBattery == Action::Stop) {
	    outcome.stop = true;
	} else if (settings.onBattery == Action::Pause || settings.onBattery == Action::PauseAll) {
	    outcome.paused = inputs.screens;
	}
    }

    // application rules only add restrictions
    for (const auto& rule : settings.appRules) {
	const auto app = inputs.apps.find (rule.executable);
	if (app == inputs.apps.end () || !appMatches (rule, app->second)) {
	    continue;
	}
	if (!rule.load.empty ()) {
	    if (!outcome.load) {
		outcome.load = rule;
	    }
	    continue;
	}
	switch (rule.action) {
	    case Action::Mute:
		outcome.mute = true;
		break;
	    case Action::Pause:
		{
		    const auto screens = appScreens (rule, app->second, inputs);
		    outcome.paused.insert (screens.begin (), screens.end ());
		    break;
		}
	    case Action::PauseAll:
		outcome.paused = inputs.screens;
		break;
	    case Action::Stop:
		outcome.stop = true;
		break;
	    default:
		break;
	}
    }

    // only screens that exist
    std::erase_if (outcome.paused, [&inputs] (const std::string& screen) { return !inputs.screens.contains (screen); });
    return outcome;
}
} // namespace WallpaperEngine::Application::PlaybackRules
