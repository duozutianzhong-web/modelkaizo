// Which way long texts are read, when the ways take these times.
#include <cstdio>

#include "reading.h"

using namespace mk;
static int bad = 0;
static void expect(bool ok, const char* what) { std::printf("%-70s %s\n", what, ok ? "ok" : "FAILED"); bad += !ok; }

// Reads n tokens as Qwen4::forward() does, a token taking so many seconds there and here; how many were read here.
static int read(Reading& r, int n, double there, double here, int most = 16) {  // most: tokens at a time there
    int sum = 0; for (int a = 0, k; a < n; a += k) { const bool h = r.here(n - a); k = h ? n - a : (n - a) % most ? (n - a) % most : most; r.add(h, k, k * (h ? here : there)); sum += h ? k : 0; }
    return sum;
}
int main() {
    { Reading r; expect(!read(r, 255, 9, 1) && !read(r, 255, 9, 1), "a short text stays on the card, however slow it is"); }
    { Reading r; const int a = read(r, 2048, 9, 1); expect(a >= 1700 && a < 2048, "the first long one begins there and goes on here"); expect(read(r, 2048, 9, 1) == 2048, "a slow card reads no more long ones"); }
    { Reading r; read(r, 2048, 1, 9); expect(!read(r, 2048, 1, 9) && !read(r, 2048, 1, 9), "a fast one reads them all"); }
    { Reading r; int64_t slow = 0; for (int i = 0; i < 100; i++) slow += 2048 - read(r, 2048, 9, 1); expect(slow > 512 && slow < 204800 / 25, "the slower way is timed again, seldom"); }
    { Reading r; for (int i = 0; i < 20; i++) read(r, 2048, 9, 1); for (int i = 0; i < 20; i++) read(r, 2048, 0.5, 1); expect(!read(r, 2048, 0.5, 1), "and taken once it is the faster one"); }
    { Reading r; r.add(false, 16, 1e9); r.add(false, 48, 1e9); for (int i = 0; i < 40; i++) r.add(false, 16, 16); read(r, 512, 1, 9); expect(!r.here(2048), "making the programs does not count"); }
    { Reading r; read(r, 2000, 1e9, 1, 2048); int64_t slow = 0; for (int i = 0; i < 100; i++) slow += 2000 - read(r, 2000, 9, 1, 2048); expect(slow > 2000 && slow < 200000 / 12, "the same where the card takes a text as a whole"); }
    { Reading r; read(r, 2000, 1e9, 1, 2048); for (int i = 0; i < 2; i++) read(r, 2000, 0.5, 1, 2048); expect(!read(r, 2000, 0.5, 1, 2048), "a fast card is not blamed for its programs"); }
    return bad != 0;
}
