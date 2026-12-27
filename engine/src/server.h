// The browser UI and its API, reachable from this computer only.
#pragma once
#include <string>

#include "chat.h"
#include "door.h"
#include "system_load.h"
#include "tunnel.h"

namespace mk {
constexpr int kPorts = 21;  // how many a guided start tries, one after the other
void serve(ChatEngine& chat, Monitor& monitor, Door& door, Tunnel& tunnel, int port, bool guided = false);  // returns only on error. guided: takes the next free port and opens the browser
struct Page { const unsigned char* text; size_t size; };
extern const Page kIndexHtml, kMonitorHtml, kDocumentsJs, kTunnelJs, kChangesJson;  // web/*, embedded at build time
#ifdef _WIN32
extern const Page kStartBat;  // start.bat, as it lies beside the program
#endif
extern const char* const kVersion;           // the release or the commit it was built from, or empty; see update::version()
}  // namespace mk
