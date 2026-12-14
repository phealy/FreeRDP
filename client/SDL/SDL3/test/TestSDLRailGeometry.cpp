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

struct Reports
{
	std::vector<RAIL_WINDOW_MOVE_ORDER> moves;
	std::vector<RAIL_SYSCOMMAND_ORDER> commands;
};

static void require(bool condition, const char* name)
{
	if (!condition)
	{
		std::cerr << name << "\n";
		std::exit(1);
	}
}

static std::vector<std::string> progressMessages;

static void connectionProgress(rdpContext* context)
{
	auto* log = WLog_Get("com.freerdp.client.sdl.remoteapp.diag");
	require(log && WLog_SetLogAppenderType(log, WLOG_APPENDER_CALLBACK), "progress log capture");
	wLogCallbacks callbacks{};
	callbacks.message = [](const wLogMessage* message) -> BOOL
	{
		progressMessages.emplace_back(message->TextString);
		return TRUE;
	};
	require(WLog_ConfigureAppender(WLog_GetLogAppender(log), "callbacks", &callbacks),
	        "progress log callback");
	require(PubSub_SubscribeStateChanged(context->pubSub, sdl_OnStateChangedEventHandler) >= 0,
	        "connection state subscription");
	const std::vector<std::pair<CONNECTION_STATE, int>> stages{
		{ CONNECTION_STATE_NEGO, 1 },
		{ CONNECTION_STATE_NLA, 2 },
		{ CONNECTION_STATE_AAD, 2 },
		{ CONNECTION_STATE_SECURE_SETTINGS_EXCHANGE, 3 },
		{ CONNECTION_STATE_LICENSING, 3 },
		{ CONNECTION_STATE_CAPABILITIES_EXCHANGE_DEMAND_ACTIVE, 4 },
		{ CONNECTION_STATE_CAPABILITIES_EXCHANGE_MONITOR_LAYOUT, 4 },
		{ CONNECTION_STATE_CAPABILITIES_EXCHANGE_CONFIRM_ACTIVE, 4 },
		{ CONNECTION_STATE_FINALIZATION_SYNC, 5 },
		{ CONNECTION_STATE_ACTIVE, 6 },
		{ CONNECTION_STATE_INITIAL, 1 }
	};
	StateChangedEventArgs event{};
	EventArgsInit(&event, "private-value-must-not-be-logged");
	for (const auto& [state, stage] : stages)
	{
		event.newState = state;
		require(PubSub_OnStateChanged(context->pubSub, context, &event) >= 0,
		        "native connection state dispatch");
		require(progressMessages.back() == "RDIAG progress stage=" + std::to_string(stage),
		        "native progress contains only the allowlisted phase");
	}
	event.newState = CONNECTION_STATE_MCS_ATTACH_USER;
	require(PubSub_OnStateChanged(context->pubSub, context, &event) >= 0 &&
	            progressMessages.size() == stages.size(),
	        "intermediate state does not invent a phase");
	PubSub_UnsubscribeStateChanged(context->pubSub, sdl_OnStateChangedEventHandler);
	event.newState = CONNECTION_STATE_ACTIVE;
	require(PubSub_OnStateChanged(context->pubSub, context, &event) >= 0 &&
	            progressMessages.size() == stages.size(),
	        "state listener detaches");
	require(WLog_CloseAppender(log) && WLog_SetLogAppenderType(log, WLOG_APPENDER_CONSOLE),
	        "restore diagnostic logging");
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
	if (!SDL_Init(SDL_INIT_VIDEO) || std::string(SDL_GetCurrentVideoDriver()) != "wayland")
		return 77;
	auto* instance = freerdp_new();
	require(instance != nullptr, "instance allocation");
	instance->ContextSize = sizeof(sdl_rdp_context);
	require(freerdp_context_new(instance), "context allocation");
	auto* context = instance->context;
	require(freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopWidth, 1920),
	        "desktop width");
	require(freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopHeight, 1200),
	        "desktop height");
	{
		SdlContext sdl(context);
		reinterpret_cast<sdl_rdp_context*>(context)->sdl = &sdl;
		connectionProgress(context);
		require(sdl.detectDisplays(), "native display detection");
		const auto display = SDL_GetPrimaryDisplay();
		const auto monitor = sdl.getDisplay(display);
		auto staleMonitor = monitor;
		staleMonitor.width = 1920;
		staleMonitor.height = 1200;
		require(freerdp_settings_set_monitor_def_array_sorted(context->settings, &staleMonitor, 1),
		        "stale feed monitor dimensions");
		const UINT32 staleDisplay = UINT32_MAX;
		require(freerdp_settings_set_pointer_len(context->settings, FreeRDP_MonitorIds,
		                                         &staleDisplay, 1),
		        "stale desktop monitor selection");
		require(freerdp_settings_set_bool(context->settings, FreeRDP_RemoteApplicationMode, TRUE),
		        "RemoteApp display mode");
		require(freerdp_settings_set_bool(context->settings, FreeRDP_UseMultimon, FALSE),
		        "single display mode");
		UINT32 desktopWidth = 0;
		UINT32 desktopHeight = 0;
		require(sdl_detect_monitors(&sdl, &desktopWidth, &desktopHeight),
		        "RemoteApp display sizing");
		std::cout << "RemoteApp display pixels=" << monitor.width << "x" << monitor.height
		          << " desktop=" << desktopWidth << "x" << desktopHeight << "\n";
		require(sdl.monitorIds() == sdl.getDisplayIds(),
		        "RemoteApp must announce every output despite desktop monitor selection");
		require(freerdp_settings_get_uint32(context->settings, FreeRDP_MonitorCount) ==
		            sdl.getDisplayIds().size(),
		        "RemoteApp monitor definitions cover every output");
		SDL_Rect coverage{};
		for (const auto id : sdl.getDisplayIds())
		{
			const auto output = sdl.getDisplay(id);
			const SDL_Rect pixels{ output.x, output.y, output.width, output.height };
			if (SDL_RectEmpty(&coverage))
				coverage = pixels;
			else
				require(SDL_GetRectUnion(&coverage, &pixels, &coverage), "output pixel union");
		}
		require(desktopWidth == static_cast<UINT32>(coverage.w) &&
		            desktopHeight == static_cast<UINT32>(coverage.h),
		        "RemoteApp desktop must cover all display pixels, not logical points");
		require(freerdp_settings_set_bool(context->settings, FreeRDP_RemoteApplicationMode, FALSE),
		        "restore fixture mode");
		require(freerdp_settings_set_bool(context->settings, FreeRDP_UseMultimon, FALSE) &&
		            freerdp_settings_set_pointer_len(context->settings, FreeRDP_MonitorIds,
		                                             &display, 1),
		        "ordinary desktop keeps single-monitor selection");
		require(freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopWidth, 800) &&
		            freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopHeight, 600),
		        "ordinary fixed-size desktop");
		require(sdl_detect_monitors(&sdl, &desktopWidth, &desktopHeight) && desktopWidth == 800 &&
		            desktopHeight == 600,
		        "ordinary windowed desktop preserves requested pixel size");
		require(freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopWidth, 1920) &&
		            freerdp_settings_set_uint32(context->settings, FreeRDP_DesktopHeight, 1200),
		        "restore fixture desktop");
		require(freerdp_settings_set_pointer_len(context->settings, FreeRDP_MonitorIds, nullptr, 0),
		        "restore fixture monitor selection");
		require(freerdp_settings_set_pointer_len(context->settings, FreeRDP_MonitorDefArray,
		                                         nullptr, 0),
		        "restore fixture monitor layout");
		require(freerdp_settings_set_uint32(context->settings, FreeRDP_NumMonitorIds, 0) &&
		            freerdp_settings_set_uint32(context->settings, FreeRDP_MonitorCount, 0),
		        "restore fixture monitor counts");
		auto& rail = sdl.getRailChannelContext();
		Reports reports;
		RailClientContext channel{};
		channel.handle = &reports;
		channel.ClientWindowMove = [](RailClientContext* ctx,
		                              const RAIL_WINDOW_MOVE_ORDER* order) -> UINT
		{
			static_cast<Reports*>(ctx->handle)->moves.push_back(*order);
			return CHANNEL_RC_OK;
		};
		channel.ClientSystemCommand = [](RailClientContext* ctx,
		                                 const RAIL_SYSCOMMAND_ORDER* order) -> UINT
		{
			static_cast<Reports*>(ctx->handle)->commands.push_back(*order);
			return CHANNEL_RC_OK;
		};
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
		{
			char directory[] = "/tmp/sdl-window-identities-XXXXXX";
			require(mkdtemp(directory) != nullptr, "private identity fixture");
			const std::string path = std::string(directory) + "/windows.json";
			SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_WINDOW_SNAPSHOT",
			                           path.c_str(), true);
			SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ID_NAMESPACE",
			                           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", true);
			auto selected = order;
			selected.windowId = 99;
			require(context->update->window->WindowCreate(context, &selected, &state),
			        "selectable window creation");
			RAIL_GET_APPID_RESP_ORDER response{};
			response.windowId = 99;
			response.applicationId[0] = 'T';
			require(channel.ServerGetAppIdResponse(&channel, &response) == CHANNEL_RC_OK,
			        "confirmed server identity");
			require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "identity export");
			struct stat before{}, after{};
			require(stat(path.c_str(), &before) == 0 && (before.st_mode & 0777) == 0600,
			        "private atomic identity export");
			size_t length = 0;
			auto* text = static_cast<char*>(SDL_LoadFile(path.c_str(), &length));
			auto* data = text ? WINPR_JSON_Parse(text) : nullptr;
			require(data && WINPR_JSON_GetArraySize(data) == 1,
			        "only confirmed app windows are selectable");
			WINPR_JSON_Delete(data);
			SDL_free(text);
			require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}) &&
			            stat(path.c_str(), &after) == 0 && before.st_ino == after.st_ino,
			        "ordinary painting does not rewrite window metadata");
			require(context->update->window->WindowDelete(context, &selected),
			        "selected window deletion");
			require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "deleted identity export");
			text = static_cast<char*>(SDL_LoadFile(path.c_str(), &length));
			require(text && std::string(text) == "[]",
			        "deleted identities cannot remain selectable");
			SDL_free(text);
			SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_WINDOW_SNAPSHOT");
			SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ID_NAMESPACE");
			unlink(path.c_str());
			rmdir(directory);
		}
		SDL_Window* window = nullptr;
		int width = 0, height = 0;
		require(rail.windowGeometry(42, window, width, height) && window, "realized window");
		require((SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) != 0, "test window is hidden");
		SDL_Point size{};
		require(SDL_GetWindowSize(window, &size.x, &size.y), "initial local size");
		const auto id = SDL_GetWindowID(window);
		for (const int delta : { 100, -100 })
		{
			reports.moves.clear();
			require(SDL_SetWindowSize(window, size.x + delta, size.y + delta), "local resize");
			rail.syncGeometry(id);
			require(!reports.moves.empty(),
			        delta > 0 ? "growth not reported" : "shrink not reported");
			require(reports.moves.back().windowId == 42, "wrong resize target");
			SDL_Point pixels{};
			require(SDL_GetWindowSizeInPixels(window, &pixels.x, &pixels.y), "resized pixels");
			const auto& move = reports.moves.back();
			require(move.right - move.left == pixels.x,
			        "resize width matches content without custom margins");
			require(move.bottom - move.top == pixels.y,
			        "resize height matches content without custom margins");
			require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "resize repaint");
		}
		reports.moves.clear();
		require(SDL_SetWindowSize(window, size.x + 150, size.y + 150), "logical resize");
		SDL_Event event{};
		event.type = SDL_EVENT_WINDOW_RESIZED;
		event.window.windowID = id;
		event.window.data1 = size.x + 150;
		event.window.data2 = size.y + 150;
		require(sdl.handleEvent(event), "logical resize dispatch");
		require(!reports.moves.empty(), "logical resize not reported to Windows");
		const auto move = reports.moves.back();
		order.fieldFlags = WINDOW_ORDER_FIELD_WND_OFFSET | WINDOW_ORDER_FIELD_WND_SIZE;
		state.windowOffsetX = move.left;
		state.windowOffsetY = move.top;
		state.windowWidth = move.right - move.left;
		state.windowHeight = move.bottom - move.top;
		require(context->update->window->WindowUpdate(context, &order, &state),
		        "server resize echo");
		require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "server echo repaint");
		std::vector<SdlInputWindow> inputs;
		std::optional<size_t> source;
		rail.inputWindows(id, inputs, source);
		require(source.has_value(), "resized input window");
		SDL_Point pixels{};
		require(SDL_GetWindowSizeInPixels(window, &pixels.x, &pixels.y), "input pixel size");
		const float density = SDL_GetWindowPixelDensity(window);
		const SDL_FPoint point{ (50.0f + (pixels.x - state.windowWidth) / 2.0f) / density,
		                        (70.0f + (pixels.y - state.windowHeight) / 2.0f) / density };
		const auto mapped = sdl_window_to_input(inputs, *source, point, {});
		require(mapped && std::abs(mapped->x - (move.left + 50)) < 1.0f &&
		            std::abs(mapped->y - (move.top + 70)) < 1.0f,
		        "resized input misses remote content");
		reports.commands.clear();
		event.type = SDL_EVENT_WINDOW_MAXIMIZED;
		require(sdl.handleEvent(event), "maximize dispatch");
		require(reports.commands.size() == 1 && reports.commands.front().command == SC_MAXIMIZE,
		        "maximize not reported to Windows");
		require(reports.commands.front().windowId == 42, "wrong maximize target");
		order.fieldFlags |= WINDOW_ORDER_FIELD_SHOW;
		state.windowOffsetX = 0;
		state.windowOffsetY = 0;
		state.windowWidth = 1920;
		state.windowHeight = 1200;
		state.showState = 3;
		require(context->update->window->WindowUpdate(context, &order, &state),
		        "maximized server echo");
		require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "maximized repaint");
		inputs.clear();
		source.reset();
		rail.inputWindows(id, inputs, source);
		require(source.has_value(), "maximized input window");
		const auto maxPoint =
		    sdl_window_to_input(inputs, *source, { 50.0f / density, 70.0f / density }, {});
		require(maxPoint && std::abs(maxPoint->x - 50.0f) < 1.0f &&
		            std::abs(maxPoint->y - 70.0f) < 1.0f,
		        "maximized input retains restored window offset");

		order.windowId = 44;
		order.fieldFlags |=
		    WINDOW_ORDER_STATE_NEW | WINDOW_ORDER_FIELD_STYLE | WINDOW_ORDER_FIELD_SHOW;
		state.windowOffsetX = 200;
		state.windowOffsetY = 200;
		state.windowWidth = 800;
		state.windowHeight = 600;
		state.showState = 1;
		require(context->update->window->WindowCreate(context, &order, &state), "second window");
		require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "second realization");
		order.fieldFlags = WINDOW_ORDER_FIELD_WND_SIZE;
		state.windowWidth = 1000;
		state.windowHeight = 800;
		require(context->update->window->WindowUpdate(context, &order, &state),
		        "server size change");
		require(rail.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}), "server size application");
		require(rail.windowGeometry(44, window, width, height) && window, "second local window");
		require(SDL_GetWindowSize(window, &size.x, &size.y), "pending local size");
		reports.moves.clear();
		require(SDL_SetWindowSize(window, size.x - 80, size.y - 80), "pending shrink");
		rail.syncGeometry(SDL_GetWindowID(window));
		require(!reports.moves.empty(), "shrink suppressed by in-flight server geometry");
		redirectedVideo(sdl);
		require(freerdp_settings_set_bool(context->settings, FreeRDP_RemoteApplicationExecFromPipe,
		                                  TRUE),
		        "shared RemoteApp command pipe");
		RAIL_EXEC_RESULT_ORDER execution{};
		execution.execResult = RAIL_EXEC_S_OK;
		require(channel.ServerExecuteResult(&channel, &execution) == CHANNEL_RC_OK,
		        "initial execution acknowledgement");
		execution.execResult = RAIL_EXEC_E_FAIL;
		require(channel.ServerExecuteResult(&channel, &execution) == CHANNEL_RC_OK,
		        "later execution rejection");
		require(!freerdp_shall_disconnect_context(context),
		        "later app failure must not disconnect existing applications");
		require(rail.uninit(&channel), "RAIL teardown");
		require(rail.init(&channel), "RAIL reconnect");
		require(channel.ServerExecuteResult(&channel, &execution) == CHANNEL_RC_OK,
		        "initial app rejection after reconnect");
		require(freerdp_shall_disconnect_context(context),
		        "initial app failure must still abort the connection");
		require(rail.uninit(&channel), "reconnected RAIL teardown");
	}
	freerdp_context_free(instance);
	freerdp_free(instance);
	SDL_Quit();
	return 0;
}
