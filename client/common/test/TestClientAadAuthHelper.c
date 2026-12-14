/* SPDX-License-Identifier: Apache-2.0 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <winpr/crt.h>
#include <winpr/thread.h>
#include <freerdp/client.h>
#include <freerdp/client/aad_helper.h>
#include <freerdp/utils/signal.h>

static DWORD WINAPI cancel_request(void* arg)
{
	Sleep(500);
	freerdp_abort_connect_context(arg);
	return 0;
}

static BOOL test_case(const char* mode)
{
	BOOL valid = FALSE;
	char* token = nullptr;
	char* largeScope = nullptr;
	HANDLE cancel = nullptr;
	char events[] = "./freerdp-aad-helper-XXXXXX";
	const int fd = mkstemp(events);
	if (fd < 0)
		return FALSE;
	close(fd);
	setenv("FREERDP_AAD_TEST_MODE", mode, 1);
	setenv("FREERDP_AAD_TEST_EVENTS", events, 1);

	RDP_CLIENT_ENTRY_POINTS entry = { .Size = sizeof(entry),
	                                  .Version = RDP_CLIENT_INTERFACE_VERSION,
	                                  .ContextSize = sizeof(rdpClientContext) };
	rdpContext* context = freerdp_client_context_new(&entry);
	AadAuthHelper* helper = nullptr;
	if (!context || !freerdp_settings_set_string(context->settings, FreeRDP_AadAuthHelper,
	                                             TEST_SOURCE_DIR "/aad_token_helper.py"))
		goto out;
	helper = aad_auth_helper_start((rdpClientContext*)context);
	if (!helper)
		goto out;
	if ((strcmp(mode, "hang") == 0) || (strcmp(mode, "blocked-write") == 0))
	{
		cancel = CreateThread(nullptr, 0, cancel_request, context, 0, nullptr);
		if (!cancel)
			goto out;
	}
	if (strcmp(mode, "blocked-write") == 0)
	{
		largeScope = calloc(60001, 1);
		if (!largeScope)
			goto out;
		memset(largeScope, 'x', 60000);
	}
	BOOL success = FALSE;
	if (strcmp(mode, "cancelled") == 0)
	{
		rdpClientContext* cctx = (rdpClientContext*)context;
		cctx->aadHelper = helper;
		success = client_failsafe_get_access_token(context->instance, ACCESS_TOKEN_TYPE_AAD, &token,
		                                           2, "encoded-host-scope", "first-key");
		helper = cctx->aadHelper;
		cctx->aadHelper = nullptr;
	}
	else if (strcmp(mode, "gateway") == 0)
		success = aad_auth_helper_get_access_token(helper, ACCESS_TOKEN_TYPE_AVD, &token, 0);
	else
		success = aad_auth_helper_get_access_token(helper, ACCESS_TOKEN_TYPE_AAD, &token, 2,
		                                           largeScope ? largeScope : "encoded-host-scope",
		                                           "first-key");
	const BOOL expectSuccess = (strcmp(mode, "success") == 0) || (strcmp(mode, "fragmented") == 0);
	valid = expectSuccess ? success && token && (strcmp(token, "prototype-host-token") == 0)
	                      : !success && !token;
	free(token);
	token = nullptr;
	if (valid && expectSuccess)
	{
		valid = aad_auth_helper_get_access_token(helper, ACCESS_TOKEN_TYPE_AAD, &token, 2,
		                                         "encoded-host-scope", "second-key") &&
		        token && (strcmp(token, "prototype-host-token") == 0);
	}
	if ((strcmp(mode, "cancelled") == 0) || (strcmp(mode, "hang") == 0) ||
	    (strcmp(mode, "blocked-write") == 0))
		valid = valid && freerdp_shall_disconnect_context(context);
out:
	free(token);
	free(largeScope);
	if (cancel)
	{
		WaitForSingleObject(cancel, INFINITE);
		CloseHandle(cancel);
	}
	aad_auth_helper_stop(helper);
	freerdp_client_context_free(context);
	FILE* log = fopen(events, "r");
	if (log)
	{
		char data[1024] = { 0 };
		(void)fread(data, 1, sizeof(data) - 1, log);
		fclose(log);
		const BOOL legacy = (strcmp(mode, "legacy") == 0) ||
		                    (strcmp(mode, "false-capability") == 0) ||
		                    (strcmp(mode, "string-capability") == 0) ||
		                    (strcmp(mode, "gateway") == 0) || (strcmp(mode, "blocked-write") == 0);
		const BOOL noNavigate =
		    (strcmp(mode, "success") == 0) || (strcmp(mode, "fragmented") == 0) ||
		    (strcmp(mode, "cancelled") == 0) || (strcmp(mode, "hang") == 0) ||
		    (strcmp(mode, "deadline") == 0) || (strcmp(mode, "oversized") == 0) ||
		    (strcmp(mode, "crash") == 0) || (strcmp(mode, "malformed") == 0) ||
		    (strcmp(mode, "blocked-write") == 0);
		valid = valid && (!!strstr(data, "acquire_token\n") != legacy) &&
		        (!!strstr(data, "navigate\n") != noNavigate);
	}
	else
		valid = FALSE;
	unlink(events);
	unsetenv("FREERDP_AAD_TEST_MODE");
	unsetenv("FREERDP_AAD_TEST_EVENTS");
	if (!valid)
		fprintf(stderr, "AAD helper case failed: %s\n", mode);
	return valid;
}

static BOOL test_explicit_helper_priority(void)
{
#ifdef WITH_SSO_MIB
	const char* helpers[] = { TEST_SOURCE_DIR "/aad_token_helper.py", "", nullptr };
	for (size_t i = 0; i < ARRAYSIZE(helpers); i++)
	{
		RDP_CLIENT_ENTRY_POINTS entry = { .Size = sizeof(entry),
		                                  .Version = RDP_CLIENT_INTERFACE_VERSION,
		                                  .ContextSize = sizeof(rdpClientContext) };
		rdpContext* context = freerdp_client_context_new(&entry);
		if (!context)
			return FALSE;
		const pGetCommonAccessToken original = freerdp_get_common_access_token(context);
		BOOL valid =
		    freerdp_settings_set_string(context->settings, FreeRDP_AadAuthHelper, helpers[i]) &&
		    (freerdp_client_start(context) == CHANNEL_RC_OK);
		const rdpClientContext* client = (const rdpClientContext*)context;
		/* Starting the wrapper is lazy: no broker or host-account request is made. */
		valid = valid && ((client->mibClientWrapper == nullptr) == (i == 0)) &&
		        ((freerdp_get_common_access_token(context) == original) == (i == 0));
		valid = (freerdp_client_stop(context) == CHANNEL_RC_OK) && valid;
		freerdp_client_context_free(context);
		if (!valid)
			return FALSE;
	}
#endif
	return TRUE;
}

int TestClientAadAuthHelper(int argc, char** argv)
{
	if (freerdp_handle_signals() != 0)
		return 1;
	if (!test_explicit_helper_priority())
		return 1;
	if ((argc > 1) && (strcmp(argv[1], "--deadline") == 0))
		return test_case("deadline") ? 0 : 1;
	if (argc > 1)
	{
		RDP_CLIENT_ENTRY_POINTS entry = { .Size = sizeof(entry),
		                                  .Version = RDP_CLIENT_INTERFACE_VERSION,
		                                  .ContextSize = sizeof(rdpClientContext) };
		rdpContext* context = freerdp_client_context_new(&entry);
		if (!context)
			return 1;
		BOOL valid = freerdp_settings_set_string(context->settings, FreeRDP_AadAuthHelper, argv[1]);
		for (size_t i = 0; valid && (i < 2); i++)
		{
			char* token = nullptr;
			valid = client_failsafe_get_access_token(context->instance, ACCESS_TOKEN_TYPE_AAD,
			                                         &token, 2, "encoded-host-scope",
			                                         i == 0 ? "first-key" : "second-key") &&
			        token && (strcmp(token, "prototype-host-token") == 0);
			free(token);
		}
		freerdp_client_context_free(context);
		return valid ? 0 : 1;
	}
	const char* modes[] = { "success",     "fragmented",     "legacy",       "false-capability",
	                        "unavailable", "unknown-method", "wrong-scope",  "stale-key",
	                        "empty",       "wrong-type",     "missing",      "cancelled",
	                        "crash",       "oversized",      "hang",         "string-capability",
	                        "gateway",     "malformed",      "blocked-write" };
	for (size_t i = 0; i < ARRAYSIZE(modes); i++)
	{
		if (!test_case(modes[i]))
			return 1;
	}
	return 0;
}
