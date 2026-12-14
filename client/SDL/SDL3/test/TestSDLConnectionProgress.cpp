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
connectionProgress(context);
    }
    freerdp_context_free(instance);
    freerdp_free(instance);
    SDL_Quit();
    return 0;
}
