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
#include "../rail_ipc.c"

static size_t executions = 0;
static BOOL reject = FALSE;

DECLSPEC_EXPORT CONNECTION_STATE __wrap_freerdp_get_state(WINPR_ATTR_UNUSED const rdpContext* context);
DECLSPEC_EXPORT CONNECTION_STATE __wrap_freerdp_get_state(WINPR_ATTR_UNUSED const rdpContext* context)
{
	return CONNECTION_STATE_ACTIVE;
}

static UINT execute(WINPR_ATTR_UNUSED RailClientContext* rail, const RAIL_EXEC_ORDER* order)
{
	WINPR_ASSERT(order->flags == 0);
	WINPR_ASSERT(strcmp(order->RemoteApplicationProgram, "||Second") == 0);
	WINPR_ASSERT(strcmp(order->RemoteApplicationWorkingDir, "C:\\Work") == 0);
	WINPR_ASSERT(strcmp(order->RemoteApplicationArguments, "\"hello world\" file.txt") == 0);
	executions++;
	return reject ? ERROR_INVALID_DATA : CHANNEL_RC_OK;
}

int main(void)
{
	char directory[] = "./freerdp-rail-ipc-XXXXXX";
	WINPR_ASSERT(mkdtemp(directory));
	WINPR_ASSERT(setenv("XDG_RUNTIME_DIR", directory, 1) == 0);
	freerdp* instance = freerdp_new();
	WINPR_ASSERT(instance);
	instance->ContextSize = sizeof(rdpClientContext);
	WINPR_ASSERT(freerdp_context_new(instance));
	rdpClientContext* cctx = (rdpClientContext*)instance->context;
	WINPR_ASSERT(freerdp_settings_set_bool(cctx->context.settings,
	                                       FreeRDP_RemoteApplicationExecFromPipe, TRUE));
	WINPR_ASSERT(freerdp_settings_set_string(cctx->context.settings, FreeRDP_ServerHostname,
	                                         "rail-ipc.example.test"));
	cctx->railIpc = rail_ipc_new();
	WINPR_ASSERT(cctx->railIpc);
	RailClientContext rail = WINPR_C_ARRAY_INIT;
	rail.ClientExecute = execute;
	rail_ipc_attach(cctx->railIpc, &rail, cctx);
	WINDOW_ORDER_INFO order = WINPR_C_ARRAY_INIT;
	MONITORED_DESKTOP_ORDER desktop = WINPR_C_ARRAY_INIT;
	WINPR_ASSERT(cctx->context.update->window->MonitoredDesktop(&cctx->context, &order, &desktop));
	char* path = _strdup(cctx->railIpc->path);
	WINPR_ASSERT(path);
	const int writer = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
	WINPR_ASSERT(writer >= 0);
	const char command[] = "{\"flags\":0,\"program\":\"||Second\",\"workingdir\":\"C:\\\\Work\","
	                       "\"arguments\":\"\\\"hello world\\\" file.txt\"}";
	for (size_t x = 0; x < 3; x++)
	{
		reject = x == 1;
		WINPR_ASSERT(write(writer, command, sizeof(command) - 1) == sizeof(command) - 1);
		WINPR_ASSERT(rail_ipc_on_event(&cctx->context, cctx->railIpc));
		WINPR_ASSERT(executions == x + 1);
	}
	WINPR_ASSERT(close(writer) == 0);
	rail_ipc_detach(cctx->railIpc, &rail, cctx);
	WINPR_ASSERT(access(path, F_OK) == -1 && errno == ENOENT);
	free(path);
	rail_ipc_free(cctx->railIpc);
	cctx->railIpc = nullptr;
	freerdp_context_free(instance);
	freerdp_free(instance);
	WINPR_ASSERT(rmdir(directory) == 0);
	return 0;
}
