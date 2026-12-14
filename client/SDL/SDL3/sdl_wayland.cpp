/**
 * FreeRDP: A Remote Desktop Protocol Implementation
 * SDL3 Client - native Wayland interactive window move
 *
 * Copyright 2026 Ibrahim Sevinc <ibrahim.sevinc.mail@gmail.com>
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "sdl_wayland.hpp"
#include "sdl_utils.hpp"

#include <cstring>
#include <algorithm>
#include <tuple>
#include <vector>
#include <cmath>

#include <winpr/platform.h>
#include <winpr/ini.h>

#if defined(WITH_SDL_WAYLAND_NATIVE)

#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "wlr-layer-shell-client-protocol.h"
#include "xdg-activation-client-protocol.h"
#include "xdg-output-client-protocol.h"

struct NativeOutput
{
	wl_output* output = nullptr;
	zxdg_output_v1* logical = nullptr;
	SDL_Rect bounds{};
	SDL_Rect nativeBounds{};
	int32_t transform = WL_OUTPUT_TRANSFORM_NORMAL;
	uint32_t name = 0;
	~NativeOutput()
	{
		if (logical)
			zxdg_output_v1_destroy(logical);
		if (output)
		{
			if (wl_proxy_get_version(reinterpret_cast<wl_proxy*>(output)) >= 3)
				wl_output_release(output);
			else
				wl_output_destroy(output);
		}
	}
};

/* Dedicated seat/pointer on private queue to track configure serials independently of SDL. */
struct WlMoveCtx
{
	wl_display* display = nullptr;
	wl_event_queue* queue = nullptr;
	wl_registry* registry = nullptr;
	wl_seat* seat = nullptr;
	wl_pointer* pointer = nullptr;
	zwlr_layer_shell_v1* layerShell = nullptr;
	xdg_activation_v1* activation = nullptr;
	zxdg_output_manager_v1* outputManager = nullptr;
	std::vector<std::unique_ptr<NativeOutput>> outputs;
	uint32_t buttonSerial = 0;
	bool initTried = false;
};
static WlMoveCtx g_wl;

static void pointer_enter(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer,
                          WINPR_ATTR_UNUSED uint32_t serial, WINPR_ATTR_UNUSED wl_surface* surface,
                          WINPR_ATTR_UNUSED wl_fixed_t sx, WINPR_ATTR_UNUSED wl_fixed_t sy)
{
}
static void pointer_leave(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer,
                          WINPR_ATTR_UNUSED uint32_t serial, WINPR_ATTR_UNUSED wl_surface* surface)
{
}
static void pointer_motion(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer,
                           WINPR_ATTR_UNUSED uint32_t time, WINPR_ATTR_UNUSED wl_fixed_t sx,
                           WINPR_ATTR_UNUSED wl_fixed_t sy)
{
}
static void pointer_button(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer,
                           uint32_t serial, WINPR_ATTR_UNUSED uint32_t time,
                           WINPR_ATTR_UNUSED uint32_t button, uint32_t state)
{
	if (state == WL_POINTER_BUTTON_STATE_PRESSED)
		g_wl.buttonSerial = serial;
}
static void pointer_axis(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer,
                         WINPR_ATTR_UNUSED uint32_t time, WINPR_ATTR_UNUSED uint32_t axis,
                         WINPR_ATTR_UNUSED wl_fixed_t value)
{
}
static void pointer_frame(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer)
{
}
static void pointer_axis_source(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer,
                                WINPR_ATTR_UNUSED uint32_t axisSource)
{
}
static void pointer_axis_stop(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_pointer* pointer,
                              WINPR_ATTR_UNUSED uint32_t time, WINPR_ATTR_UNUSED uint32_t axis)
{
}
static void pointer_axis_discrete(WINPR_ATTR_UNUSED void* data,
                                  WINPR_ATTR_UNUSED wl_pointer* pointer,
                                  WINPR_ATTR_UNUSED uint32_t axis,
                                  WINPR_ATTR_UNUSED int32_t discrete)
{
}

/* Zero-initialized pointer listener for seat versions <= 5. */
static const wl_pointer_listener& pointerListener()
{
	static const wl_pointer_listener listener = []
	{
		wl_pointer_listener l = {};
		l.enter = pointer_enter;
		l.leave = pointer_leave;
		l.motion = pointer_motion;
		l.button = pointer_button;
		l.axis = pointer_axis;
		l.frame = pointer_frame;
		l.axis_source = pointer_axis_source;
		l.axis_stop = pointer_axis_stop;
		l.axis_discrete = pointer_axis_discrete;
		return l;
	}();
	return listener;
}

static void seat_capabilities(WINPR_ATTR_UNUSED void* data, wl_seat* seat, uint32_t caps)
{
	if (((caps & WL_SEAT_CAPABILITY_POINTER) != 0) && !g_wl.pointer)
	{
		g_wl.pointer = wl_seat_get_pointer(seat);
		if (g_wl.pointer)
			wl_pointer_add_listener(g_wl.pointer, &pointerListener(), nullptr);
	}
}
static void seat_name(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_seat* seat,
                      WINPR_ATTR_UNUSED const char* name)
{
}
static const wl_seat_listener s_seat_listener = { seat_capabilities, seat_name };

static void initLogicalOutput(NativeOutput& output)
{
	if (!g_wl.outputManager || output.logical)
		return;
	output.logical = zxdg_output_manager_v1_get_xdg_output(g_wl.outputManager, output.output);
	static const zxdg_output_v1_listener listener{
		[](void* data, zxdg_output_v1*, int32_t x, int32_t y)
		{
		    auto& out = *static_cast<NativeOutput*>(data);
		    out.bounds.x = x;
		    out.bounds.y = y;
		},
		[](void* data, zxdg_output_v1*, int32_t width, int32_t height)
		{
		    auto& out = *static_cast<NativeOutput*>(data);
		    out.bounds.w = width;
		    out.bounds.h = height;
		},
		[](void*, zxdg_output_v1*) {}, [](void*, zxdg_output_v1*, const char*) {},
		[](void*, zxdg_output_v1*, const char*) {}
	};
	zxdg_output_v1_add_listener(output.logical, &listener, &output);
}

static void registry_global(WINPR_ATTR_UNUSED void* data, wl_registry* reg, uint32_t name,
                            const char* iface, uint32_t version)
{
	if (!g_wl.outputManager && strcmp(iface, zxdg_output_manager_v1_interface.name) == 0)
	{
		g_wl.outputManager = static_cast<zxdg_output_manager_v1*>(
		    wl_registry_bind(reg, name, &zxdg_output_manager_v1_interface, std::min(version, 3u)));
		for (auto& output : g_wl.outputs)
			initLogicalOutput(*output);
	}
	if (strcmp(iface, wl_output_interface.name) == 0)
	{
		auto output = std::make_unique<NativeOutput>();
		output->name = name;
		output->output = static_cast<wl_output*>(
		    wl_registry_bind(reg, name, &wl_output_interface, std::min(version, 4u)));
		static const wl_output_listener listener{
			[](void* data, wl_output*, int32_t x, int32_t y, int32_t, int32_t, int32_t, const char*,
			   const char*, int32_t transform)
			{
			    auto& out = *static_cast<NativeOutput*>(data);
			    out.nativeBounds.x = x;
			    out.nativeBounds.y = y;
			    out.transform = transform;
			},
			[](void* data, wl_output*, uint32_t flags, int32_t width, int32_t height, int32_t)
			{
			    if ((flags & WL_OUTPUT_MODE_CURRENT) == 0)
				    return;
			    auto& out = *static_cast<NativeOutput*>(data);
			    out.nativeBounds.w = width;
			    out.nativeBounds.h = height;
			},
			[](void*, wl_output*) {},
			[](void*, wl_output*, int32_t) {},
			[](void*, wl_output*, const char*) {},
			[](void*, wl_output*, const char*) {}
		};
		wl_output_add_listener(output->output, &listener, output.get());
		initLogicalOutput(*output);
		g_wl.outputs.push_back(std::move(output));
	}
	if (!g_wl.activation && strcmp(iface, xdg_activation_v1_interface.name) == 0)
		g_wl.activation = static_cast<xdg_activation_v1*>(
		    wl_registry_bind(reg, name, &xdg_activation_v1_interface, 1));
	if (!g_wl.layerShell && strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0 && version >= 4)
		g_wl.layerShell = static_cast<zwlr_layer_shell_v1*>(
		    wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, 4));
	if (!g_wl.seat && (strcmp(iface, wl_seat_interface.name) == 0))
	{
		const uint32_t v = (version < 5) ? version : 5;
		g_wl.seat = static_cast<wl_seat*>(wl_registry_bind(reg, name, &wl_seat_interface, v));
		if (g_wl.seat)
			wl_seat_add_listener(g_wl.seat, &s_seat_listener, nullptr);
	}
}
static void registry_global_remove(WINPR_ATTR_UNUSED void* data, WINPR_ATTR_UNUSED wl_registry* reg,
                                   uint32_t name)
{
	g_wl.outputs.erase(std::remove_if(g_wl.outputs.begin(), g_wl.outputs.end(),
	                                  [name](const auto& output) { return output->name == name; }),
	                   g_wl.outputs.end());
}
static const wl_registry_listener s_registry_listener = { registry_global, registry_global_remove };

static bool ensure_init(SDL_Window* window)
{
	if (g_wl.pointer)
		return true;
	if (g_wl.initTried)
		return false;
	g_wl.initTried = true;

	g_wl.display = static_cast<wl_display*>(
	    window ? SDL_GetPointerProperty(SDL_GetWindowProperties(window),
		                                SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr)
		       : SDL_GetPointerProperty(SDL_GetGlobalProperties(),
		                                SDL_PROP_GLOBAL_VIDEO_WAYLAND_WL_DISPLAY_POINTER, nullptr));
	if (!g_wl.display)
		return false;

	g_wl.queue = wl_display_create_queue(g_wl.display);
	if (!g_wl.queue)
		return false;

	auto wrapped = static_cast<wl_display*>(wl_proxy_create_wrapper(g_wl.display));
	if (!wrapped)
		return false;
	wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapped), g_wl.queue);
	g_wl.registry = wl_display_get_registry(wrapped);
	wl_proxy_wrapper_destroy(wrapped);
	if (!g_wl.registry)
		return false;

	wl_registry_add_listener(g_wl.registry, &s_registry_listener, nullptr);
	/* First roundtrip delivers globals (seat), second the seat capabilities (pointer). */
	wl_display_roundtrip_queue(g_wl.display, g_wl.queue);
	wl_display_roundtrip_queue(g_wl.display, g_wl.queue);
	return g_wl.pointer != nullptr;
}

bool sdl_wayland_tray_popup_supported()
{
	return sdl::utils::isWaylandDriver() && ensure_init(nullptr) && g_wl.layerShell &&
	       g_wl.outputManager;
}

SDL_Point sdl_wayland_tray_point(SDL_Point point)
{
	auto* env = SDL_GetEnvironment();
	const auto* desktop = SDL_GetEnvironmentVariable(env, "XDG_CURRENT_DESKTOP");
	if (!desktop || (std::string(":") + desktop + ":").find(":KDE:") == std::string::npos ||
	    !sdl::utils::isWaylandDriver())
		return point;

	/* Plasma popupPosition() uses native pixels when XwaylandClientsScale is enabled. */
	const bool sandbox = SDL_GetEnvironmentVariable(env, "FLATPAK_ID") != nullptr;
	const auto* config =
	    SDL_GetEnvironmentVariable(env, sandbox ? "HOST_XDG_CONFIG_HOME" : "XDG_CONFIG_HOME");
	std::string directory = config ? config : "";
	if (directory.empty())
	{
		if (const auto* home = SDL_GetEnvironmentVariable(env, "HOME"))
			directory = std::string(home) + "/.config";
	}
	std::unique_ptr<wIniFile, decltype(&IniFile_Free)> ini(IniFile_New(), IniFile_Free);
	if (ini && !directory.empty() &&
	    IniFile_ReadFile(ini.get(), (directory + "/kdeglobals").c_str()) > 0)
	{
		const auto* value = IniFile_GetKeyValueString(ini.get(), "KScreen", "XwaylandClientsScale");
		if (value && (strcmp(value, "false") == 0 || strcmp(value, "0") == 0))
			return point;
	}
	if (!ensure_init(nullptr))
		return point;
	for (const auto& output : g_wl.outputs)
	{
		auto native = output->nativeBounds;
		if (output->transform == WL_OUTPUT_TRANSFORM_90 ||
		    output->transform == WL_OUTPUT_TRANSFORM_270 ||
		    output->transform == WL_OUTPUT_TRANSFORM_FLIPPED_90 ||
		    output->transform == WL_OUTPUT_TRANSFORM_FLIPPED_270)
			std::swap(native.w, native.h);
		const auto& logical = output->bounds;
		if (native.w <= 0 || native.h <= 0 || logical.w <= 0 || logical.h <= 0 ||
		    !SDL_PointInRect(&point, &native))
			continue;
		return { logical.x + static_cast<int>(std::lround(
			                     (point.x - native.x) * static_cast<double>(logical.w) / native.w)),
		         logical.y +
		             static_cast<int>(std::lround((point.y - native.y) *
			                                      static_cast<double>(logical.h) / native.h)) };
	}
	return point;
}

bool sdl_wayland_activate(SDL_Window* window, const std::string& token)
{
	if (token.empty() || !sdl::utils::isWaylandDriver() || !ensure_init(window) || !g_wl.activation)
		return false;
	auto* surface = static_cast<wl_surface*>(SDL_GetPointerProperty(
	    SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
	if (!surface)
		return false;
	xdg_activation_v1_activate(g_wl.activation, token.c_str(), surface);
	std::ignore = wl_display_flush(g_wl.display);
	return true;
}

void sdl_wayland_cleanup()
{
	g_wl.outputs.clear();
	if (g_wl.outputManager)
		zxdg_output_manager_v1_destroy(g_wl.outputManager);
	if (g_wl.pointer)
	{
		if (wl_proxy_get_version(reinterpret_cast<wl_proxy*>(g_wl.pointer)) >= 3)
			wl_pointer_release(g_wl.pointer);
		else
			wl_pointer_destroy(g_wl.pointer);
	}
	if (g_wl.seat)
	{
		if (wl_proxy_get_version(reinterpret_cast<wl_proxy*>(g_wl.seat)) >= 5)
			wl_seat_release(g_wl.seat);
		else
			wl_seat_destroy(g_wl.seat);
	}
	if (g_wl.layerShell)
		zwlr_layer_shell_v1_destroy(g_wl.layerShell);
	if (g_wl.activation)
		xdg_activation_v1_destroy(g_wl.activation);
	if (g_wl.registry)
		wl_registry_destroy(g_wl.registry);
	if (g_wl.queue)
		wl_event_queue_destroy(g_wl.queue);
	g_wl = {};
}

SdlWaylandTrayPopup::~SdlWaylandTrayPopup()
{
	if (surface)
		zwlr_layer_surface_v1_destroy(surface);
}

bool SdlWaylandTrayPopup::update()
{
	SDL_Point current{};
	if (!SDL_GetWindowSize(window, &current.x, &current.y))
		return false;
	if (configured && current.x == size.x && current.y == size.y && point.x == appliedPoint.x &&
	    point.y == appliedPoint.y)
		return true;
	size = current;
	appliedPoint = point;
	const int left = std::clamp(point.x - output.x, 0, std::max(0, output.w - size.x));
	const int top = std::clamp(point.y - output.y, 0, std::max(0, output.h - size.y));
	zwlr_layer_surface_v1_set_size(surface, std::max(1, size.x), std::max(1, size.y));
	zwlr_layer_surface_v1_set_margin(surface, top, 0, 0, left);
	auto* wlSurface = static_cast<wl_surface*>(SDL_GetPointerProperty(
	    SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
	wl_surface_commit(wlSurface);
	return wl_display_roundtrip_queue(g_wl.display, g_wl.queue) >= 0 && configured;
}

std::unique_ptr<SdlWaylandTrayPopup> sdl_wayland_create_tray_popup(SDL_Window* window,
                                                                   SDL_Point point)
{
	if (!sdl_wayland_tray_popup_supported())
		return nullptr;
	auto result = std::make_unique<SdlWaylandTrayPopup>();
	result->window = window;
	result->point = point;
	const SDL_DisplayID display = SDL_GetDisplayForPoint(&point);
	if (!SDL_GetDisplayBounds(display, &result->output))
		return nullptr;
	wl_output* output = nullptr;
	for (const auto& candidate : g_wl.outputs)
	{
		if (SDL_RectsEqual(&candidate->bounds, &result->output))
		{
			output = candidate->output;
			break;
		}
	}
	auto* surface = static_cast<wl_surface*>(SDL_GetPointerProperty(
	    SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
	if (!surface || !output)
		return nullptr;
	result->surface = zwlr_layer_shell_v1_get_layer_surface(
	    g_wl.layerShell, surface, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "freerdp-tray-menu");
	static const zwlr_layer_surface_v1_listener listener{
		[](void* data, zwlr_layer_surface_v1* surface, uint32_t serial, uint32_t, uint32_t)
		{
		    auto& popup = *static_cast<SdlWaylandTrayPopup*>(data);
		    zwlr_layer_surface_v1_ack_configure(surface, serial);
		    popup.configured = true;
		},
		[](void* data, zwlr_layer_surface_v1*)
		{
		    auto& popup = *static_cast<SdlWaylandTrayPopup*>(data);
		    SDL_Event event{};
		    event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
		    event.window.windowID = SDL_GetWindowID(popup.window);
		    std::ignore = SDL_PushEvent(&event);
		}
	};
	zwlr_layer_surface_v1_add_listener(result->surface, &listener, result.get());
	zwlr_layer_surface_v1_set_anchor(result->surface, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
	                                                      ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
	zwlr_layer_surface_v1_set_exclusive_zone(result->surface, -1);
	zwlr_layer_surface_v1_set_keyboard_interactivity(
	    result->surface, (SDL_GetWindowFlags(window) & SDL_WINDOW_NOT_FOCUSABLE)
	                         ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE
							 : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
	if (!result->update())
		return nullptr;
	return result;
}

void sdl_wayland_move_prepare(SDL_Window* window)
{
	if (window && sdl::utils::isWaylandDriver())
		(void)ensure_init(window);
}

static bool sdl_wayland_begin_interactive(SDL_Window* window, bool move, uint32_t xdgEdge)
{
	if (!window || !sdl::utils::isWaylandDriver())
		return false;
	if (!ensure_init(window))
		return false;

	/* Drain queue so buttonSerial reflects the triggering press. */
	wl_display_roundtrip_queue(g_wl.display, g_wl.queue);

	auto props = SDL_GetWindowProperties(window);
	auto toplevel = static_cast<xdg_toplevel*>(
	    SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_XDG_TOPLEVEL_POINTER, nullptr));
	if (!toplevel || !g_wl.seat || (g_wl.buttonSerial == 0))
		return false;

	if (move)
		xdg_toplevel_move(toplevel, g_wl.seat, g_wl.buttonSerial);
	else
		xdg_toplevel_resize(toplevel, g_wl.seat, g_wl.buttonSerial, xdgEdge);
	wl_display_flush(g_wl.display);
	return true;
}

bool sdl_wayland_begin_move(SDL_Window* window)
{
	return sdl_wayland_begin_interactive(window, true, 0);
}

bool sdl_wayland_begin_resize(SDL_Window* window, uint32_t xdgEdge)
{
	return sdl_wayland_begin_interactive(window, false, xdgEdge);
}

bool sdl_wayland_set_app_id(SDL_Window* window, const char* appId)
{
	if (!window || !appId || !sdl::utils::isWaylandDriver())
		return false;

	auto toplevel = static_cast<xdg_toplevel*>(SDL_GetPointerProperty(
	    SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_XDG_TOPLEVEL_POINTER, nullptr));
	if (!toplevel)
		return false;

	xdg_toplevel_set_app_id(toplevel, appId);
	auto* display = static_cast<wl_display*>(SDL_GetPointerProperty(
	    SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
	if (display)
		std::ignore = wl_display_flush(display);
	return true;
}

bool sdl_wayland_set_maximized(SDL_Window* window)
{
	if (!window || !sdl::utils::isWaylandDriver())
		return false;

	auto toplevel = static_cast<xdg_toplevel*>(SDL_GetPointerProperty(
	    SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_XDG_TOPLEVEL_POINTER, nullptr));
	if (!toplevel)
		return false;

	xdg_toplevel_set_maximized(toplevel);
	return true;
}

bool sdl_wayland_has_border_insets()
{
#if SDL_VERSION_ATLEAST(3, 5, 0)
	/* libdecor ignores the insets. */
	return (SDL_GetVersion() >= SDL_VERSIONNUM(3, 5, 0)) &&
	       !SDL_GetHintBoolean(SDL_HINT_VIDEO_WAYLAND_ALLOW_LIBDECOR, true);
#else
	return false;
#endif
}

bool sdl_wayland_set_border_insets(WINPR_ATTR_UNUSED SDL_Window* window, WINPR_ATTR_UNUSED int left,
                                   WINPR_ATTR_UNUSED int right, WINPR_ATTR_UNUSED int top,
                                   WINPR_ATTR_UNUSED int bottom)
{
#if SDL_VERSION_ATLEAST(3, 5, 0)
	WINPR_ASSERT(window);
	/* Insets are excluded from the xdg toplevel window geometry. */
	const auto props = SDL_GetWindowProperties(window);
	return SDL_SetNumberProperty(props, SDL_PROP_WINDOW_WAYLAND_BORDER_INSET_LEFT_NUMBER, left) &&
	       SDL_SetNumberProperty(props, SDL_PROP_WINDOW_WAYLAND_BORDER_INSET_RIGHT_NUMBER, right) &&
	       SDL_SetNumberProperty(props, SDL_PROP_WINDOW_WAYLAND_BORDER_INSET_TOP_NUMBER, top) &&
	       SDL_SetNumberProperty(props, SDL_PROP_WINDOW_WAYLAND_BORDER_INSET_BOTTOM_NUMBER, bottom);
#else
	return false;
#endif
}

#else /* !WITH_SDL_WAYLAND_NATIVE */

bool sdl_wayland_tray_popup_supported()
{
	return false;
}

SDL_Point sdl_wayland_tray_point(SDL_Point point)
{
	return point;
}

bool sdl_wayland_activate(SDL_Window*, const std::string&)
{
	return false;
}

void sdl_wayland_cleanup()
{
}

SdlWaylandTrayPopup::~SdlWaylandTrayPopup() = default;

bool SdlWaylandTrayPopup::update()
{
	return false;
}

std::unique_ptr<SdlWaylandTrayPopup> sdl_wayland_create_tray_popup(SDL_Window*, SDL_Point)
{
	return nullptr;
}

void sdl_wayland_move_prepare(WINPR_ATTR_UNUSED SDL_Window* window)
{
}

bool sdl_wayland_begin_move(WINPR_ATTR_UNUSED SDL_Window* window)
{
	return false;
}

bool sdl_wayland_begin_resize(WINPR_ATTR_UNUSED SDL_Window* window,
                              WINPR_ATTR_UNUSED uint32_t xdgEdge)
{
	return false;
}

bool sdl_wayland_set_app_id(WINPR_ATTR_UNUSED SDL_Window* window,
                            WINPR_ATTR_UNUSED const char* appId)
{
	return false;
}

bool sdl_wayland_has_border_insets()
{
	return false;
}

bool sdl_wayland_set_border_insets(WINPR_ATTR_UNUSED SDL_Window* window, WINPR_ATTR_UNUSED int left,
                                   WINPR_ATTR_UNUSED int right, WINPR_ATTR_UNUSED int top,
                                   WINPR_ATTR_UNUSED int bottom)
{
	return false;
}

bool sdl_wayland_set_maximized(WINPR_ATTR_UNUSED SDL_Window* window)
{
	return false;
}

#endif
