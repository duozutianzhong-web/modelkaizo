// The browser UI and its API, reachable from this computer only.
#pragma once
#include <string>

#include "chat.h"
#include "system_load.h"

namespace mk {
void serve(ChatEngine& chat, Monitor& monitor, int port);  // returns only on error
struct Page { const unsigned char* text; size_t size; };
extern const Page kIndexHtml, kMonitorHtml, kDocumentsJs;  // web/*, embedded at build time
extern const char* const kVersion;           // the commit it was built from, or empty
}  // namespace mk
