/**
 * FreeRDP: A Remote Desktop Protocol Implementation
 * Copyright 2026 FreeRDP contributors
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
#include "../sdl_context.hpp"
#include "../sdl_channels.hpp"
#include "../sdl_monitor.hpp"
#include "../sdl_types.hpp"
#include "../sdl_window.hpp"

#include <freerdp/client/geometry.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/window.h>
#include <iostream>
#include <map>
#include <sys/stat.h>
#include <unistd.h>
#include <winpr/json.h>
#include <vector>

#ifdef SDL_TEST_WRAP_PRESENT
static std::map<SDL_Renderer*, size_t> presentations;
extern "C" bool __wrap_SDL_RenderPresent(SDL_Renderer* renderer)
{
	presentations[renderer]++;
	return true; /* Keep synthetic video pixels off the user's desktop. */
}
#endif

static void require(bool condition, const char* name)
{
	if (!condition)
	{
		std::cerr << name << "\n";
		std::exit(1);
	}
}

static void videoPixel(SDL_Renderer* renderer, int x, int y, bool green, const char* message)
{
	auto* image = SDL_RenderReadPixels(renderer, nullptr);
	Uint8 r = 0, g = 0, b = 0, a = 0;
	require(image && SDL_ReadSurfacePixel(image, x, y, &r, &g, &b, &a) && r == 0 &&
	            g == (green ? 255 : 0) && b == (green ? 0 : 255),
	        message);
	SDL_DestroySurface(image);
}

static void redirectedVideo(SdlContext& sdl)
{
	auto& rail = sdl.getRailChannelContext();
	std::map<uint64_t, SDL_Renderer*> targets;
	rail.visitVideoWindows(
	    [&](uint64_t id, SDL_Point, SdlWindow& window)
	    {
		    require(window.fill(Uint8{ 0 }, 0, 255), "synthetic blue RemoteApp background");
		    targets[id] = window.renderer();
	    });
	require(targets.count(42) && targets.count(44), "both RemoteApp video targets exist");
	GeometryClientContext geometry{};
	geometry.geometries = HashTable_New(TRUE);
	require(geometry.geometries != nullptr, "mapped geometry table");
	require(HashTable_SetHashFunction(
	            geometry.geometries, [](const void* key) -> UINT32
	            { return static_cast<UINT32>(*static_cast<const UINT64*>(key)); }),
	        "mapping hash");
	HashTable_KeyObject(geometry.geometries)->fnObjectEquals = [](const void* a,
	                                                              const void* b) -> BOOL
	{ return *static_cast<const UINT64*>(a) == *static_cast<const UINT64*>(b); };
	MAPPED_GEOMETRY mapping{};
	mapping.mappingId = 123;
	mapping.topLevelId = 42;
	mapping.topLevelLeft = -500;
	mapping.topLevelTop = 1700;
	mapping.left = 10;
	mapping.top = 20;
	mapping.right = 34;
	mapping.bottom = 36;
	RDP_RECT clip{ 0, 0, 12, 16 };
	mapping.geometry.rects = &clip;
	mapping.geometry.nRectCount = 1;
	require(HashTable_Insert(geometry.geometries, &mapping.mappingId, &mapping),
	        "mapped video region");
	rdpGdi gdi{};
	gdi.geometry = &geometry;
	auto* previous = sdl.context()->gdi;
	sdl.context()->gdi = &gdi;
	sdl.setConnected(true);
	const auto id = sdl.rendererAdd(mapping.mappingId, nullptr);
	std::vector<Uint8> pixels(4 * 4 * 4);
	for (size_t i = 0; i < pixels.size(); i += 4)
	{
		pixels[i + 1] = 255;
		pixels[i + 3] = i < 16 ? 0 : 255;
	}
	require(sdl.rendererFrame(id, pixels.data(), 4, 4, 16, true), "synthetic masked video frame");
#ifdef SDL_TEST_WRAP_PRESENT
	presentations.clear();
#endif
	require(sdl.presentRenderers(), "RemoteApp video composition");
#ifdef SDL_TEST_WRAP_PRESENT
	require(presentations[targets.at(42)] == 1 && presentations[targets.at(44)] == 0,
	        "video must not repaint unrelated RemoteApps");
#endif
	videoPixel(targets.at(42), 14, 21, false, "video alpha keeps remote UI visible");
	videoPixel(targets.at(42), 14, 30, true, "video appears in its RemoteApp, not hidden desktop");
	videoPixel(targets.at(42), 30, 30, false, "mapped video respects clipping");
	videoPixel(targets.at(44), 14, 30, false, "video never appears in another app");
	require(sdl.rendererFrame(id, pixels.data(), 4, 4, 16), "opaque synthetic frame");
	require(sdl.presentRenderers(), "opaque composition");
	videoPixel(targets.at(42), 14, 21, true, "opaque video ignores unused alpha bytes");
	mapping.topLevelId = 999;
	require(sdl.presentRenderers(), "missing target hides video");
	videoPixel(targets.at(42), 14, 30, false, "old owner releases redirected video");
	mapping.topLevelId = 44;
	require(sdl.presentRenderers(), "late target gets the retained frame without new pixels");
	videoPixel(targets.at(44), 14, 30, true, "retained frame follows the mapped owner");
	mapping.topLevelLeft = 1000;
	mapping.topLevelTop = -500;
	require(sdl.presentRenderers(), "tracked window movement");
	videoPixel(targets.at(44), 14, 30, true,
	           "video remains window-relative across monitor origins");
	mapping.geometry.nRectCount = 0;
	require(sdl.presentRenderers(), "empty video visibility");
	videoPixel(targets.at(44), 14, 30, false, "hidden geometry cannot show unclipped video");
	mapping.geometry.nRectCount = 1;
	require(sdl.presentRenderers(), "restored video visibility");
	videoPixel(targets.at(44), 14, 30, true, "restored geometry retains its frame");
	sdl.rendererRemove(id);
	require(sdl.presentRenderers(), "renderer removal");
	videoPixel(targets.at(44), 14, 30, false, "removed renderer leaves no stale camera image");
	sdl.setConnected(false);
	sdl.context()->gdi = previous;
	HashTable_Free(geometry.geometries);
}


int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
        return 77;
    auto* instance = freerdp_new();
    require(instance != nullptr, "instance allocation");
    instance->ContextSize = sizeof(sdl_rdp_context);
    require(freerdp_context_new(instance), "context allocation");
    auto* context = instance->context;
    require(freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopWidth, 1920) &&
                freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopHeight, 1200),
            "fixture desktop");
    {
        SdlContext sdl(context);
        reinterpret_cast<sdl_rdp_context*>(context)->sdl = &sdl;

        auto& rail = sdl.getRailChannelContext();
        RailClientContext channel{};
        require(rail.init(&channel), "RAIL initialization");
		WINDOW_ORDER_INFO desktop{};
		desktop.fieldFlags = WINDOW_ORDER_FIELD_DESKTOP_ARC_COMPLETED;
		MONITORED_DESKTOP_ORDER monitored{};
		require(context->update->window->MonitoredDesktop(context, &desktop, &monitored),
		        "RemoteApp activation");
		WINDOW_ORDER_INFO order{};
		order.windowId = 42;
		order.fieldFlags = WINDOW_ORDER_STATE_NEW | WINDOW_ORDER_FIELD_WND_OFFSET |
		                   WINDOW_ORDER_FIELD_WND_SIZE | WINDOW_ORDER_FIELD_STYLE |
		                   WINDOW_ORDER_FIELD_SHOW;
		WINDOW_STATE_ORDER state{};
		state.windowOffsetX = 200;
		state.windowOffsetY = 200;
		state.windowWidth = 800;
		state.windowHeight = 600;
		state.style = WS_OVERLAPPEDWINDOW;
		state.showState = 1;
		require(context->update->window->WindowCreate(context, &order, &state), "window creation");
		require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "hidden window realization");

        order.windowId = 44;
        require(context->update->window->WindowCreate(context, &order, &state), "second window");
        require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "second realization");
        redirectedVideo(sdl);
        require(rail.uninit(&channel), "RAIL teardown");

    }
    freerdp_context_free(instance);
    freerdp_free(instance);
    SDL_Quit();
    return 0;
}
