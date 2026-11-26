#pragma once

#ifdef ENABLE_WAYLAND

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glew.h>
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <wayland-egl.h>

#include "../WaylandOpenGLDriver.h"
#include "OutputViewport.h"
#include <WallpaperEngine/Input/MouseInput.h>
#include <algorithm>
#include <cmath>
#include <glm/vec2.hpp>

struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;
struct zxdg_output_v1;
struct zxdg_output_manager_v1;
struct wp_fractional_scale_v1;
struct wp_viewport;

namespace WallpaperEngine::Render::Drivers {
class WaylandOpenGLDriver;

namespace Output {
    class OutputViewport;

    class WaylandOutputViewport final : public OutputViewport {
    public:
	WaylandOutputViewport (WaylandOpenGLDriver* driver, uint32_t waylandName, struct wl_registry* registry);

	/**
	 * @return The wayland driver
	 */
	WaylandOpenGLDriver* getDriver () const;

	wl_output* output = nullptr;
	glm::ivec2 size = {};
	glm::ivec2 position = {};
	uint32_t waylandName;
	int scale = 1;
	/**
	 * The compositor's preferred scale in 120ths (fractional-scale-v1), 0 when it gives none: the
	 * buffer then has exactly the screen's pixels and the compositor shows it at the logical size
	 */
	uint32_t fractionalScale120 = 0;
	wp_fractional_scale_v1* fractionalScale = nullptr;
	wp_viewport* surfaceViewport = nullptr;
	/** Pixels of the buffer per logical unit: the fractional scale when there is one */
	[[nodiscard]] double bufferScale () const {
	    return this->fractionalScale120 > 0 && this->surfaceViewport != nullptr
		? static_cast<double> (this->fractionalScale120) / 120.0
		: static_cast<double> (this->scale);
	}
	/** The buffer's size in pixels */
	[[nodiscard]] glm::ivec2 bufferSize () const {
	    const double by = this->bufferScale ();
	    return { std::max (static_cast<int> (std::lround (this->size.x * by)), 1),
		     std::max (static_cast<int> (std::lround (this->size.y * by)), 1) };
	}
	/** Sets the drawing area to the buffer's size */
	void updateViewportRect () {
	    const glm::ivec2 buffer = this->bufferSize ();
	    this->viewport = { 0, 0, buffer.x, buffer.y };
	}
	bool initialized = false;
	bool rendering = false;

	wl_egl_window* eglWindow = nullptr;
	EGLSurface eglSurface = nullptr;
	wl_surface* surface = nullptr;
	zwlr_layer_surface_v1* layerSurface = nullptr;
	wl_callback* frameCallback = nullptr;
	glm::dvec2 mousePos = { 0, 0 };
	WallpaperEngine::Input::MouseClickStatus leftClick = WallpaperEngine::Input::MouseClickStatus::Released;
	WallpaperEngine::Input::MouseClickStatus rightClick = WallpaperEngine::Input::MouseClickStatus::Released;
	/** Wheel movement not yet handed on, in the compositor's units (about 15 per notch) */
	mutable glm::dvec2 scroll = { 0.0, 0.0 };
	wl_cursor* pointer = nullptr;
	wl_surface* cursorSurface = nullptr;
	bool callbackInitialized = false;
	bool hasXdgLogicalPosition = false;
	zxdg_output_v1* xdgOutput = nullptr;

	void setupLS ();
	void setupXdgOutput (zxdg_output_manager_v1* manager);

	/**
	 * Activates output's context for drawing
	 */
	void makeCurrent () override;

	/**
	 * Swaps buffers to present data on the viewport
	 */
	void swapOutput () override;

	/**
	 * Updates the viewport size
	 */
	void resize ();

    private:
	WaylandOpenGLDriver* m_driver = nullptr;
    };
} // namespace Output
} // namespace WallpaperEngine::Render::Drivers
#endif /* ENABLE_WAYLAND */
