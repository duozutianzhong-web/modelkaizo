// A Vulkan driver without a card, for cards.py. NO_CARD = none (it lists nothing) | refuses (as the real one does without a driver of a
// card) | old (it lacks what 1.1 has) | breaks (it ends the program). LOADED = a file to make, which shows that somebody has loaded it.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#define EXPORT extern "C" __declspec(dllexport)
#define CALL __stdcall
#else
#define EXPORT extern "C"
#define CALL
#endif
using Any = void(CALL*)();
static bool is(const char* what) { const char* s = std::getenv("NO_CARD"); return s && !std::strcmp(s, what); }
static int CALL begin(const void*, const void*, void** i) { static int it; if (is("refuses")) return -9; if (is("breaks")) std::abort(); *i = &it; return 0; }
static void CALL end(void*, const void*) {}
static int CALL list(void*, unsigned* n, void*) { *n = 0; return 0; }
static void CALL other() { std::abort(); }  // nothing else has a sense without a card
EXPORT Any CALL vkGetInstanceProcAddr(void*, const char* name) {
    if (const char* f = std::getenv("LOADED")) if (FILE* o = std::fopen(f, "w")) std::fclose(o);
    if (!std::strcmp(name, "vkCreateInstance")) return reinterpret_cast<Any>(begin);
    if (is("old")) return nullptr;
    return !std::strcmp(name, "vkDestroyInstance") ? reinterpret_cast<Any>(end) : !std::strcmp(name, "vkEnumeratePhysicalDevices") ? reinterpret_cast<Any>(list) : other;
}
