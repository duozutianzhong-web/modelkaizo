// The Vulkan driver of this system, but a card that fails, for update.py. DRIVER = the real library. FAILS = a file: once it holds a number k, the
// lists take 0.3 s, so that the engine sends one stage at a time, and the k-th of them ends with "device lost", as does all that is asked for afterwards.
#include <dlfcn.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using Any = void (*)(); using Get = Any (*)(void*, const char*); using Submit = int (*)(void*, unsigned, const void*, unsigned long long); using Wait = int (*)(void*, unsigned, const unsigned long long*, unsigned, unsigned long long);
static Get of_instance, of_device; static Submit submit; static Wait wait_for; static int left = 0; static bool lost = false; constexpr int kLost = -4;
static int send(void* q, unsigned n, const void* s, unsigned long long fence) {
    if (!left) if (const char* f = std::getenv("FAILS")) if (FILE* o = std::fopen(f, "r")) { if (std::fscanf(o, "%d", &left) != 1) left = 0; std::fclose(o); }
    return lost ? kLost : submit(q, n, s, fence);
}
static int finish(void* d, unsigned n, const unsigned long long* fences, unsigned all, unsigned long long most) {
    if (lost) return kLost;
    const int r = wait_for(d, n, fences, all, most); if (left) { usleep(300000); lost = !--left; }
    return lost ? kLost : r;
}
static Any device(void* d, const char* name) {
    const Any real = of_device(d, name);
    if (!std::strcmp(name, "vkQueueSubmit")) { submit = reinterpret_cast<Submit>(real); return reinterpret_cast<Any>(send); }
    if (!std::strcmp(name, "vkWaitForFences")) { wait_for = reinterpret_cast<Wait>(real); return reinterpret_cast<Any>(finish); }
    return real;
}
extern "C" Any vkGetInstanceProcAddr(void* i, const char* name) {
    if (!of_instance) { void* h = dlopen(std::getenv("DRIVER"), RTLD_NOW | RTLD_LOCAL); of_instance = h ? reinterpret_cast<Get>(dlsym(h, "vkGetInstanceProcAddr")) : nullptr; if (!of_instance) std::abort(); }
    const Any real = of_instance(i, name); if (std::strcmp(name, "vkGetDeviceProcAddr")) return real;
    of_device = reinterpret_cast<Get>(real); return reinterpret_cast<Any>(device);
}
