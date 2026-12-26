// The browser UI and its API, reachable from this computer only.
#pragma once
#include <string>

#include "chat.h"

namespace mk {
void serve(ChatEngine& chat, int port);  // returns only on error
extern const char* const kIndexHtml;     // web/index.html, embedded at build time
extern const unsigned long kIndexHtmlSize;
extern const char* const kVersion;  // the commit it was built from, or empty
}  // namespace mk
