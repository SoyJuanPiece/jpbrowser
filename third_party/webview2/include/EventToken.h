// EventToken.h — shim mínimo del Windows SDK (MinGW-w64 no lo incluye).
// Solo define lo que WebView2.h necesita.
#pragma once
typedef struct EventRegistrationToken { __int64 value; } EventRegistrationToken;
