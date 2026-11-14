#include <csignal>
#include <cstdlib>
#include <iostream>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/Capabilities.h"
#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/WebBrowser/CEF/WallpaperApi.h"
#include "include/cef_app.h"
#include "include/cef_command_line.h"
#include "include/cef_render_process_handler.h"
#include "include/cef_v8.h"

WallpaperEngine::Application::WallpaperApplication* app;

// Only async-signal-safe work here: the handler used to log and stop the app directly, and when
// the signal arrived while the main thread held the logger's (or malloc's) lock it waited on
// itself forever, so the renderer never exited and a front end could not switch wallpapers.
// The main loop picks the flag up instead (WallpaperApplication::show).
void signalhandler (const int sig) { WallpaperEngine::Application::g_pendingStopSignal = sig; }

void initLogging () {
    sLog.addOutput (new std::ostream (std::cout.rdbuf ()));
    sLog.addError (new std::ostream (std::cerr.rdbuf ()));
}

// Minimal CEF app used when this binary is re-exec'd as a Chromium child
// (--type=utility/gpu/renderer/...). Going through full WallpaperApplication
// first breaks those children (arg parse failures / crash loops) so network
// and GPU services never stay up — web wallpapers stay black.
//
// Custom schemes must match the browser process (SubprocessApp). BrowserApp
// passes them via --wp-schemes=id1,id2 on child launches.
class EarlyCefSubprocessApp : public CefApp, public CefRenderProcessHandler {
public:
    CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler () override { return this; }

    // Wallpaper Engine's page API (wallpaperRegisterAudioListener & co) must exist before the
    // page's scripts run, so define it as each main frame's JavaScript context is created.
    void OnContextCreated (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefV8Context> context
    ) override {
	if (!frame->IsMain ()) {
	    return;
	}
	CefRefPtr<CefV8Value> result;
	CefRefPtr<CefV8Exception> exception;
	context->Eval (
	    WallpaperEngine::WebBrowser::CEF::kWallpaperApiShim, "lwe://wallpaper-api", 1, result, exception
	);
    }

    void OnRegisterCustomSchemes (CefRawPtr<CefSchemeRegistrar> registrar) override {
	const CefRefPtr<CefCommandLine> commandLine = CefCommandLine::GetGlobalCommandLine ();
	if (!commandLine || !commandLine->HasSwitch ("wp-schemes")) {
	    return;
	}
	const std::string schemes = commandLine->GetSwitchValue ("wp-schemes").ToString ();
	std::size_t start = 0;
	while (start < schemes.size ()) {
	    const std::size_t comma = schemes.find (',', start);
	    const std::string id
		= schemes.substr (start, comma == std::string::npos ? std::string::npos : comma - start);
	    if (!id.empty ()) {
		// Keep flags in sync with SubprocessApp::OnRegisterCustomSchemes.
		registrar->AddCustomScheme (
		    "wp" + id, CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE | CEF_SCHEME_OPTION_FETCH_ENABLED
		);
	    }
	    if (comma == std::string::npos) {
		break;
	    }
	    start = comma + 1;
	}
    }

private:
    IMPLEMENT_REFCOUNTING (EarlyCefSubprocessApp);
};

int main (int argc, char* argv[]) {
    try {
	// Hand off to CEF immediately for Chromium child processes.
	{
	    const CefMainArgs main_args (argc, argv);
	    CefRefPtr<CefCommandLine> commandLine = CefCommandLine::CreateCommandLine ();
	    commandLine->InitFromArgv (argc, argv);
	    if (commandLine->HasSwitch ("type")) {
		CefRefPtr<CefApp> subprocessApp = new EarlyCefSubprocessApp ();
		const int exit_code = CefExecuteProcess (main_args, subprocessApp, nullptr);
		if (exit_code >= 0) {
		    // Chromium changes the stack guard after fork; returning through main's frame
		    // then trips __stack_chk_fail in zygote children. Exit without unwinding main.
		    std::exit (exit_code);
		}
	    }
	}

	// if type parameter is specified, this is a subprocess, so no logging should be enabled from our side
	bool enableLogging = true;
	const std::string typeZygote = "--type=zygote";
	const std::string typeUtility = "--type=utility";

	for (int i = 1; i < argc; i++) {
	    if (strncmp (typeZygote.c_str (), argv[i], typeZygote.size ()) == 0) {
		enableLogging = false;
		break;
	    }

	    if (strncmp (typeUtility.c_str (), argv[i], typeUtility.size ()) == 0) {
		enableLogging = false;
		break;
	    }
	}

	if (enableLogging) {
	    initLogging ();
	}

	for (int i = 1; i < argc; i++) {
	    if (strcmp (argv[i], "--capabilities") == 0) {
		std::cout << WallpaperEngine::Application::capabilitiesJson () << std::endl;
		return 0;
	    }
	}

	WallpaperEngine::Application::ApplicationContext appContext (argc, argv);

	appContext.loadSettingsFromArgv ();

	app = new WallpaperEngine::Application::WallpaperApplication (appContext);

	// halt if the list-properties option was specified
	if (appContext.settings.general.onlyListProperties) {
	    delete app;
	    return 0;
	}

	// attach signals to gracefully stop
	std::signal (SIGINT, signalhandler);
	std::signal (SIGTERM, signalhandler);

	// show the wallpaper application
	app->show ();

	// remove signal handlers before destroying app
	std::signal (SIGINT, SIG_DFL);
	std::signal (SIGTERM, SIG_DFL);

	delete app;

	return 0;
    } catch (const std::exception& e) {
	std::cerr << e.what () << std::endl;
	return 1;
    }
}