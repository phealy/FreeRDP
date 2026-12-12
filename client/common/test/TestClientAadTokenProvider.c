/* SPDX-License-Identifier: Apache-2.0 */

#include "../aad_token_provider.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <winpr/json.h>
#include <freerdp/client.h>

static int provide(int fd, int mode)
{
	UINT32 size = 0;
	if (recv(fd, &size, sizeof(size), MSG_WAITALL) != sizeof(size))
		return 1;
	size = ntohl(size);
	char buffer[4096] = { 0 };
	if ((size >= sizeof(buffer)) || (recv(fd, buffer, size, MSG_WAITALL) != size))
		return 1;
	WINPR_JSON* request = WINPR_JSON_Parse(buffer);
	const char* scope =
	    WINPR_JSON_GetStringValue(WINPR_JSON_GetObjectItemCaseSensitive(request, "scope"));
	const char* key =
	    WINPR_JSON_GetStringValue(WINPR_JSON_GetObjectItemCaseSensitive(request, "req_cnf"));
	const BOOL valid =
	    scope && key && (strcmp(scope, "encoded-scope") == 0) && (strcmp(key, "current-key") == 0);
	WINPR_JSON_Delete(request);
	if (!valid)
		return 1;
	if (mode == 5)
	{
		size = htonl(65537);
		return send(fd, &size, sizeof(size), MSG_NOSIGNAL) == sizeof(size) ? 0 : 1;
	}
	if (mode == 6)
		return 0;
	const char* responses[] = {
		"{\"scope\":\"encoded-scope\",\"req_cnf\":\"current-key\",\"access_token\":\"host-token\"}",
		"{\"scope\":\"encoded-scope\",\"req_cnf\":\"current-key\"}",
		"{\"scope\":\"other-scope\",\"req_cnf\":\"current-key\",\"access_token\":\"wrong\"}",
		"{\"scope\":\"encoded-scope\",\"req_cnf\":\"stale-key\",\"access_token\":\"wrong\"}",
		"not-json"
	};
	const char* response = responses[mode];
	size = htonl((UINT32)strlen(response));
	if (send(fd, &size, sizeof(size), MSG_NOSIGNAL) != sizeof(size))
		return 1;
	for (size_t i = 0; i < strlen(response); i++)
	{
		if (send(fd, &response[i], 1, MSG_NOSIGNAL) != 1)
			return 1;
	}
	return 0;
}

int TestClientAadTokenProvider(int argc, char** argv)
{
	(void)argc;
	(void)argv;
	for (int repeat = 0; repeat < 4; repeat++)
	{
		for (int mode = 0; mode < 8; mode++)
		{
			int sockets[2] = { -1, -1 };
			if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) != 0)
				return 1;
			const pid_t child = fork();
			if (child < 0)
				return 1;
			if (child == 0)
			{
				close(sockets[0]);
				const int result = provide(sockets[1], mode == 7 ? 0 : mode);
				close(sockets[1]);
				_exit(result);
			}
			close(sockets[1]);
			char number[32] = { 0 };
			(void)snprintf(number, sizeof(number), "%d", sockets[0]);
			setenv("FREERDP_AAD_TOKEN_FD", number, 1);
			char* token = NULL;
			BOOL result = FALSE;
			if (mode == 7)
			{
				RDP_CLIENT_ENTRY_POINTS entry = { 0 };
				entry.Size = sizeof(entry);
				entry.Version = RDP_CLIENT_INTERFACE_VERSION;
				entry.ContextSize = sizeof(rdpClientContext);
				rdpContext* context = freerdp_client_context_new(&entry);
				if (context)
				{
					result =
					    client_failsafe_get_access_token(context->instance, ACCESS_TOKEN_TYPE_AAD,
					                                     &token, 2, "encoded-scope", "current-key");
					freerdp_client_context_free(context);
				}
			}
			else
				result = client_aad_token_provider("encoded-scope", "current-key", &token);
			const BOOL valid = ((mode == 0) || (mode == 7))
			                       ? (result && token && !strcmp(token, "host-token"))
			                       : (!result && !token);
			free(token);
			close(sockets[0]);
			unsetenv("FREERDP_AAD_TOKEN_FD");
			int status = 0;
			if ((waitpid(child, &status, 0) != child) || !WIFEXITED(status) ||
			    (WEXITSTATUS(status) != 0) || !valid)
			{
				fprintf(stderr, "Token provider case %d failed\n", mode);
				return 1;
			}
		}
	}
	return 0;
}
