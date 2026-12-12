#ifndef FREERDP_CLIENT_AAD_TOKEN_PROVIDER_H
#define FREERDP_CLIENT_AAD_TOKEN_PROVIDER_H

#include <winpr/wtypes.h>

BOOL client_aad_token_provider(const char* scope, const char* req_cnf, char** token);

#endif
