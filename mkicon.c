/* Gera captura.ico (usado só na compilação). Sem CRT, como o app. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static int in_rrect(double x, double y, double m, double r) {
    double l = m, t = m, R = 1 - m, B = 1 - m;
    if (x < l || x > R || y < t || y > B) return 0;
    double cx = x < l + r ? l + r : x > R - r ? R - r : x;
    double cy = y < t + r ? t + r : y > B - r ? B - r : y;
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}
static int in_mark(double x, double y) {
    double fx = x < 0.5 ? x : 1 - x, fy = y < 0.5 ? y : 1 - y;
    double a = 0.22, L = 0.21, t = 0.085;
    if ((fx >= a && fx <= a + L && fy >= a && fy <= a + t) || (fx >= a && fx <= a + t && fy >= a && fy <= a + L)) return 1;
    return (x - .5) * (x - .5) + (y - .5) * (y - .5) <= 0.085 * 0.085;
}

static unsigned char buf[200000];
static int pos;
static void w8(int v) { buf[pos++] = (unsigned char)v; }
static void w16(int v) { w8(v & 255); w8((v >> 8) & 255); }
static void w32(unsigned v) { w16(v & 0xFFFF); w16(v >> 16); }

static void render(int n) {
    const int SS = 4;
    for (int py = n - 1; py >= 0; py--) for (int px = 0; px < n; px++) { /* bottom-up */
        double bg = 0, mk = 0;
        for (int sy = 0; sy < SS; sy++) for (int sx = 0; sx < SS; sx++) {
            double x = (px + (sx + .5) / SS) / n, y = (py + (sy + .5) / SS) / n;
            if (in_rrect(x, y, 0.03, 0.22)) { bg += 1; if (in_mark(x, y)) mk += 1; }
        }
        bg /= SS * SS; mk /= SS * SS;
        double u = (px + py) / (2.0 * n);
        double r = 0x2D + (0x7B - 0x2D) * u, g = 0x7F + (0x4D - 0x7F) * u, b = 0xF9 + (0xFF - 0xF9) * u;
        double mr = bg > 0 ? mk / bg : 0;
        r = r * (1 - mr) + 255 * mr; g = g * (1 - mr) + 255 * mr; b = b * (1 - mr) + 255 * mr;
        w8((int)(b + .5)); w8((int)(g + .5)); w8((int)(r + .5)); w8((int)(bg * 255 + .5));
    }
}

void WINAPI start(void) {
    static const int sizes[] = { 16, 20, 24, 32, 48, 64 };
    const int N = sizeof sizes / sizeof sizes[0];
    w16(0); w16(1); w16(N);
    unsigned off = 6 + 16 * N;
    for (int i = 0; i < N; i++) {
        int n = sizes[i], mask = ((n + 31) / 32) * 4 * n;
        unsigned sz = 40 + n * n * 4 + mask;
        w8(n); w8(n); w8(0); w8(0); w16(1); w16(32); w32(sz); w32(off);
        off += sz;
    }
    for (int i = 0; i < N; i++) {
        int n = sizes[i], mask = ((n + 31) / 32) * 4 * n;
        w32(40); w32(n); w32(n * 2); w16(1); w16(32);
        w32(0); w32(n * n * 4 + mask); w32(0); w32(0); w32(0); w32(0);
        render(n);
        for (int k = 0; k < mask; k++) w8(0);
    }
    HANDLE f = CreateFileA("captura.ico", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wr;
    WriteFile(f, buf, pos, &wr, NULL);
    CloseHandle(f);
    ExitProcess(0);
}
