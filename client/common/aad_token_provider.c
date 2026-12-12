#include "aad_token_provider.h"

#if defined(__linux__)
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <winpr/crt.h>
#include <winpr/json.h>

#define TOKEN_PROVIDER_MAX_MESSAGE 65536U

static BOOL transfer(int fd, void* data, size_t length, BOOL sending)
{
	BYTE* buffer = data;
	while (length > 0)
	{
		const ssize_t rc =
		    sending ? send(fd, buffer, length, MSG_NOSIGNAL) : recv(fd, buffer, length, 0);
		if ((rc < 0) && (errno == EINTR))
			continue;
		if (rc <= 0)
			return FALSE;
		buffer += rc;
		length -= (size_t)rc;
	}
	return TRUE;
}

static BOOL matches(const WINPR_JSON* response, const char* key, const char* expected)
{
	WINPR_JSON* item = WINPR_JSON_GetObjectItemCaseSensitive(response, key);
	const char* value = WINPR_JSON_GetStringValue(item);
	return value && (strcmp(value, expected) == 0);
}
#endif

BOOL client_aad_token_provider(const char* scope, const char* req_cnf, char** token)
{
	*token = NULL;
#if defined(__linux__)
	const char* value = getenv("FREERDP_AAD_TOKEN_FD");
	if (!value || !*value)
		return FALSE;
	char* end = NULL;
	errno = 0;
	const long number = strtol(value, &end, 10);
	if (errno || *end || (number < 3) || (number > INT_MAX))
		return FALSE;
	const int fd = (int)number;
	const struct timeval timeout = { 120, 0 };
	if ((fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) ||
	    (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) ||
	    (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) < 0))
		return FALSE;

	BOOL result = FALSE;
	BOOL received = FALSE;
	char* request = NULL;
	char* response = NULL;
	WINPR_JSON* reply = NULL;
	WINPR_JSON* json = WINPR_JSON_CreateObject();
	if (!json || !WINPR_JSON_AddStringToObject(json, "scope", scope) ||
	    !WINPR_JSON_AddStringToObject(json, "req_cnf", req_cnf))
		goto out;
	request = WINPR_JSON_PrintUnformatted(json);
	if (!request)
		goto out;
	const size_t length = strlen(request);
	if (length > TOKEN_PROVIDER_MAX_MESSAGE)
		goto out;
	UINT32 size = htonl((UINT32)length);
	if (!transfer(fd, &size, sizeof(size), TRUE) || !transfer(fd, request, length, TRUE) ||
	    !transfer(fd, &size, sizeof(size), FALSE))
		goto out;
	size = ntohl(size);
	if ((size == 0) || (size > TOKEN_PROVIDER_MAX_MESSAGE))
		goto out;
	response = calloc((size_t)size + 1, 1);
	if (!response || !transfer(fd, response, size, FALSE))
		goto out;
	reply = WINPR_JSON_ParseWithLength(response, size);
	if (!reply || !matches(reply, "scope", scope) || !matches(reply, "req_cnf", req_cnf))
		goto out;
	received = TRUE;
	const char* access =
	    WINPR_JSON_GetStringValue(WINPR_JSON_GetObjectItemCaseSensitive(reply, "access_token"));
	if (access && *access)
	{
		*token = _strdup(access);
		result = *token != NULL;
	}
out:
	/* A timed-out reply must never be consumed by a subsequent connection attempt. */
	if (!received)
		(void)shutdown(fd, SHUT_RDWR);
	WINPR_JSON_Delete(reply);
	WINPR_JSON_Delete(json);
	free(request);
	winpr_zfree(response);
	return result;
#else
	(void)scope;
	(void)req_cnf;
	return FALSE;
#endif
}
