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
