/*
 * Captura — ferramenta pessoal de captura de tela (substituto leve do Lightshot).
 *
 * Projeto para ser o mais leve possível em segundo plano:
 *  - C puro, sem runtime C (sem CRT), só DLLs do sistema já carregadas pelo Windows.
 *  - Em repouso: uma janela oculta + ícone na bandeja + atalho PrtScr. Zero timers, zero CPU.
 *  - GDI+ e a caixa "Salvar como" só são carregados no momento da captura e liberados depois.
 *  - Após cada captura a memória de trabalho é devolvida ao sistema.
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#define _WIN32_IE 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <intrin.h>

/* ------------------------------------------------------------------ runtime mínimo */
void *memset(void *d, int c, size_t n) { __stosb((unsigned char *)d, (unsigned char)c, n); return d; }
void *memcpy(void *d, const void *s, size_t n) { __movsb((unsigned char *)d, (const unsigned char *)s, n); return d; }
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *a = d; const unsigned char *b = s;
    if (a < b) __movsb(a, b, n); else while (n--) a[n] = b[n];
    return d;
}

static HANDLE g_heap;
static void *xalloc(SIZE_T n) { return HeapAlloc(g_heap, HEAP_ZERO_MEMORY, n); }
static void *xrealloc(void *p, SIZE_T n) { return p ? HeapReAlloc(g_heap, HEAP_ZERO_MEMORY, p, n) : xalloc(n); }
static void xfree(void *p) { if (p) HeapFree(g_heap, 0, p); }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int absi(int v) { return v < 0 ? -v : v; }
static RECT rnorm(RECT r) {
    RECT o;
    o.left = r.left < r.right ? r.left : r.right;  o.right = r.left < r.right ? r.right : r.left;
    o.top = r.top < r.bottom ? r.top : r.bottom;   o.bottom = r.top < r.bottom ? r.bottom : r.top;
    return o;
}

/* ------------------------------------------------------------------ DLLs sob demanda (repouso mínimo)
 * Em repouso o programa só tem janela oculta, ícone e atalho. Importar shell32 e advapi32 de forma estática
 * carregaria ~15 DLLs (windows.storage, combase, rpcrt4, shlwapi...) para sempre. Aqui:
 *  - o registro vem de kernelbase.dll, que já está em todo processo (advapi32 só repassa para ele);
 *  - o shell32 é carregado só no instante de usar (bandeja, pasta, "abrir") e liberado em seguida. */
typedef LONG (WINAPI *PFN_RegOpen)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *PFN_RegCreate)(HKEY, LPCWSTR, DWORD, LPWSTR, DWORD, REGSAM, LPSECURITY_ATTRIBUTES, PHKEY, LPDWORD);
typedef LONG (WINAPI *PFN_RegQuery)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *PFN_RegSet)(HKEY, LPCWSTR, DWORD, DWORD, const BYTE *, DWORD);
typedef LONG (WINAPI *PFN_RegDel)(HKEY, LPCWSTR);
typedef LONG (WINAPI *PFN_RegClose)(HKEY);
static PFN_RegOpen pRegOpen; static PFN_RegCreate pRegCreate; static PFN_RegQuery pRegQuery;
static PFN_RegSet pRegSet; static PFN_RegDel pRegDel; static PFN_RegClose pRegClose;
static BOOL reg_ready(void) {
    if (pRegClose) return TRUE;
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    if (!kb) kb = LoadLibraryExW(L"kernelbase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!kb) return FALSE;
    pRegOpen = (PFN_RegOpen)(void *)GetProcAddress(kb, "RegOpenKeyExW");
    pRegCreate = (PFN_RegCreate)(void *)GetProcAddress(kb, "RegCreateKeyExW");
    pRegQuery = (PFN_RegQuery)(void *)GetProcAddress(kb, "RegQueryValueExW");
    pRegSet = (PFN_RegSet)(void *)GetProcAddress(kb, "RegSetValueExW");
    pRegDel = (PFN_RegDel)(void *)GetProcAddress(kb, "RegDeleteValueW");
    pRegClose = (PFN_RegClose)(void *)GetProcAddress(kb, "RegCloseKey");
    if (!pRegOpen || !pRegCreate || !pRegQuery || !pRegSet || !pRegDel || !pRegClose) { pRegClose = NULL; return FALSE; }
    return TRUE;
}
static LONG lz_RegOpenKeyExW(HKEY k, LPCWSTR s, DWORD o, REGSAM a, PHKEY r) { return reg_ready() ? pRegOpen(k, s, o, a, r) : ERROR_PROC_NOT_FOUND; }
static LONG lz_RegCreateKeyExW(HKEY k, LPCWSTR s, DWORD r0, LPWSTR c, DWORD o, REGSAM a, LPSECURITY_ATTRIBUTES sa, PHKEY r, LPDWORD d) {
    return reg_ready() ? pRegCreate(k, s, r0, c, o, a, sa, r, d) : ERROR_PROC_NOT_FOUND;
}
static LONG lz_RegQueryValueExW(HKEY k, LPCWSTR s, LPDWORD rs, LPDWORD t, LPBYTE d, LPDWORD n) { return reg_ready() ? pRegQuery(k, s, rs, t, d, n) : ERROR_PROC_NOT_FOUND; }
static LONG lz_RegSetValueExW(HKEY k, LPCWSTR s, DWORD r0, DWORD t, const BYTE *d, DWORD n) { return reg_ready() ? pRegSet(k, s, r0, t, d, n) : ERROR_PROC_NOT_FOUND; }
static LONG lz_RegDeleteValueW(HKEY k, LPCWSTR s) { return reg_ready() ? pRegDel(k, s) : ERROR_PROC_NOT_FOUND; }
static LONG lz_RegCloseKey(HKEY k) { return reg_ready() ? pRegClose(k) : ERROR_PROC_NOT_FOUND; }
#define RegOpenKeyExW lz_RegOpenKeyExW
#define RegCreateKeyExW lz_RegCreateKeyExW
#define RegQueryValueExW lz_RegQueryValueExW
#define RegSetValueExW lz_RegSetValueExW
#define RegDeleteValueW lz_RegDeleteValueW
#define RegCloseKey lz_RegCloseKey

static HMODULE s_sh;
static BOOL s_shHold; /* ShellExecute pode ter trabalho assíncrono dentro do shell32: depois dele não se descarrega */
static void *shproc(const char *name) {
    if (!s_sh) s_sh = LoadLibraryExW(L"shell32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return s_sh ? (void *)GetProcAddress(s_sh, name) : NULL;
}
static void shrelease(void) {
    if (s_sh && !s_shHold) { FreeLibrary(s_sh); s_sh = NULL; }
}
static BOOL lz_Shell_NotifyIconW(DWORD m, PNOTIFYICONDATAW n) {
    typedef BOOL (WINAPI *F)(DWORD, PNOTIFYICONDATAW);
    F f = (F)shproc("Shell_NotifyIconW");
    BOOL r = f ? f(m, n) : FALSE;
    shrelease();
    return r;
}
static HRESULT lz_SHGetFolderPathW(HWND w, int csidl, HANDLE tok, DWORD fl, LPWSTR out) {
    typedef HRESULT (WINAPI *F)(HWND, int, HANDLE, DWORD, LPWSTR);
    F f = (F)shproc("SHGetFolderPathW");
    HRESULT r = f ? f(w, csidl, tok, fl, out) : E_FAIL;
    shrelease();
    return r;
}
static int lz_SHCreateDirectoryExW(HWND w, LPCWSTR p, const SECURITY_ATTRIBUTES *sa) {
    typedef int (WINAPI *F)(HWND, LPCWSTR, const SECURITY_ATTRIBUTES *);
    F f = (F)shproc("SHCreateDirectoryExW");
    int r = f ? f(w, p, sa) : ERROR_PROC_NOT_FOUND;
    shrelease();
    return r;
}
static HINSTANCE lz_ShellExecuteW(HWND w, LPCWSTR op, LPCWSTR file, LPCWSTR par, LPCWSTR dir, int show) {
    typedef HINSTANCE (WINAPI *F)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
    F f = (F)shproc("ShellExecuteW");
    s_shHold = TRUE;
    return f ? f(w, op, file, par, dir, show) : (HINSTANCE)0;
}
#define Shell_NotifyIconW lz_Shell_NotifyIconW
#define SHGetFolderPathW lz_SHGetFolderPathW
#define SHCreateDirectoryExW lz_SHCreateDirectoryExW
#define ShellExecuteW lz_ShellExecuteW

/* ------------------------------------------------------------------ GDI+ (carregado sob demanda) */
typedef struct { UINT32 ver; void *cb; BOOL noThread; BOOL noCodecs; } GpStartupInput;
typedef struct { float X, Y; } GpPointF;
typedef struct { GUID Guid; ULONG NumberOfValues; ULONG Type; void *Value; } GpEncParam;
typedef struct { UINT Count; GpEncParam Param[1]; } GpEncParams;

#define GPFUNCS \
    X(int, GdiplusStartup, (ULONG_PTR *, const GpStartupInput *, void *)) \
    X(void, GdiplusShutdown, (ULONG_PTR)) \
    X(int, GdipCreateFromHDC, (HDC, void **)) \
    X(int, GdipDeleteGraphics, (void *)) \
    X(int, GdipSetSmoothingMode, (void *, int)) \
    X(int, GdipSetClipRectI, (void *, int, int, int, int, int)) \
    X(int, GdipTranslateWorldTransform, (void *, float, float, int)) \
    X(int, GdipCreatePen1, (DWORD, float, int, void **)) \
    X(int, GdipDeletePen, (void *)) \
    X(int, GdipSetPenLineCap197819, (void *, int, int, int)) \
    X(int, GdipSetPenLineJoin, (void *, int)) \
    X(int, GdipDrawLine, (void *, void *, float, float, float, float)) \
    X(int, GdipDrawLineI, (void *, void *, int, int, int, int)) \
    X(int, GdipDrawLinesI, (void *, void *, const POINT *, int)) \
    X(int, GdipDrawRectangleI, (void *, void *, int, int, int, int)) \
    X(int, GdipDrawEllipseI, (void *, void *, int, int, int, int)) \
    X(int, GdipCreateSolidFill, (DWORD, void **)) \
    X(int, GdipDeleteBrush, (void *)) \
    X(int, GdipFillPolygon, (void *, void *, const GpPointF *, int, int)) \
    X(int, GdipFillEllipse, (void *, void *, float, float, float, float)) \
    X(int, GdipFillRectangleI, (void *, void *, int, int, int, int)) \
    X(int, GdipCreateBitmapFromScan0, (int, int, int, int, BYTE *, void **)) \
    X(int, GdipSaveImageToFile, (void *, const WCHAR *, const CLSID *, const GpEncParams *)) \
    X(int, GdipDisposeImage, (void *))

#define X(ret, name, args) typedef ret (WINAPI *PFN_##name) args; static PFN_##name p##name;
GPFUNCS
#undef X

static HMODULE g_gp;
static ULONG_PTR g_gpTok;

static BOOL gp_load(void) {
    if (g_gp) return TRUE;
    g_gp = LoadLibraryExW(L"gdiplus.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32); /* nunca da pasta do programa */
    if (!g_gp) return FALSE;
#define X(ret, name, args) p##name = (PFN_##name)(void *)GetProcAddress(g_gp, #name); if (!p##name) goto fail;
    GPFUNCS
#undef X
    {
        GpStartupInput in = { 1, 0, FALSE, FALSE };
        if (pGdiplusStartup(&g_gpTok, &in, NULL) != 0) goto fail;
    }
    return TRUE;
fail:
    FreeLibrary(g_gp); g_gp = 0;
    return FALSE;
}
static void gp_unload(void) {
    if (!g_gp) return;
    pGdiplusShutdown(g_gpTok);
    FreeLibrary(g_gp); g_gp = 0;
}

/* ------------------------------------------------------------------ bitmaps */
typedef struct { HDC dc; HBITMAP bmp; HGDIOBJ old; DWORD *px; int w, h; } Dib;

static BOOL dib_create(Dib *d, int w, int h) {
    BITMAPINFO bi;
    memset(d, 0, sizeof *d);
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    d->bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&d->px, NULL, 0);
    if (!d->bmp) return FALSE;
    d->dc = CreateCompatibleDC(NULL);
    d->old = SelectObject(d->dc, d->bmp);
    d->w = w; d->h = h;
    return TRUE;
}
static void dib_free(Dib *d) {
    if (d->dc) { SelectObject(d->dc, d->old); DeleteDC(d->dc); }
    if (d->bmp) DeleteObject(d->bmp);
    memset(d, 0, sizeof *d);
}

/* ------------------------------------------------------------------ estado */
enum { T_NONE, T_PEN, T_LINE, T_ARROW, T_RECT, T_ELLIPSE, T_MARKER, T_TEXT, T_BLUR,
       B_COLOR = 20, B_UNDO, B_FULL, B_QSAVE, B_SAVE, B_COPY, B_CLOSE };
enum { M_IDLE, M_SELECTING, M_MOVING, M_RESIZING, M_DRAWING };

static const int TOOLS_V[] = { T_PEN, T_LINE, T_ARROW, T_RECT, T_ELLIPSE, T_MARKER, T_TEXT, T_BLUR, B_COLOR, B_UNDO };
static const int ACTS_H[] = { B_FULL, B_QSAVE, B_SAVE, B_COPY, B_CLOSE };
#define NV ((int)(sizeof TOOLS_V / sizeof TOOLS_V[0]))
#define NH ((int)(sizeof ACTS_H / sizeof ACTS_H[0]))

static const COLORREF PALETTE[12] = {
    RGB(229, 57, 53), RGB(251, 140, 0), RGB(253, 216, 53), RGB(67, 160, 71), RGB(0, 172, 193), RGB(30, 136, 229),
    RGB(142, 36, 170), RGB(216, 27, 96), RGB(255, 255, 255), RGB(117, 117, 117), RGB(0, 0, 0), RGB(109, 76, 65)
};

#define ACCENT RGB(45, 127, 249)

typedef struct {
    int type, width;
    COLORREF color;
    RECT r;                 /* linha/seta: (left,top)->(right,bottom); retângulos: cantos; texto: origem */
    POINT *pts; int n, cap; /* caneta / marcador */
    WCHAR *txt; int tn, tcap;
} Shape;

static struct {
    HWND hwnd;
    int vx, vy;
    Dib base, back;         /* base: captura (só os monitores reais são escritos); back: faixa de BANDH linhas */
    float s;
    HFONT uiFont, iconFont;
    int hasSel, mode, handle, tool, hover, editing, showPalette;
    RECT sel, selStart, prevBounds;
    POINT anchor;
    Shape *shapes; int n, cap;
    Shape cur;
    RECT tbV, tbH, pal, lbl, tip;
    WCHAR lblText[32], tipText[96];
    /* snap: janelas visíveis (coletadas ao abrir), janela sob o mouse, guias magnéticas */
    RECT *win; int nwin;
    RECT mon[8]; int nmon;
    POINT press;
    int gx, gy;
} O;

static HINSTANCE g_inst;
static HWND g_main;
static UINT g_wmTaskbar;
static BOOL g_hk1, g_hk2;
static COLORREF g_color = RGB(229, 57, 53);
static int g_width = 3;
static BOOL g_snap = TRUE;
static WCHAR g_saveDir[MAX_PATH];
static WCHAR g_lastSaved[MAX_PATH];

#define S(x) ((int)((x) * O.s + 0.5f))
#define BTN 32
#define PAD 3
#define GAP 6
#define GRIP 7
#define BANDH 96 /* altura da faixa de pintura: 3000 x 96 x 4 = ~1 MB em vez de um bitmap de tela inteira */

#define MAIN_CLASS L"CapturaMain"
#define OVL_CLASS L"CapturaOverlay"
#define REGKEY L"Software\\Captura"
#define RUNKEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define WM_TRAY (WM_APP + 1)
#define WM_DOCAPTURE (WM_APP + 2)
#define WM_DOFULL (WM_APP + 3)
#define HK_REGION 1
#define HK_FULL 2
#define ID_TRAY 1
enum { IDM_CAPTURE = 100, IDM_FULL, IDM_FOLDER, IDM_SNAP, IDM_AUTOSTART, IDM_EXIT };

static void redraw(void);
static void overlay_close(void);

static void trim(void) { SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }

static DWORD argb(COLORREF c, BYTE a) {
    return ((DWORD)a << 24) | ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c);
}
static HFONT mkfont(int px, int weight, const WCHAR *face, DWORD quality) {
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, quality, DEFAULT_PITCH, face);
}

/* ------------------------------------------------------------------ texto e caminhos com limite
 * Nada aqui usa wsprintfW com %s: ele não tem limite de tamanho. Tudo que junta caminhos passa por
 * wcat (copia no máximo cap-1 caracteres). Caminhos têm no máximo MAX_PATH; a pasta de salvamento
 * fica abaixo de MAXDIR para sempre sobrar espaço para "\Captura_AAAA-MM-DD_hh-mm-ss_99.png". */
#define MAXDIR (MAX_PATH - 48)
static void wcat(WCHAR *d, int cap, const WCHAR *s) {
    int n = lstrlenW(d);
    if (n < cap - 1) lstrcpynW(d + n, s, cap - n);
}
/* caminho absoluto em disco local ("X:\..."), sem ".." e curto o bastante; recusa UNC, relativo e URL */
static BOOL dir_syntax_ok(const WCHAR *d) {
    int n = lstrlenW(d);
    if (n < 3 || n > MAXDIR) return FALSE;
    if (!((d[0] >= L'A' && d[0] <= L'Z') || (d[0] >= L'a' && d[0] <= L'z')) || d[1] != L':' || d[2] != L'\\') return FALSE;
    for (const WCHAR *p = d; p[0]; p++)
        if (p[0] == L'.' && p[1] == L'.' && (p == d || p[-1] == L'\\') && (p[2] == 0 || p[2] == L'\\')) return FALSE;
    return TRUE;
}
/* pasta existente, de verdade (não é link/junção) */
static BOOL dir_is_plain(const WCHAR *d) {
    DWORD a = GetFileAttributesW(d);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

/* ------------------------------------------------------------------ configurações */
static void settings_load(void) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REGKEY, 0, KEY_READ, &k) == 0) {
        DWORD v, t, sz = sizeof v;
        if (RegQueryValueExW(k, L"Color", 0, &t, (BYTE *)&v, &sz) == 0 && t == REG_DWORD) g_color = v & 0xFFFFFF;
        sz = sizeof v;
        if (RegQueryValueExW(k, L"Width", 0, &t, (BYTE *)&v, &sz) == 0 && t == REG_DWORD) g_width = clampi((int)v, 1, 20);
        sz = sizeof v;
        if (RegQueryValueExW(k, L"Snap", 0, &t, (BYTE *)&v, &sz) == 0 && t == REG_DWORD) g_snap = v != 0;
        sz = sizeof g_saveDir - sizeof(WCHAR);
        if (RegQueryValueExW(k, L"SaveDir", 0, &t, (BYTE *)g_saveDir, &sz) != 0 || t != REG_SZ) g_saveDir[0] = 0;
        RegCloseKey(k);
    }
    if (g_saveDir[0] && !dir_syntax_ok(g_saveDir)) g_saveDir[0] = 0; /* valor adulterado ou inválido: volta ao padrão */
    if (!g_saveDir[0]) {
        if (SHGetFolderPathW(NULL, CSIDL_MYPICTURES, NULL, 0, g_saveDir) != S_OK) GetTempPathW(MAX_PATH, g_saveDir);
        int l = lstrlenW(g_saveDir);
        if (l && g_saveDir[l - 1] == L'\\') g_saveDir[--l] = 0;
        wcat(g_saveDir, MAX_PATH, L"\\Capturas");
        if (!dir_syntax_ok(g_saveDir)) lstrcpynW(g_saveDir, L"C:\\Capturas", MAX_PATH);
    }
}
static void settings_save(void) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == 0) {
        DWORD v = g_color; RegSetValueExW(k, L"Color", 0, REG_DWORD, (BYTE *)&v, 4);
        v = (DWORD)g_width; RegSetValueExW(k, L"Width", 0, REG_DWORD, (BYTE *)&v, 4);
        v = g_snap ? 1 : 0; RegSetValueExW(k, L"Snap", 0, REG_DWORD, (BYTE *)&v, 4);
        RegSetValueExW(k, L"SaveDir", 0, REG_SZ, (BYTE *)g_saveDir, (lstrlenW(g_saveDir) + 1) * sizeof(WCHAR));
        RegCloseKey(k);
    }
}
static BOOL autostart_get(void) {
    HKEY k; BOOL on = FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_READ, &k) == 0) {
        on = RegQueryValueExW(k, L"Captura", 0, NULL, NULL, NULL) == 0;
        RegCloseKey(k);
    }
    return on;
}
static void autostart_set(BOOL on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_WRITE, &k) != 0) return;
    if (on) {
        WCHAR exe[MAX_PATH], val[MAX_PATH + 16];
        DWORD el = GetModuleFileNameW(NULL, exe, MAX_PATH);
        if (el == 0 || el >= MAX_PATH) { RegCloseKey(k); return; }
        val[0] = 0;
        wcat(val, MAX_PATH + 16, L"\"");
        wcat(val, MAX_PATH + 16, exe);
        wcat(val, MAX_PATH + 16, L"\" /tray");
        RegSetValueExW(k, L"Captura", 0, REG_SZ, (BYTE *)val, (lstrlenW(val) + 1) * sizeof(WCHAR));
    } else {
        RegDeleteValueW(k, L"Captura");
    }
    RegCloseKey(k);
}

/* ------------------------------------------------------------------ bandeja */
static BOOL tray_add(void) {
    NOTIFYICONDATAW n;
    memset(&n, 0, sizeof n);
    n.cbSize = sizeof n; n.hWnd = g_main; n.uID = ID_TRAY;
    n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    lstrcpynW(n.szTip, L"Captura — PrtScr captura uma área", 128);
    return Shell_NotifyIconW(NIM_ADD, &n);
}
static void tray_del(void) {
    NOTIFYICONDATAW n;
    memset(&n, 0, sizeof n);
    n.cbSize = sizeof n; n.hWnd = g_main; n.uID = ID_TRAY;
    Shell_NotifyIconW(NIM_DELETE, &n);
}
static void balloon(const WCHAR *title, const WCHAR *msg) {
    NOTIFYICONDATAW n;
    memset(&n, 0, sizeof n);
    n.cbSize = sizeof n; n.hWnd = g_main; n.uID = ID_TRAY;
    n.uFlags = NIF_INFO | NIF_REALTIME;
    n.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    lstrcpynW(n.szInfoTitle, title, 64);
    lstrcpynW(n.szInfo, msg, 256);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void hotkeys_register(void) {
    if (!g_hk1) g_hk1 = RegisterHotKey(g_main, HK_REGION, MOD_NOREPEAT, VK_SNAPSHOT);
    if (!g_hk2) g_hk2 = RegisterHotKey(g_main, HK_FULL, MOD_SHIFT | MOD_NOREPEAT, VK_SNAPSHOT);
}

/* ------------------------------------------------------------------ arquivos */
static void make_base_name(WCHAR *out) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wsprintfW(out, L"Captura_%04d-%02d-%02d_%02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}
/* Reserva um nome novo na pasta de capturas: o arquivo é criado vazio de forma atômica (CREATE_NEW), então
 * nunca sobrescreve nada nem segue link. Devolve FALSE (out vazio) se não der. out tem MAX_PATH. */
static BOOL make_quick_path(WCHAR *out) {
    WCHAR base[64];
    out[0] = 0;
    if (!dir_syntax_ok(g_saveDir)) return FALSE;
    make_base_name(base);
    SHCreateDirectoryExW(NULL, g_saveDir, NULL);
    if (!dir_is_plain(g_saveDir)) return FALSE;
    for (int i = 1; i < 1000; i++) {
        WCHAR suf[16];
        out[0] = 0;
        wcat(out, MAX_PATH, g_saveDir); wcat(out, MAX_PATH, L"\\"); wcat(out, MAX_PATH, base);
        if (i > 1) { wsprintfW(suf, L"_%d", i); wcat(out, MAX_PATH, suf); }
        wcat(out, MAX_PATH, L".png");
        HANDLE h = CreateFileW(out, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return TRUE; }
        DWORD e = GetLastError();
        if (e != ERROR_FILE_EXISTS && e != ERROR_ALREADY_EXISTS) break;
    }
    out[0] = 0;
    return FALSE;
}
static BOOL ends_with_i(const WCHAR *s, const WCHAR *suf) {
    int a = lstrlenW(s), b = lstrlenW(suf);
    return a >= b && lstrcmpiW(s + a - b, suf) == 0;
}
static BOOL save_image(const Dib *d, const WCHAR *path) {
    static const CLSID PNG = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    static const CLSID JPG = { 0x557cf401, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    static const CLSID BMP = { 0x557cf400, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    static const GUID QUALITY = { 0x1d5be4b5, 0xfa4a, 0x452d, { 0x9c, 0xdd, 0x5d, 0xb3, 0x51, 0x05, 0xe7, 0xeb } };
    const CLSID *enc = &PNG;
    GpEncParams ep, *pep = NULL;
    if (!gp_load()) return FALSE;
    ULONG q = 92;
    if (ends_with_i(path, L".jpg") || ends_with_i(path, L".jpeg")) {
        enc = &JPG;
        ep.Count = 1; ep.Param[0].Guid = QUALITY; ep.Param[0].NumberOfValues = 1; ep.Param[0].Type = 4; ep.Param[0].Value = &q;
        pep = &ep;
    } else if (ends_with_i(path, L".bmp")) {
        enc = &BMP;
    }
    void *bmp;
    if (pGdipCreateBitmapFromScan0(d->w, d->h, d->w * 4, 0x00022009 /* 32bppRGB */, (BYTE *)d->px, &bmp) != 0) return FALSE;
    int st = pGdipSaveImageToFile(bmp, path, enc, pep);
    pGdipDisposeImage(bmp);
    return st == 0;
}
static void copy_clip(const Dib *d) {
    SIZE_T px = (SIZE_T)d->w * d->h * 4;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + px);
    if (!g) return;
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)GlobalLock(g);
    if (!bh) { GlobalFree(g); return; }
    memset(bh, 0, sizeof *bh);
    bh->biSize = sizeof *bh; bh->biWidth = d->w; bh->biHeight = d->h; bh->biPlanes = 1;
    bh->biBitCount = 32; bh->biCompression = BI_RGB; bh->biSizeImage = (DWORD)px;
    DWORD *dst = (DWORD *)(bh + 1);
    for (int y = 0; y < d->h; y++) memcpy(dst + (SIZE_T)(d->h - 1 - y) * d->w, d->px + (SIZE_T)y * d->w, (SIZE_T)d->w * 4);
    GlobalUnlock(g);
    for (int i = 0; i < 10; i++) {
        if (OpenClipboard(g_main)) {
            EmptyClipboard();
            if (!SetClipboardData(CF_DIB, g)) GlobalFree(g);
            CloseClipboard();
            return;
        }
        Sleep(30);
    }
    GlobalFree(g);
}
static void notify_saved(const WCHAR *path) {
    WCHAR msg[MAX_PATH + 64];
    lstrcpynW(g_lastSaved, path, MAX_PATH);
    msg[0] = 0;
    wcat(msg, MAX_PATH + 64, path);
    wcat(msg, MAX_PATH + 64, L"\nClique para abrir a pasta.");
    balloon(L"Captura salva", msg);
}
/* abre a pasta de capturas (ou seleciona o último arquivo) sempre com o explorer.exe do Windows, por caminho
 * absoluto, e só se a pasta for uma pasta de verdade: nunca "executa" o valor vindo do registro */
static BOOL explorer_path(WCHAR *ex) {
    UINT n = GetWindowsDirectoryW(ex, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 16) return FALSE;
    wcat(ex, MAX_PATH, L"\\explorer.exe");
    return TRUE;
}
static void open_dir(void) {
    WCHAR ex[MAX_PATH], arg[MAX_PATH + 16];
    if (!explorer_path(ex) || !dir_syntax_ok(g_saveDir)) return;
    SHCreateDirectoryExW(NULL, g_saveDir, NULL);
    if (!dir_is_plain(g_saveDir)) return;
    arg[0] = 0;
    wcat(arg, MAX_PATH + 16, L"\"");
    wcat(arg, MAX_PATH + 16, g_saveDir);
    wcat(arg, MAX_PATH + 16, L"\"");
    ShellExecuteW(NULL, L"open", ex, arg, NULL, SW_SHOWNORMAL);
}
static void open_last_saved(void) {
    WCHAR ex[MAX_PATH], arg[MAX_PATH + 16];
    if (g_lastSaved[0] && explorer_path(ex) && GetFileAttributesW(g_lastSaved) != INVALID_FILE_ATTRIBUTES) {
        arg[0] = 0;
        wcat(arg, MAX_PATH + 16, L"/select,\"");
        wcat(arg, MAX_PATH + 16, g_lastSaved);
        wcat(arg, MAX_PATH + 16, L"\"");
        ShellExecuteW(NULL, L"open", ex, arg, NULL, SW_SHOWNORMAL);
    } else {
        open_dir();
    }
}

/* ------------------------------------------------------------------ formas */
/* texto digitado pode ser sensível (anotação em cima de uma captura): zera antes de devolver a memória */
static void wipe(void *p, SIZE_T n) { volatile unsigned char *b = (volatile unsigned char *)p; while (n--) *b++ = 0; }
static void shape_free(Shape *s) {
    if (s->txt) wipe(s->txt, (SIZE_T)s->tcap * sizeof(WCHAR));
    xfree(s->pts); xfree(s->txt);
    memset(s, 0, sizeof *s);
}
/* cresce um vetor dobrando a capacidade; falha (sem perder o bloco antigo) se estourar ou faltar memória */
#define MAX_SHAPES 4096
#define MAX_PTS 200000
#define MAX_TXT 4096
static BOOL grow(void **p, int *cap, int first, int limit, SIZE_T el) {
    int nc = *cap ? *cap * 2 : first;
    if (nc > limit) nc = limit;
    if (nc <= *cap) return FALSE;
    void *q = xrealloc(*p, (SIZE_T)nc * el);
    if (!q) return FALSE;
    *p = q; *cap = nc;
    return TRUE;
}
static void shapes_push(Shape *s) {
    if (O.n == O.cap && !grow((void **)&O.shapes, &O.cap, 16, MAX_SHAPES, sizeof(Shape))) { shape_free(s); return; }
    O.shapes[O.n++] = *s;
    memset(s, 0, sizeof *s);
}
static void shapes_clear(void) {
    for (int i = 0; i < O.n; i++) shape_free(&O.shapes[i]);
    O.n = 0;
}
static void pts_add(Shape *s, int x, int y) {
    if (s->n && s->pts[s->n - 1].x == x && s->pts[s->n - 1].y == y) return;
    if (s->n == s->cap && !grow((void **)&s->pts, &s->cap, 64, MAX_PTS, sizeof(POINT))) return;
    s->pts[s->n].x = x; s->pts[s->n].y = y; s->n++;
}
static void txt_add(Shape *s, WCHAR c) {
    if (s->tn + 1 >= s->tcap && !grow((void **)&s->txt, &s->tcap, 32, MAX_TXT, sizeof(WCHAR))) return;
    s->txt[s->tn++] = c;
}
static int effw(int type) {
    float v;
    switch (type) {
    case T_MARKER: v = (g_width * 4 + 8) * O.s; break;
    case T_TEXT:   v = (g_width * 3 + 11) * O.s; break;
    case T_BLUR:   v = (g_width * 2 + 6) * O.s; break;
    default:       v = g_width * O.s; break;
    }
    int r = (int)(v + 0.5f);
    return r < 1 ? 1 : r;
}

static void gp_arrow(void *g, DWORD col, float w, float head, float x1, float y1, float x2, float y2) {
    float dx = x2 - x1, dy = y2 - y1, len = __builtin_sqrtf(dx * dx + dy * dy);
    if (len < 1.f) return;
    if (head > len) head = len;
    float ux = dx / len, uy = dy / len, hw = head * 0.5f;
    float bx = x2 - ux * head, by = y2 - uy * head;
    void *pen;
    if (len > head * 0.6f && pGdipCreatePen1(col, w, 2, &pen) == 0) {
        pGdipSetPenLineCap197819(pen, 2, 0, 2);
        pGdipDrawLine(g, pen, x1, y1, x2 - ux * head * 0.6f, y2 - uy * head * 0.6f);
        pGdipDeletePen(pen);
    }
    GpPointF tri[3] = { { x2, y2 }, { bx - uy * hw, by + ux * hw }, { bx + uy * hw, by - ux * hw } };
    void *br;
    if (pGdipCreateSolidFill(col, &br) == 0) { pGdipFillPolygon(g, br, tri, 3, 0); pGdipDeleteBrush(br); }
}

static void render_vec(void *g, const Shape *s) {
    DWORD col = argb(s->color, s->type == T_MARKER ? 0x66 : 0xFF);
    float w = (float)s->width;
    void *pen = NULL, *br;
    RECT r = rnorm(s->r);
    if (s->type == T_ARROW) {
        gp_arrow(g, col, w, w * 3.f + 9.f * O.s, (float)s->r.left, (float)s->r.top, (float)s->r.right, (float)s->r.bottom);
        return;
    }
    if ((s->type == T_PEN || s->type == T_MARKER) && s->n == 1) {
        if (pGdipCreateSolidFill(col, &br) == 0) {
            pGdipFillEllipse(g, br, s->pts[0].x - w / 2, s->pts[0].y - w / 2, w, w);
            pGdipDeleteBrush(br);
        }
        return;
    }
    if (pGdipCreatePen1(col, w, 2, &pen) != 0) return;
    if (s->type != T_RECT) { pGdipSetPenLineCap197819(pen, 2, 2, 2); pGdipSetPenLineJoin(pen, 2); }
    switch (s->type) {
    case T_PEN: case T_MARKER: pGdipDrawLinesI(g, pen, s->pts, s->n); break;
    case T_LINE: pGdipDrawLineI(g, pen, s->r.left, s->r.top, s->r.right, s->r.bottom); break;
    case T_RECT: pGdipDrawRectangleI(g, pen, r.left, r.top, r.right - r.left, r.bottom - r.top); break;
    case T_ELLIPSE: pGdipDrawEllipseI(g, pen, r.left, r.top, r.right - r.left, r.bottom - r.top); break;
    }
    pGdipDeletePen(pen);
}

/* pixeliza a partir da imagem original: resultado idêntico em qualquer repintura parcial */
static void render_blur(Dib *t, const Shape *s, int ox, int oy, const RECT *clip) {
    RECT r = rnorm(s->r), scr = { 0, 0, O.base.w, O.base.h };
    if (!IntersectRect(&r, &r, &scr)) return;
    int bs = s->width < 2 ? 2 : s->width;
    for (int by = r.top; by < r.bottom; by += bs) {
        int ey = by + bs < r.bottom ? by + bs : r.bottom;
        if (ey - oy <= clip->top || by - oy >= clip->bottom) continue;
        for (int bx = r.left; bx < r.right; bx += bs) {
            int ex = bx + bs < r.right ? bx + bs : r.right;
            RECT tb = { bx - ox, by - oy, ex - ox, ey - oy }, d;
            if (!IntersectRect(&d, &tb, clip)) continue;
            unsigned sr = 0, sg = 0, sb = 0, cnt = 0;
            for (int y = by; y < ey; y++) {
                const DWORD *row = O.base.px + (SIZE_T)y * O.base.w;
                for (int x = bx; x < ex; x++) { DWORD p = row[x]; sb += p & 255; sg += (p >> 8) & 255; sr += (p >> 16) & 255; cnt++; }
            }
            DWORD avg = ((sr / cnt) << 16) | ((sg / cnt) << 8) | (sb / cnt);
            for (int y = d.top; y < d.bottom; y++) {
                DWORD *row = t->px + (SIZE_T)y * t->w;
                for (int x = d.left; x < d.right; x++) row[x] = avg;
            }
        }
    }
}

static void render_text(HDC d, const Shape *s, int ox, int oy, BOOL caret) {
    HFONT f = mkfont(s->width, FW_SEMIBOLD, L"Segoe UI", ANTIALIASED_QUALITY);
    HGDIOBJ of = SelectObject(d, f);
    int x = s->r.left - ox, y = s->r.top - oy;
    RECT rr = { x, y, x, y };
    SetBkMode(d, TRANSPARENT);
    SetTextColor(d, s->color);
    if (s->tn) {
        DrawTextW(d, s->txt, s->tn, &rr, DT_CALCRECT | DT_NOPREFIX);
        DrawTextW(d, s->txt, s->tn, &rr, DT_NOPREFIX | DT_NOCLIP);
    }
    if (caret) {
        TEXTMETRICW tm; SIZE sz = { 0, 0 };
        int ls = 0, lines = 0;
        GetTextMetricsW(d, &tm);
        for (int i = 0; i < s->tn; i++) if (s->txt[i] == L'\n') { ls = i + 1; lines++; }
        if (s->tn > ls) GetTextExtentPoint32W(d, s->txt + ls, s->tn - ls, &sz);
        int cx = x + sz.cx + 1, cy = y + lines * tm.tmHeight, cw = s->width / 12 < 1 ? 1 : s->width / 12;
        RECT c = { cx, cy, cx + cw, cy + tm.tmHeight };
        HBRUSH b = CreateSolidBrush(s->color);
        FillRect(d, &c, b);
        DeleteObject(b);
        RECT box = rr;
        if (box.right < c.right) box.right = c.right;
        if (box.bottom < c.bottom) box.bottom = c.bottom;
        if (box.right - box.left < tm.tmAveCharWidth) box.right = box.left + tm.tmAveCharWidth;
        InflateRect(&box, S(4), S(3));
        HPEN p = CreatePen(PS_DOT, 1, RGB(160, 160, 160));
        HGDIOBJ op = SelectObject(d, p), ob = SelectObject(d, GetStockObject(NULL_BRUSH));
        SetBkMode(d, OPAQUE); SetBkColor(d, RGB(255, 255, 255));
        Rectangle(d, box.left, box.top, box.right, box.bottom);
        SetBkMode(d, TRANSPARENT);
        SelectObject(d, op); SelectObject(d, ob); DeleteObject(p);
    }
    SelectObject(d, of);
    DeleteObject(f);
}

/* desenha todas as anotações em t. ox/oy: deslocamento de coordenadas; clip em coordenadas de t */
static void render_shapes(Dib *t, int ox, int oy, RECT clip, const Shape *extra, BOOL caret) {
    RECT sc = O.sel;
    OffsetRect(&sc, -ox, -oy);
    if (!IntersectRect(&clip, &clip, &sc)) return;
    int total = O.n + (extra ? 1 : 0);
    if (!total) return;
    GdiFlush();
    for (int i = 0; i < total; i++) {
        const Shape *s = i < O.n ? &O.shapes[i] : extra;
        if (s->type == T_BLUR) render_blur(t, s, ox, oy, &clip);
    }
    void *g;
    if (gp_load() && pGdipCreateFromHDC(t->dc, &g) == 0) {
        pGdipSetSmoothingMode(g, 4);
        pGdipSetClipRectI(g, clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top, 0);
        pGdipTranslateWorldTransform(g, (float)-ox, (float)-oy, 0);
        for (int i = 0; i < total; i++) {
            const Shape *s = i < O.n ? &O.shapes[i] : extra;
            if (s->type != T_BLUR && s->type != T_TEXT) render_vec(g, s);
        }
        pGdipDeleteGraphics(g);
    }
    int sv = SaveDC(t->dc);
    IntersectClipRect(t->dc, clip.left, clip.top, clip.right, clip.bottom);
    for (int i = 0; i < total; i++) {
        const Shape *s = i < O.n ? &O.shapes[i] : extra;
        if (s->type == T_TEXT) render_text(t->dc, s, ox, oy, caret && s == extra);
    }
    RestoreDC(t->dc, sv);
}

/* ------------------------------------------------------------------ layout da interface */
static BOOL is_vtool(int id) { for (int i = 0; i < NV; i++) if (TOOLS_V[i] == id) return TRUE; return FALSE; }
static BOOL btn_rect(int id, RECT *r) {
    int bs = S(BTN), pad = S(PAD);
    for (int i = 0; i < NV; i++) if (TOOLS_V[i] == id) {
        SetRect(r, O.tbV.left + pad, O.tbV.top + pad + i * bs, O.tbV.left + pad + bs, O.tbV.top + pad + (i + 1) * bs);
        return TRUE;
    }
    for (int i = 0; i < NH; i++) if (ACTS_H[i] == id) {
        SetRect(r, O.tbH.left + pad + i * bs, O.tbH.top + pad, O.tbH.left + pad + (i + 1) * bs, O.tbH.top + pad + bs);
        return TRUE;
    }
    SetRectEmpty(r);
    return FALSE;
}
/* ------------------------------------------------------------------ snap (ímã nas bordas)
 * Sem estruturas pesadas: os alvos são (1) os retângulos das janelas, coletados uma vez ao abrir
 * (poucas centenas de bytes) e (2) bordas de contraste lidas sob demanda direto do bitmap já
 * capturado, só numa faixa estreita ao redor do mouse. Em repouso não custa nada. */
/* monitores: a área virtual tem "buracos" sem tela (saem pretos); a seleção fica presa a um monitor */
static BOOL CALLBACK enum_mon(HMONITOR m, HDC dc, LPRECT r, LPARAM lp) {
    (void)m; (void)dc; (void)lp;
    if (O.nmon < 8) { O.mon[O.nmon] = *r; OffsetRect(&O.mon[O.nmon], -O.vx, -O.vy); O.nmon++; }
    return TRUE;
}
static void monitors_collect(void) {
    O.nmon = 0;
    EnumDisplayMonitors(NULL, NULL, enum_mon, 0);
    if (!O.nmon) { SetRect(&O.mon[0], 0, 0, O.base.w, O.base.h); O.nmon = 1; }
}
static RECT mon_of(POINT p) {
    int best = 0, bd = 0x7FFFFFFF;
    for (int i = 0; i < O.nmon; i++) {
        const RECT *r = &O.mon[i];
        int dx = p.x < r->left ? r->left - p.x : p.x >= r->right ? p.x - r->right + 1 : 0;
        int dy = p.y < r->top ? r->top - p.y : p.y >= r->bottom ? p.y - r->bottom + 1 : 0;
        if (dx + dy < bd) { bd = dx + dy; best = i; }
    }
    return O.mon[best];
}

#define MAXWIN 96
#define EDGE_T 24

static BOOL snap_on(void) { return g_snap && GetKeyState(VK_CONTROL) >= 0; }

typedef int (WINAPI *PFN_DwmGet)(HWND, DWORD, void *, DWORD);
static PFN_DwmGet s_dwm;

static BOOL CALLBACK enum_win(HWND w, LPARAM lp) {
    (void)lp;
    if (O.nwin >= MAXWIN) return FALSE;
    if (!IsWindowVisible(w) || IsIconic(w)) return TRUE;
    LONG ex = GetWindowLongW(w, GWL_EXSTYLE);
    if (ex & WS_EX_TRANSPARENT) return TRUE; /* camadas "atravessáveis" (overlays de jogo etc.) */
    if (ex & WS_EX_LAYERED) {
        BYTE a; DWORD fl;
        if (GetLayeredWindowAttributes(w, NULL, &a, &fl) && (fl & LWA_ALPHA) && a < 16) return TRUE;
    }
    WCHAR cls[24];
    GetClassNameW(w, cls, 24);
    if (!lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW")) return TRUE; /* área de trabalho */
    DWORD cloaked = 0;
    if (s_dwm && s_dwm(w, 14 /* DWMWA_CLOAKED */, &cloaked, 4) == 0 && cloaked) return TRUE;
    RECT r;
    if (!s_dwm || s_dwm(w, 9 /* DWMWA_EXTENDED_FRAME_BOUNDS */, &r, sizeof r) != 0) {
        if (!GetWindowRect(w, &r)) return TRUE;
    }
    OffsetRect(&r, -O.vx, -O.vy);
    RECT scr = { 0, 0, O.base.w, O.base.h };
    if (!IntersectRect(&r, &r, &scr) || r.right - r.left < 8 || r.bottom - r.top < 8) return TRUE;
    O.win[O.nwin++] = r;
    return TRUE;
}
static void windows_collect(void) {
    O.win = (RECT *)xalloc(MAXWIN * sizeof(RECT));
    if (!O.win) return;
    HMODULE dm = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    s_dwm = dm ? (PFN_DwmGet)(void *)GetProcAddress(dm, "DwmGetWindowAttribute") : NULL;
    EnumWindows(enum_win, 0); /* já vem da frente para trás */
    s_dwm = NULL;
    if (dm) FreeLibrary(dm);
}

static int px_diff(DWORD a, DWORD b) {
    return absi((int)((a >> 16) & 255) - (int)((b >> 16) & 255)) +
           absi((int)((a >> 8) & 255) - (int)((b >> 8) & 255)) +
           absi((int)(a & 255) - (int)(b & 255));
}
/* maior sequência contínua de linhas (ya..yb) com contraste entre as colunas x-1 e x */
static int run_vert(int x, int ya, int yb) {
    int W = O.base.w, best = 0, cur = 0;
    ya = clampi(ya, 0, O.base.h); yb = clampi(yb, 0, O.base.h);
    for (int y = ya; y < yb; y++) {
        const DWORD *r = O.base.px + (SIZE_T)y * W;
        if (px_diff(r[x - 1], r[x]) > EDGE_T) { if (++cur > best) best = cur; } else cur = 0;
    }
    return best;
}
/* o mesmo para colunas xa..xb com contraste entre as linhas y-1 e y */
static int run_horz(int y, int xa, int xb) {
    int W = O.base.w, best = 0, cur = 0;
    xa = clampi(xa, 0, W); xb = clampi(xb, 0, W);
    const DWORD *a = O.base.px + (SIZE_T)(y - 1) * W, *b = O.base.px + (SIZE_T)y * W;
    for (int x = xa; x < xb; x++) {
        if (px_diff(a[x], b[x]) > EDGE_T) { if (++cur > best) best = cur; } else cur = 0;
    }
    return best;
}
/* v: posição da borda (x se vert, senão y); cross: posição do mouse no outro eixo.
 * Devolve TRUE e a borda mais próxima (até 8 px) entre as janelas e as bordas de contraste. */
static BOOL snap_edge(BOOL vert, int v, int cross, int *out) {
    int R = S(8), span = S(48), minrun = S(20), best = R + 1, res = v;
    int lim = vert ? O.base.w : O.base.h;
    for (int i = 0; i < O.nwin; i++) {
        const RECT *w = &O.win[i];
        int a = vert ? w->top : w->left, b = vert ? w->bottom : w->right;
        if (cross < a - R || cross > b + R) continue;
        int e0 = vert ? w->left : w->top, e1 = vert ? w->right : w->bottom, d;
        if ((d = absi(e0 - v)) < best) { best = d; res = e0; }
        if ((d = absi(e1 - v)) < best) { best = d; res = e1; }
    }
    for (int c = v - R; c <= v + R; c++) {
        int d = absi(c - v);
        if (d >= best || c < 1 || c >= lim) continue;
        int n = vert ? run_vert(c, cross - span, cross + span) : run_horz(c, cross - span, cross + span);
        if (n >= minrun) { best = d; res = c; }
    }
    if (best > R) return FALSE;
    *out = res;
    return TRUE;
}
/* mover a seleção inteira: gruda a borda (inicial ou final) que estiver mais perto de um alvo */
static void snap_move(BOOL vert, int pos, int len, int cross, int *delta, int *guide) {
    int o, d0 = 0, d1 = 0, best = 0x7FFFFFFF;
    *delta = 0; *guide = -1;
    if (snap_edge(vert, pos, cross, &o)) { d0 = o - pos; best = absi(d0); *delta = d0; *guide = o; }
    if (snap_edge(vert, pos + len, cross, &o)) {
        d1 = o - (pos + len);
        if (absi(d1) < best) { *delta = d1; *guide = o; }
    }
}
/* ajuste fino ao conteúdo (texto, ícones, objetos pequenos): procura, perto da borda, onde o
 * "conteúdo" (qualquer coisa diferente da cor de fundo bg) começa/termina na faixa a..b do outro
 * eixo, e grudar deixando uma folga mínima de fundo em volta. */
#define INK_T 30
static BOOL ink_line(BOOL vert, int c, int a, int b, DWORD bg) {
    const DWORD *px = O.base.px;
    int W = O.base.w;
    for (int t = a; t < b; t++) {
        DWORD p = vert ? px[(SIZE_T)t * W + c] : px[(SIZE_T)c * W + t];
        if (px_diff(p, bg) > INK_T) return TRUE;
    }
    return FALSE;
}
static BOOL snap_fit(BOOL vert, int v, int a, int b, BOOL isMax, DWORD bg, int *out) {
    int R = clampi(S(16), 8, 60), pad = S(3), lim = vert ? O.base.w : O.base.h, olim = vert ? O.base.h : O.base.w;
    unsigned char ink[2 * 60 + 3];
    a = clampi(a, 0, olim); b = clampi(b, 0, olim);
    if (b - a > 600) b = a + 600;
    if (b - a < S(6)) return FALSE;
    for (int i = 0; i < 2 * R + 3; i++) {
        int c = v - R - 1 + i;
        ink[i] = (c >= 0 && c < lim) ? ink_line(vert, c, a, b, bg) : 0;
    }
    int best = R + 1, res = v;
    for (int c = v - R; c <= v + R; c++) {
        int i = c - (v - R - 1), cand;
        if (!ink[i]) continue;
        if (isMax) { if (ink[i + 1]) continue; cand = c + 1 + pad; }
        else       { if (ink[i - 1]) continue; cand = c - pad; }
        cand = clampi(cand, 0, lim);
        int d = absi(cand - v);
        if (d < best) { best = d; res = cand; }
    }
    if (best > R) return FALSE;
    *out = res;
    return TRUE;
}
static DWORD bg_at(int x, int y) {
    return O.base.px[(SIZE_T)clampi(y, 0, O.base.h - 1) * O.base.w + clampi(x, 0, O.base.w - 1)];
}
/* seleção nova entre o ponto do clique (a) e o mouse (b): ímã exato nos dois cantos e depois ajuste
 * fino ao conteúdo nas bordas que não grudaram em nada */
static RECT snap_select(POINT a, POINT b) {
    int o, ax = a.x, ay = a.y, bx = b.x, by = b.y;
    BOOL sax = FALSE, say = FALSE, sbx = FALSE, sby = FALSE;
    O.gx = O.gy = -1;
    if (snap_edge(TRUE, ax, ay, &o)) { a.x = o; sax = TRUE; }
    if (snap_edge(FALSE, ay, ax, &o)) { a.y = o; say = TRUE; }
    if (snap_edge(TRUE, bx, by, &o)) { b.x = o; sbx = TRUE; }
    if (snap_edge(FALSE, by, bx, &o)) { b.y = o; sby = TRUE; }
    DWORD bg = bg_at(a.x, a.y);
    RECT r = { a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y };
    BOOL sl = a.x < b.x ? sax : sbx, sr = a.x < b.x ? sbx : sax;
    BOOL st = a.y < b.y ? say : sby, sb = a.y < b.y ? sby : say;
    if (!sl && snap_fit(TRUE, r.left, r.top, r.bottom, FALSE, bg, &o) && o < r.right) { r.left = o; sl = TRUE; }
    if (!sr && snap_fit(TRUE, r.right, r.top, r.bottom, TRUE, bg, &o) && o > r.left) { r.right = o; sr = TRUE; }
    if (!st && snap_fit(FALSE, r.top, r.left, r.right, FALSE, bg, &o) && o < r.bottom) { r.top = o; st = TRUE; }
    if (!sb && snap_fit(FALSE, r.bottom, r.left, r.right, TRUE, bg, &o) && o > r.top) { r.bottom = o; sb = TRUE; }
    /* guia magenta na borda que o mouse está arrastando */
    if (b.x >= a.x ? sr : sl) O.gx = b.x >= a.x ? r.right : r.left;
    if (b.y >= a.y ? sb : st) O.gy = b.y >= a.y ? r.bottom : r.top;
    return r;
}
/* redimensionar: mesmo princípio, só nas bordas que estão sendo arrastadas */
static void snap_resize(RECT *r, int i, POINT p) {
    int o;
    BOOL ml = i == 0 || i == 6 || i == 7, mr = i == 2 || i == 3 || i == 4;
    BOOL mt = i == 0 || i == 1 || i == 2, mb = i == 4 || i == 5 || i == 6;
    DWORD bg = bg_at(ml ? r->right - 1 : r->left, mt ? r->bottom - 1 : r->top);
    RECT n = rnorm(*r);
    O.gx = O.gy = -1;
    if (ml) { if (snap_edge(TRUE, r->left, p.y, &o) || snap_fit(TRUE, r->left, n.top, n.bottom, FALSE, bg, &o)) { r->left = o; O.gx = o; } }
    if (mr) { if (snap_edge(TRUE, r->right, p.y, &o) || snap_fit(TRUE, r->right, n.top, n.bottom, TRUE, bg, &o)) { r->right = o; O.gx = o; } }
    n = rnorm(*r);
    if (mt) { if (snap_edge(FALSE, r->top, p.x, &o) || snap_fit(FALSE, r->top, n.left, n.right, FALSE, bg, &o)) { r->top = o; O.gy = o; } }
    if (mb) { if (snap_edge(FALSE, r->bottom, p.x, &o) || snap_fit(FALSE, r->bottom, n.left, n.right, TRUE, bg, &o)) { r->bottom = o; O.gy = o; } }
}
static void guide_rects(RECT *gv, RECT *gh) {
    int e = S(40);
    RECT s = O.sel;
    SetRectEmpty(gv); SetRectEmpty(gh);
    if (O.gx >= 0) SetRect(gv, O.gx, clampi(s.top - e, 0, O.base.h), O.gx + 1, clampi(s.bottom + e, 0, O.base.h));
    if (O.gy >= 0) SetRect(gh, clampi(s.left - e, 0, O.base.w), O.gy, clampi(s.right + e, 0, O.base.w), O.gy + 1);
}

static const WCHAR *tip_for(int id) {
    switch (id) {
    case T_PEN: return L"Caneta (P)";
    case T_LINE: return L"Linha (L)";
    case T_ARROW: return L"Seta (A)";
    case T_RECT: return L"Retângulo (R)";
    case T_ELLIPSE: return L"Círculo (C)";
    case T_MARKER: return L"Marcador (M)";
    case T_TEXT: return L"Texto (T)";
    case T_BLUR: return L"Borrar (B)";
    case B_UNDO: return L"Desfazer (Ctrl+Z)";
    case B_FULL: return L"Tela inteira (Ctrl+A)";
    case B_QSAVE: return L"Salvar direto na pasta (Ctrl+Shift+S)";
    case B_SAVE: return L"Salvar como... (Ctrl+S)";
    case B_COPY: return L"Copiar (Ctrl+C ou Enter)";
    case B_CLOSE: return L"Fechar (Esc)";
    }
    return L"";
}
static void handle_rect(int i, RECT *r) {
    static const int HX[8] = { 0, 1, 2, 2, 2, 1, 0, 0 }, HY[8] = { 0, 0, 0, 1, 2, 2, 2, 1 };
    int cx[3] = { O.sel.left, (O.sel.left + O.sel.right) / 2, O.sel.right };
    int cy[3] = { O.sel.top, (O.sel.top + O.sel.bottom) / 2, O.sel.bottom };
    int h = S(GRIP) / 2;
    SetRect(r, cx[HX[i]] - h, cy[HY[i]] - h, cx[HX[i]] + h + 1, cy[HY[i]] + h + 1);
}

static void layout(void) {
    SetRectEmpty(&O.tbV); SetRectEmpty(&O.tbH); SetRectEmpty(&O.pal); SetRectEmpty(&O.lbl); SetRectEmpty(&O.tip);
    RECT s = O.sel;
    if (IsRectEmpty(&s) || !(O.hasSel || O.mode == M_SELECTING)) return;
    int W = O.base.w, H = O.base.h, bs = S(BTN), pad = S(PAD), gap = S(GAP);
    HDC d = O.back.dc;
    HGDIOBJ of = SelectObject(d, O.uiFont);
    SIZE z;

    wsprintfW(O.lblText, L"%d × %d", s.right - s.left, s.bottom - s.top);
    GetTextExtentPoint32W(d, O.lblText, lstrlenW(O.lblText), &z);
    int lw = z.cx + S(12), lh = z.cy + S(6), lx = s.left, ly = s.top - lh - S(4);
    if (ly < 0) { ly = s.top + S(4); lx = s.left + S(4); }
    SetRect(&O.lbl, lx, ly, lx + lw, ly + lh);

    if (O.hasSel) {
        int vw = bs + 2 * pad, vh = NV * bs + 2 * pad;
        int x = s.right + gap;
        if (x + vw > W) { x = s.left - gap - vw; if (x < 0) x = s.right - vw - gap; }
        int y = s.bottom - vh;
        if (y + vh > H) y = H - vh;
        if (y < 0) y = 0;
        SetRect(&O.tbV, x, y, x + vw, y + vh);

        int hw = NH * bs + 2 * pad, hh = bs + 2 * pad;
        int ax = s.right - hw;
        if (ax + hw > W) ax = W - hw;
        if (ax < 0) ax = 0;
        int ay = s.bottom + gap;
        if (ay + hh > H) { ay = s.top - gap - hh; if (ay < 0) ay = s.bottom - hh - gap; }
        SetRect(&O.tbH, ax, ay, ax + hw, ay + hh);

        if (O.showPalette) {
            RECT cb; btn_rect(B_COLOR, &cb);
            int sw = S(22), sg = S(4), pp = S(6), pw = 6 * sw + 5 * sg + 2 * pp, ph = 2 * sw + sg + 2 * pp;
            int px = O.tbV.left - gap - pw;
            if (px < 0) px = O.tbV.right + gap;
            int py = cb.top;
            if (py + ph > H) py = H - ph;
            if (py < 0) py = 0;
            SetRect(&O.pal, px, py, px + pw, py + ph);
        }
        if (O.hover > 0 && O.mode == M_IDLE && !O.showPalette) {
            RECT br; btn_rect(O.hover, &br);
            if (O.hover == B_COLOR) wsprintfW(O.tipText, L"Cor  •  espessura %d (role o mouse)", g_width);
            else lstrcpynW(O.tipText, tip_for(O.hover), 96);
            GetTextExtentPoint32W(d, O.tipText, lstrlenW(O.tipText), &z);
            int tw = z.cx + S(14), th = z.cy + S(8), tx, ty;
            if (is_vtool(O.hover)) {
                tx = O.tbV.left - gap - tw; if (tx < 0) tx = O.tbV.right + gap;
                ty = br.top + (bs - th) / 2;
            } else {
                tx = clampi(br.left + bs / 2 - tw / 2, 0, W - tw);
                ty = O.tbH.top - gap - th; if (ty < 0) ty = O.tbH.bottom + gap;
            }
            SetRect(&O.tip, tx, ty, tx + tw, ty + th);
        }
    }
    SelectObject(d, of);
}

static void ui_bounds(RECT *b) {
    SetRectEmpty(b);
    if (!IsRectEmpty(&O.sel) && (O.hasSel || O.mode == M_SELECTING)) {
        RECT s = O.sel;
        InflateRect(&s, S(GRIP) + 2, S(GRIP) + 2);
        UnionRect(b, b, &s);
    }
    UnionRect(b, b, &O.lbl); UnionRect(b, b, &O.tip);
    /* barras e paleta têm sombra desenhada S(1) à direita e S(2) abaixo: entra na área de repintura,
     * senão os restos da sombra ficam na tela como linhas pretas ao mover a seleção */
    const RECT *with_shadow[3] = { &O.tbV, &O.tbH, &O.pal };
    for (int i = 0; i < 3; i++) {
        RECT sh = *with_shadow[i];
        if (IsRectEmpty(&sh)) continue;
        sh.right += S(1) + 1; sh.bottom += S(2) + 1;
        UnionRect(b, b, &sh);
    }
    RECT gv, gh;
    guide_rects(&gv, &gh);
    UnionRect(b, b, &gv); UnionRect(b, b, &gh);
}

static void redraw(void) {
    RECT nb, u;
    layout();
    ui_bounds(&nb);
    UnionRect(&u, &O.prevBounds, &nb);
    O.prevBounds = nb;
    if (O.hwnd && !IsRectEmpty(&u)) InvalidateRect(O.hwnd, &u, FALSE);
}

/* ------------------------------------------------------------------ pintura */
static void fill(HDC d, const RECT *r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(d, r, b);
    DeleteObject(b);
}
static void frame(HDC d, const RECT *r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FrameRect(d, r, b);
    DeleteObject(b);
}
static void draw_label(HDC d, const RECT *r, const WCHAR *t) {
    RECT rr = *r;
    fill(d, r, RGB(32, 32, 32));
    SelectObject(d, O.uiFont);
    SetTextColor(d, RGB(255, 255, 255));
    DrawTextW(d, t, -1, &rr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}
static WCHAR glyph_for(int id) {
    switch (id) {
    case T_PEN: return 0xE70F;    /* Edit */
    case T_MARKER: return 0xE7E6; /* Highlight */
    case T_TEXT: return 0xE8D2;   /* Font */
    case B_UNDO: return 0xE7A7;   /* Undo */
    case B_FULL: return 0xE740;   /* FullScreen */
    case B_QSAVE: return 0xED25;  /* OpenFolderHorizontal */
    case B_SAVE: return 0xE74E;   /* Save */
    case B_COPY: return 0xE8C8;   /* Copy */
    case B_CLOSE: return 0xE711;  /* Cancel */
    }
    return 0;
}
static int btn_state(int id) {
    if (id == O.tool || (id == B_COLOR && O.showPalette)) return 2;
    if (id == O.hover) return 1;
    return 0;
}
static void draw_vec_icon(void *g, const RECT *r, int id, DWORD col) {
    int in = (r->right - r->left) * 30 / 100;
    RECT b = { r->left + in, r->top + in, r->right - in, r->bottom - in };
    int bw = b.right - b.left, bh = b.bottom - b.top;
    float pw = 1.7f * O.s;
    void *pen, *br;
    switch (id) {
    case T_LINE: case T_RECT: case T_ELLIPSE:
        if (pGdipCreatePen1(col, pw, 2, &pen) != 0) return;
        pGdipSetPenLineCap197819(pen, 2, 2, 2);
        if (id == T_LINE) pGdipDrawLineI(g, pen, b.left, b.bottom, b.right, b.top);
        else if (id == T_RECT) pGdipDrawRectangleI(g, pen, b.left, b.top + bh / 8, bw, bh - bh / 4);
        else pGdipDrawEllipseI(g, pen, b.left, b.top, bw, bh);
        pGdipDeletePen(pen);
        break;
    case T_ARROW:
        gp_arrow(g, col, pw, bw * 0.55f, (float)b.left, (float)b.bottom, (float)b.right, (float)b.top);
        break;
    case T_BLUR: {
        int c = bw / 3;
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
            if (pGdipCreateSolidFill((col & 0xFFFFFF) | (((i + j) & 1) ? 0x50000000u : 0xFF000000u), &br) != 0) continue;
            pGdipFillRectangleI(g, br, b.left + i * c, b.top + j * c, c, c);
            pGdipDeleteBrush(br);
        }
        break;
    }
    case B_COLOR: {
        int bs = r->right - r->left;
        float dia = (float)clampi((int)((5 + g_width * 1.6f) * O.s), S(6), bs - S(10));
        float cx = (r->left + r->right) / 2.f, cy = (r->top + r->bottom) / 2.f;
        if (pGdipCreateSolidFill(argb(g_color, 255), &br) == 0) {
            pGdipFillEllipse(g, br, cx - dia / 2, cy - dia / 2, dia, dia);
            pGdipDeleteBrush(br);
        }
        if (pGdipCreatePen1(0x60000000, 1.f, 2, &pen) == 0) {
            pGdipDrawEllipseI(g, pen, (int)(cx - dia / 2), (int)(cy - dia / 2), (int)dia, (int)dia);
            pGdipDeletePen(pen);
        }
        break;
    }
    }
}
static void draw_toolbars(HDC d, const RECT *clip) {
    const RECT *bars[2] = { &O.tbV, &O.tbH };
    for (int k = 0; k < 2; k++) {
        RECT sh = *bars[k];
        OffsetRect(&sh, S(1), S(2));
        fill(d, &sh, RGB(0, 0, 0));
        fill(d, bars[k], RGB(250, 250, 250));
        frame(d, bars[k], RGB(200, 200, 200));
    }
    SelectObject(d, O.iconFont);
    for (int k = 0; k < NV + NH; k++) {
        int id = k < NV ? TOOLS_V[k] : ACTS_H[k - NV];
        RECT r; btn_rect(id, &r);
        int st = btn_state(id);
        if (st == 2) fill(d, &r, ACCENT);
        else if (st == 1) fill(d, &r, RGB(225, 228, 233));
        WCHAR gch = glyph_for(id);
        if (gch) {
            SetTextColor(d, st == 2 ? RGB(255, 255, 255) : (id == B_CLOSE ? RGB(200, 40, 40) : RGB(45, 45, 45)));
            DrawTextW(d, &gch, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }
    void *g;
    if (!gp_load()) return; /* GDI+ só entra na memória quando a primeira barra aparece */
    SetViewportOrgEx(d, 0, 0, NULL); /* o GDI+ recebe o deslocamento da faixa pela transformação, não pelo DC */
    if (pGdipCreateFromHDC(d, &g) == 0) {
        pGdipSetSmoothingMode(g, 4);
        pGdipTranslateWorldTransform(g, 0.f, (float)-clip->top, 0);
        pGdipSetClipRectI(g, clip->left, clip->top, clip->right - clip->left, clip->bottom - clip->top, 0);
        for (int k = 0; k < NV; k++) {
            int id = TOOLS_V[k];
            if (glyph_for(id)) continue;
            RECT r; btn_rect(id, &r);
            draw_vec_icon(g, &r, id, btn_state(id) == 2 && id != B_COLOR ? 0xFFFFFFFF : 0xFF2D2D2D);
        }
        pGdipDeleteGraphics(g);
    }
    SetViewportOrgEx(d, 0, -clip->top, NULL);
}
static void draw_palette(HDC d) {
    int sw = S(22), sg = S(4), pp = S(6);
    RECT sh = O.pal;
    OffsetRect(&sh, S(1), S(2));
    fill(d, &sh, RGB(0, 0, 0));
    fill(d, &O.pal, RGB(250, 250, 250));
    frame(d, &O.pal, RGB(200, 200, 200));
    for (int i = 0; i < 12; i++) {
        RECT r;
        int cx = O.pal.left + pp + (i % 6) * (sw + sg), cy = O.pal.top + pp + (i / 6) * (sw + sg);
        SetRect(&r, cx, cy, cx + sw, cy + sw);
        fill(d, &r, PALETTE[i]);
        frame(d, &r, RGB(170, 170, 170));
        if (PALETTE[i] == g_color) {
            InflateRect(&r, S(2), S(2));
            frame(d, &r, ACCENT);
            InflateRect(&r, -1, -1);
            frame(d, &r, ACCENT);
        }
    }
}
static int hit_palette(POINT p) {
    int sw = S(22), sg = S(4), pp = S(6);
    if (!O.showPalette || !PtInRect(&O.pal, p)) return -1;
    for (int i = 0; i < 12; i++) {
        RECT r;
        int cx = O.pal.left + pp + (i % 6) * (sw + sg), cy = O.pal.top + pp + (i / 6) * (sw + sg);
        SetRect(&r, cx - sg / 2, cy - sg / 2, cx + sw + sg / 2, cy + sw + sg / 2);
        if (PtInRect(&r, p)) return i;
    }
    return -1;
}

static void draw_ui(const RECT *c) {
    HDC d = O.back.dc;
    int sv = SaveDC(d);
    SetViewportOrgEx(d, 0, -c->top, NULL); /* a faixa começa na linha c->top da tela */
    IntersectClipRect(d, c->left, c->top, c->right, c->bottom);
    SetBkMode(d, TRANSPARENT);
    if (!IsRectEmpty(&O.sel)) {
        RECT b = O.sel;
        InflateRect(&b, 1, 1);
        frame(d, &b, ACCENT);
        if (O.hasSel) {
            for (int i = 0; i < 8; i++) {
                RECT h; handle_rect(i, &h);
                fill(d, &h, RGB(255, 255, 255));
                frame(d, &h, ACCENT);
            }
        }
    }
    {
        RECT gv, gh;
        guide_rects(&gv, &gh);
        if (!IsRectEmpty(&gv)) fill(d, &gv, RGB(255, 0, 200));
        if (!IsRectEmpty(&gh)) fill(d, &gh, RGB(255, 0, 200));
    }
    if (!IsRectEmpty(&O.lbl)) draw_label(d, &O.lbl, O.lblText);
    if (O.hasSel) {
        draw_toolbars(d, c);
        if (O.showPalette) draw_palette(d);
        if (!IsRectEmpty(&O.tip)) draw_label(d, &O.tip, O.tipText);
    }
    RestoreDC(d, sv);
}

/* escurece 2 pixels por vez: (v >> 1) & 0x7F7F7F por canal; o alfa vira 0 */
typedef unsigned long long __attribute__((may_alias, aligned(4))) u64a;
static void darken_row(DWORD *t, const DWORD *s, int n) {
    int i = 0;
    for (; i + 1 < n; i += 2) *(u64a *)(t + i) = (*(const u64a *)(s + i) >> 1) & 0x7F7F7F7F7F7F7F7FULL;
    if (i < n) t[i] = (s[i] >> 1) & 0x7F7F7F;
}

/* Pinta em O.back a faixa c (no máximo BANDH linhas; coordenadas virtuais). O.back só guarda essa
 * faixa: o resto da tela nunca vira um segundo bitmap inteiro na memória. */
static void compose(RECT c) {
    HDC d = O.back.dc;
    int W = O.base.w, bw = c.right - c.left;
    GdiFlush();
    for (int y = c.top; y < c.bottom; y++)
        darken_row(O.back.px + (SIZE_T)(y - c.top) * W + c.left, O.base.px + (SIZE_T)y * W + c.left, bw);
    if (IsRectEmpty(&O.sel) || !(O.hasSel || O.mode == M_SELECTING)) return;
    RECT si;
    if (IntersectRect(&si, &O.sel, &c)) {
        BitBlt(d, si.left, si.top - c.top, si.right - si.left, si.bottom - si.top, O.base.dc, si.left, si.top, SRCCOPY);
        const Shape *extra = (O.mode == M_DRAWING || O.editing) ? &O.cur : NULL;
        OffsetRect(&si, 0, -c.top); /* em coordenadas da faixa; oy = c.top devolve às virtuais */
        render_shapes(&O.back, 0, c.top, si, extra, O.editing);
    }
    draw_ui(&c);
}

/* pinta a área r da janela, faixa por faixa e só sobre os monitores reais (os "buracos" da área virtual
 * não existem na tela e nunca são tocados) */
static void paint_rect(HDC dc, const RECT *pr) {
    for (int i = 0; i < O.nmon; i++) {
        RECT r;
        if (!IntersectRect(&r, pr, &O.mon[i])) continue;
        for (int y = r.top; y < r.bottom; y += BANDH) {
            RECT b = { r.left, y, r.right, y + BANDH < r.bottom ? y + BANDH : r.bottom };
            compose(b);
            GdiFlush();
            BitBlt(dc, b.left, b.top, b.right - b.left, b.bottom - b.top, O.back.dc, b.left, 0, SRCCOPY);
        }
    }
}

/* ------------------------------------------------------------------ captura */
static void overlay_free(void) {
    if (O.editing || O.mode == M_DRAWING) shape_free(&O.cur);
    shapes_clear();
    xfree(O.shapes);
    xfree(O.win);
    dib_free(&O.base); dib_free(&O.back);
    if (O.uiFont) DeleteObject(O.uiFont);
    if (O.iconFont) DeleteObject(O.iconFont);
    memset(&O, 0, sizeof O);
    gp_unload();
}

static BOOL overlay_buffers(void) {
    overlay_free();
    O.vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    O.vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int W = GetSystemMetrics(SM_CXVIRTUALSCREEN), H = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (W <= 0 || H <= 0) return FALSE;
    if (!dib_create(&O.base, W, H)) return FALSE;
    O.gx = O.gy = -1;
    monitors_collect();
    HDC sdc = GetDC(NULL);
    /* copia só os monitores reais: as páginas dos "buracos" nunca são escritas, então não ocupam RAM */
    for (int i = 0; i < O.nmon; i++) {
        const RECT *m = &O.mon[i];
        BitBlt(O.base.dc, m->left, m->top, m->right - m->left, m->bottom - m->top, sdc, m->left + O.vx, m->top + O.vy, SRCCOPY);
    }
    O.s = GetDeviceCaps(sdc, LOGPIXELSY) / 96.f;
    ReleaseDC(NULL, sdc);
    if (g_snap) windows_collect();
    if (!dib_create(&O.back, W, BANDH)) { overlay_free(); return FALSE; }
    GdiFlush();
    O.uiFont = mkfont(S(13), FW_NORMAL, L"Segoe UI", CLEARTYPE_QUALITY);
    O.iconFont = mkfont(S(16), FW_NORMAL, L"Segoe MDL2 Assets", CLEARTYPE_QUALITY);
    O.hover = -1;
    return TRUE;
}

static void overlay_open(void) {
    if (O.hwnd) { SetForegroundWindow(O.hwnd); return; }
    if (!overlay_buffers()) {
        MessageBoxW(NULL, L"Não foi possível capturar a tela.", L"Captura", MB_ICONERROR | MB_TOPMOST);
        trim();
        return;
    }
    O.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, OVL_CLASS, L"Captura", WS_POPUP,
                             O.vx, O.vy, O.base.w, O.base.h, NULL, NULL, g_inst, NULL);
    if (!O.hwnd) { overlay_free(); trim(); return; }
    ShowWindow(O.hwnd, SW_SHOW);
    UpdateWindow(O.hwnd);
    SetForegroundWindow(O.hwnd);
    SetFocus(O.hwnd);
}

static void overlay_close(void) {
    if (O.hwnd) DestroyWindow(O.hwnd); /* WM_DESTROY libera tudo */
}

static void text_commit(void) {
    if (!O.editing) return;
    O.editing = 0;
    if (O.cur.tn > 0) shapes_push(&O.cur); else shape_free(&O.cur);
    redraw();
}

static BOOL export_sel(Dib *d) {
    text_commit();
    RECT s = O.sel;
    int w = s.right - s.left, h = s.bottom - s.top;
    if (w <= 0 || h <= 0 || !dib_create(d, w, h)) return FALSE;
    BitBlt(d->dc, 0, 0, w, h, O.base.dc, s.left, s.top, SRCCOPY);
    RECT c = { 0, 0, w, h };
    render_shapes(d, s.left, s.top, c, NULL, FALSE);
    GdiFlush();
    SIZE_T n = (SIZE_T)w * h;
    for (SIZE_T i = 0; i < n; i++) d->px[i] |= 0xFF000000;
    return TRUE;
}

static void do_copy(void) {
    Dib d;
    if (!export_sel(&d)) return;
    copy_clip(&d);
    dib_free(&d);
    overlay_close();
}
static void do_quicksave(void) {
    Dib d;
    WCHAR path[MAX_PATH];
    if (!export_sel(&d)) return;
    BOOL ok = make_quick_path(path) && save_image(&d, path);
    if (!ok && path[0]) DeleteFileW(path); /* não deixa o arquivo vazio reservado para trás */
    dib_free(&d);
    overlay_close();
    if (ok) notify_saved(path);
    else MessageBoxW(NULL, L"Falha ao salvar a imagem.", L"Captura", MB_ICONERROR | MB_TOPMOST);
}
static void do_saveas(void) {
    typedef BOOL (WINAPI *PFN_GSFN)(OPENFILENAMEW *);
    typedef HRESULT (WINAPI *PFN_COINIT)(void *, DWORD);
    static BOOL comInit;
    Dib d;
    if (!export_sel(&d)) return;
    if (!comInit) {
        HMODULE ole = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        PFN_COINIT ci = ole ? (PFN_COINIT)(void *)GetProcAddress(ole, "CoInitializeEx") : NULL;
        if (ci) ci(NULL, COINIT_APARTMENTTHREADED);
        comInit = TRUE;
    }
    HMODULE cd = LoadLibraryExW(L"comdlg32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    PFN_GSFN gsfn = cd ? (PFN_GSFN)(void *)GetProcAddress(cd, "GetSaveFileNameW") : NULL;
    WCHAR path[MAX_PATH];
    OPENFILENAMEW ofn;
    make_base_name(path);
    wcat(path, MAX_PATH, L".png");
    if (dir_syntax_ok(g_saveDir)) SHCreateDirectoryExW(NULL, g_saveDir, NULL);
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = O.hwnd;
    ofn.lpstrFilter = L"PNG (*.png)\0*.png\0JPEG (*.jpg)\0*.jpg\0Bitmap (*.bmp)\0*.bmp\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrInitialDir = g_saveDir;
    ofn.lpstrDefExt = L"png";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    BOOL chosen = gsfn && gsfn(&ofn);
    if (cd) FreeLibrary(cd);
    if (chosen) {
        BOOL ok = save_image(&d, path);
        dib_free(&d);
        if (ok) {
            /* a pasta escolhida vira a nova pasta padrão, mas só se couber nos limites (senão mantém a anterior) */
            WCHAR dir[MAX_PATH];
            lstrcpynW(dir, path, MAX_PATH);
            WCHAR *slash = dir;
            for (WCHAR *p = dir; *p; p++) if (*p == L'\\') slash = p;
            *slash = 0;
            if (dir_syntax_ok(dir)) lstrcpynW(g_saveDir, dir, MAX_PATH);
            overlay_close();
            notify_saved(path);
        } else {
            MessageBoxW(O.hwnd, L"Falha ao salvar a imagem.", L"Captura", MB_ICONERROR);
        }
        return;
    }
    dib_free(&d);
    if (O.hwnd) SetForegroundWindow(O.hwnd);
}

static void full_save(void) {
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (O.hwnd) return;
    if (last && now - last < 1000) return; /* no máximo uma tela inteira por segundo (evita encher o disco) */
    last = now;
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int W = GetSystemMetrics(SM_CXVIRTUALSCREEN), H = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    Dib d;
    if (!dib_create(&d, W, H)) return;
    HDC sdc = GetDC(NULL);
    BitBlt(d.dc, 0, 0, W, H, sdc, vx, vy, SRCCOPY);
    ReleaseDC(NULL, sdc);
    GdiFlush();
    for (SIZE_T i = 0, n = (SIZE_T)W * H; i < n; i++) d.px[i] |= 0xFF000000;
    if (gp_load()) {
        WCHAR path[MAX_PATH];
        if (make_quick_path(path)) {
            if (save_image(&d, path)) notify_saved(path);
            else DeleteFileW(path);
        }
        gp_unload();
    }
    dib_free(&d);
    trim();
}

static void select_monitor(void) {
    POINT cp;
    MONITORINFO mi;
    GetCursorPos(&cp);
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint(cp, MONITOR_DEFAULTTONEAREST), &mi);
    O.sel = mi.rcMonitor;
    OffsetRect(&O.sel, -O.vx, -O.vy);
    O.hasSel = 1;
    redraw();
}
static void set_tool(int t) {
    text_commit();
    O.tool = O.tool == t ? T_NONE : t;
    O.showPalette = 0;
    redraw();
}
static void undo(void) {
    if (O.editing) { O.editing = 0; shape_free(&O.cur); }
    else if (O.n > 0) shape_free(&O.shapes[--O.n]);
    redraw();
}
static void on_button(int b) {
    switch (b) {
    case B_COLOR: O.showPalette = !O.showPalette; redraw(); break;
    case B_UNDO: undo(); break;
    case B_FULL: select_monitor(); break;
    case B_QSAVE: do_quicksave(); break;
    case B_SAVE: do_saveas(); break;
    case B_COPY: do_copy(); break;
    case B_CLOSE: overlay_close(); break;
    default: set_tool(b); break;
    }
}

static int hit_button(POINT p) {
    if (!O.hasSel) return -1;
    for (int k = 0; k < NV + NH; k++) {
        int id = k < NV ? TOOLS_V[k] : ACTS_H[k - NV];
        RECT r; btn_rect(id, &r);
        if (PtInRect(&r, p)) return id;
    }
    return -1;
}
static int hit_handle(POINT p) {
    if (!O.hasSel) return -1;
    for (int i = 0; i < 8; i++) {
        RECT h; handle_rect(i, &h);
        InflateRect(&h, S(4), S(4));
        if (PtInRect(&h, p)) return i;
    }
    return -1;
}
static BOOL in_ui(POINT p) {
    return PtInRect(&O.tbV, p) || PtInRect(&O.tbH, p) || (O.showPalette && PtInRect(&O.pal, p));
}

static void constrain(int type, RECT *r) {
    if (GetKeyState(VK_SHIFT) >= 0) return;
    int dx = r->right - r->left, dy = r->bottom - r->top;
    if (type == T_LINE || type == T_ARROW) {
        if (absi(dx) > 2 * absi(dy)) dy = 0;
        else if (absi(dy) > 2 * absi(dx)) dx = 0;
        else dy = (dy < 0 ? -1 : 1) * absi(dx);
    } else if (type == T_RECT || type == T_ELLIPSE) {
        int m = absi(dx) > absi(dy) ? absi(dx) : absi(dy);
        dx = (dx < 0 ? -1 : 1) * m; dy = (dy < 0 ? -1 : 1) * m;
    }
    r->right = r->left + dx; r->bottom = r->top + dy;
}

static void begin_shape(HWND h, POINT p) {
    memset(&O.cur, 0, sizeof O.cur);
    O.cur.type = O.tool;
    O.cur.color = g_color;
    O.cur.width = effw(O.tool);
    SetRect(&O.cur.r, p.x, p.y, p.x, p.y);
    if (O.tool == T_TEXT) { O.editing = 1; redraw(); return; }
    if (O.tool == T_PEN || O.tool == T_MARKER) pts_add(&O.cur, p.x, p.y);
    O.mode = M_DRAWING;
    SetCapture(h);
    redraw();
}
static void end_shape(void) {
    Shape *c = &O.cur;
    RECT r = rnorm(c->r);
    BOOL keep;
    switch (c->type) {
    case T_PEN: case T_MARKER: keep = c->n >= 1; break;
    case T_LINE: case T_ARROW: keep = c->r.left != c->r.right || c->r.top != c->r.bottom; break;
    default: keep = r.right - r.left > 1 && r.bottom - r.top > 1; break;
    }
    if (keep) shapes_push(c); else shape_free(c);
}

static POINT mouse_pt(LPARAM lp) {
    POINT p = { (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
    p.x = clampi(p.x, 0, O.base.w);
    p.y = clampi(p.y, 0, O.base.h);
    return p;
}

static void clear_selection(void) {
    shapes_clear();
    O.hasSel = 0; O.tool = T_NONE; O.showPalette = 0; O.hover = -1;
    SetRectEmpty(&O.sel);
    redraw();
}

static LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint_rect(dc, &ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        static const LPCWSTR HC[8] = { IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE,
                                       IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE };
        POINT p; LPCWSTR c = IDC_CROSS; int hh;
        GetCursorPos(&p); ScreenToClient(h, &p);
        if (O.mode == M_MOVING) c = IDC_SIZEALL;
        else if (O.mode == M_RESIZING) c = HC[O.handle];
        else if (O.mode == M_IDLE && O.hasSel) {
            if (hit_button(p) > 0 || (O.showPalette && PtInRect(&O.pal, p))) c = IDC_HAND;
            else if ((hh = hit_handle(p)) >= 0) c = HC[hh];
            else if (PtInRect(&O.sel, p)) c = O.tool == T_NONE ? IDC_SIZEALL : O.tool == T_TEXT ? IDC_IBEAM : IDC_CROSS;
        }
        SetCursor(LoadCursorW(NULL, c));
        return TRUE;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT p = mouse_pt(lp);
        if (m == WM_LBUTTONDBLCLK && O.hasSel && O.tool == T_NONE && PtInRect(&O.sel, p) && !in_ui(p)) {
            do_copy();
            return 0;
        }
        if (O.editing) text_commit();
        if (O.showPalette) {
            int i = hit_palette(p);
            if (i >= 0) { g_color = PALETTE[i]; O.showPalette = 0; redraw(); return 0; }
            if (hit_button(p) != B_COLOR) { O.showPalette = 0; redraw(); }
        }
        if (O.hasSel) {
            int b = hit_button(p), hh;
            if (b > 0) { on_button(b); return 0; }
            if ((hh = hit_handle(p)) >= 0) {
                O.mode = M_RESIZING; O.handle = hh; O.anchor = p; O.selStart = O.sel;
                SetCapture(h);
                return 0;
            }
            if (O.tool != T_NONE) {
                if (PtInRect(&O.sel, p)) begin_shape(h, p);
                return 0;
            }
            if (PtInRect(&O.sel, p)) {
                O.mode = M_MOVING; O.anchor = p; O.selStart = O.sel;
                SetCapture(h);
                return 0;
            }
        }
        O.press = p;
        O.gx = O.gy = -1;
        O.hasSel = 0; O.hover = -1; O.mode = M_SELECTING; O.anchor = p;
        SetRect(&O.sel, p.x, p.y, p.x, p.y);
        SetCapture(h);
        redraw();
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p = mouse_pt(lp);
        int dx = p.x - O.anchor.x, dy = p.y - O.anchor.y;
        if (O.mode == M_SELECTING) { /* não sai do monitor onde começou */
            RECT mr = mon_of(O.press);
            p.x = clampi(p.x, mr.left, mr.right); p.y = clampi(p.y, mr.top, mr.bottom);
        }
        switch (O.mode) {
        case M_SELECTING: {
            O.gx = O.gy = -1;
            if (snap_on() && (absi(p.x - O.press.x) > S(3) || absi(p.y - O.press.y) > S(3))) {
                O.sel = snap_select(O.press, p);
            } else {
                RECT r = { O.anchor.x, O.anchor.y, p.x, p.y };
                O.sel = rnorm(r);
            }
            redraw();
            break;
        }
        case M_MOVING: {
            int w = O.selStart.right - O.selStart.left, hh = O.selStart.bottom - O.selStart.top;
            int x = O.selStart.left + dx, y = O.selStart.top + dy;
            O.gx = O.gy = -1;
            if (snap_on()) {
                int d, g;
                snap_move(TRUE, x, w, clampi(p.y, y, y + hh), &d, &g);
                if (g >= 0) { x += d; O.gx = g; }
                snap_move(FALSE, y, hh, clampi(p.x, x, x + w), &d, &g);
                if (g >= 0) { y += d; O.gy = g; }
            }
            {
                RECT mr = mon_of(p); /* a seleção vai para o monitor onde o mouse está */
                x = clampi(x, mr.left, mr.right - w > mr.left ? mr.right - w : mr.left);
                y = clampi(y, mr.top, mr.bottom - hh > mr.top ? mr.bottom - hh : mr.top);
            }
            SetRect(&O.sel, x, y, x + w, y + hh);
            redraw();
            break;
        }
        case M_RESIZING: {
            int i = O.handle;
            RECT r = O.selStart;
            if (i == 0 || i == 6 || i == 7) r.left += dx;
            if (i == 2 || i == 3 || i == 4) r.right += dx;
            if (i == 0 || i == 1 || i == 2) r.top += dy;
            if (i == 4 || i == 5 || i == 6) r.bottom += dy;
            O.gx = O.gy = -1;
            if (snap_on()) snap_resize(&r, i, p);
            {
                POINT c = { (O.selStart.left + O.selStart.right) / 2, (O.selStart.top + O.selStart.bottom) / 2 };
                RECT mr = mon_of(c);
                r.left = clampi(r.left, mr.left, mr.right); r.right = clampi(r.right, mr.left, mr.right);
                r.top = clampi(r.top, mr.top, mr.bottom); r.bottom = clampi(r.bottom, mr.top, mr.bottom);
            }
            O.sel = rnorm(r);
            redraw();
            break;
        }
        case M_DRAWING:
            if (O.cur.type == T_PEN || O.cur.type == T_MARKER) pts_add(&O.cur, p.x, p.y);
            else { O.cur.r.right = p.x; O.cur.r.bottom = p.y; constrain(O.cur.type, &O.cur.r); }
            redraw();
            break;
        default:
            if (O.hasSel) {
                int b = hit_button(p);
                if (b != O.hover) { O.hover = b; redraw(); }
            }
        }
        return 0;
    }
    case WM_LBUTTONUP:
        O.gx = O.gy = -1;
        if (O.mode == M_SELECTING) {
            O.hasSel = O.sel.right - O.sel.left >= 3 && O.sel.bottom - O.sel.top >= 3;
            if (!O.hasSel) SetRectEmpty(&O.sel);
        } else if (O.mode == M_RESIZING) {
            if (O.sel.right - O.sel.left < 1) O.sel.right = O.sel.left + 1;
            if (O.sel.bottom - O.sel.top < 1) O.sel.bottom = O.sel.top + 1;
        } else if (O.mode == M_DRAWING) {
            end_shape();
        }
        if (O.mode != M_IDLE) { O.mode = M_IDLE; ReleaseCapture(); redraw(); }
        return 0;
    case WM_RBUTTONDOWN:
        if (O.mode == M_DRAWING) { ReleaseCapture(); shape_free(&O.cur); O.mode = M_IDLE; redraw(); }
        else if (O.editing) { O.editing = 0; shape_free(&O.cur); redraw(); }
        else if (O.mode == M_IDLE && O.hasSel) clear_selection();
        else if (O.mode == M_IDLE) overlay_close();
        return 0;
    case WM_MOUSEWHEEL:
        g_width = clampi(g_width + ((short)HIWORD(wp) > 0 ? 1 : -1), 1, 20);
        if (O.editing) O.cur.width = effw(T_TEXT);
        redraw();
        return 0;
    case WM_KEYDOWN: {
        BOOL ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        if (O.editing) {
            if (!ctrl) { if (wp == VK_ESCAPE) text_commit(); return 0; }
            text_commit();
        }
        if (O.mode != M_IDLE) {
            if (wp == VK_ESCAPE && O.mode == M_DRAWING) { ReleaseCapture(); shape_free(&O.cur); O.mode = M_IDLE; redraw(); }
            return 0;
        }
        switch (wp) {
        case VK_ESCAPE: overlay_close(); return 0;
        case VK_RETURN: if (O.hasSel) do_copy(); return 0;
        case 'C': if (ctrl) { if (O.hasSel) do_copy(); return 0; } break;
        case 'S': if (ctrl) { if (O.hasSel) { if (shift) do_quicksave(); else do_saveas(); } return 0; } break;
        case 'Z': if (ctrl) { undo(); return 0; } break;
        case 'A': if (ctrl) { select_monitor(); return 0; } break;
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
            if (O.hasSel) {
                int st = shift ? 10 : 1, w = O.sel.right - O.sel.left, hh = O.sel.bottom - O.sel.top;
                int x = O.sel.left + (wp == VK_LEFT ? -st : wp == VK_RIGHT ? st : 0);
                int y = O.sel.top + (wp == VK_UP ? -st : wp == VK_DOWN ? st : 0);
                POINT c = { O.sel.left + w / 2, O.sel.top + hh / 2 };
                RECT mr = mon_of(c);
                x = clampi(x, mr.left, mr.right - w > mr.left ? mr.right - w : mr.left);
                y = clampi(y, mr.top, mr.bottom - hh > mr.top ? mr.bottom - hh : mr.top);
                SetRect(&O.sel, x, y, x + w, y + hh);
                redraw();
            }
            return 0;
        }
        if (!ctrl && O.hasSel) {
            switch (wp) {
            case 'P': set_tool(T_PEN); break;
            case 'L': set_tool(T_LINE); break;
            case 'A': set_tool(T_ARROW); break;
            case 'R': set_tool(T_RECT); break;
            case 'C': set_tool(T_ELLIPSE); break;
            case 'M': set_tool(T_MARKER); break;
            case 'T': set_tool(T_TEXT); break;
            case 'B': set_tool(T_BLUR); break;
            }
        }
        return 0;
    }
    case WM_CHAR:
        if (O.editing) {
            WCHAR c = (WCHAR)wp;
            if (c == 8) {
                if (O.cur.tn >= 2 && O.cur.txt[O.cur.tn - 1] == L'\n' && O.cur.txt[O.cur.tn - 2] == L'\r') O.cur.tn -= 2;
                else if (O.cur.tn > 0) O.cur.tn--;
            } else if (c == 13) {
                if (GetKeyState(VK_SHIFT) < 0) { txt_add(&O.cur, L'\r'); txt_add(&O.cur, L'\n'); }
                else { text_commit(); return 0; }
            } else if (c >= 32) {
                txt_add(&O.cur, c);
            }
            redraw();
        }
        return 0;
    case WM_DESTROY:
        overlay_free();
        settings_save();
        trim();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* ------------------------------------------------------------------ janela principal (oculta) */
static void tray_menu(void) {
    HMENU mn = CreatePopupMenu();
    POINT p;
    hotkeys_register();
    if (!g_hk1) {
        AppendMenuW(mn, MF_STRING | MF_GRAYED, 0, L"⚠ PrtScr está em uso por outro programa");
        AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(mn, MF_STRING, IDM_CAPTURE, L"Capturar área\tPrtScr");
    AppendMenuW(mn, MF_STRING, IDM_FULL, L"Salvar tela inteira\tShift+PrtScr");
    AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mn, MF_STRING, IDM_FOLDER, L"Abrir pasta das capturas");
    AppendMenuW(mn, MF_STRING | (g_snap ? MF_CHECKED : 0), IDM_SNAP, L"Ímã nas bordas e janelas (Ctrl solta)");
    AppendMenuW(mn, MF_STRING | (autostart_get() ? MF_CHECKED : 0), IDM_AUTOSTART, L"Iniciar com o Windows");
    AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mn, MF_STRING, IDM_EXIT, L"Sair");
    SetMenuDefaultItem(mn, IDM_CAPTURE, FALSE);
    GetCursorPos(&p);
    SetForegroundWindow(g_main);
    int cmd = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, g_main, NULL);
    PostMessageW(g_main, WM_NULL, 0, 0);
    DestroyMenu(mn);
    switch (cmd) {
    case IDM_CAPTURE: Sleep(250); overlay_open(); break;
    case IDM_FULL: Sleep(250); full_save(); break;
    case IDM_FOLDER: open_dir(); break;
    case IDM_SNAP: g_snap = !g_snap; settings_save(); break;
    case IDM_AUTOSTART: autostart_set(!autostart_get()); break;
    case IDM_EXIT: DestroyWindow(g_main); break;
    }
    trim();
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_HOTKEY:
        if (wp == HK_REGION) overlay_open();
        else if (wp == HK_FULL) full_save();
        return 0;
    case WM_DOCAPTURE: overlay_open(); return 0;
    case WM_DOFULL: full_save(); return 0;
    case WM_TRAY:
        switch (LOWORD(lp)) {
        case WM_LBUTTONUP: hotkeys_register(); overlay_open(); break;
        case WM_RBUTTONUP: tray_menu(); break;
        case NIN_BALLOONUSERCLICK: open_last_saved(); break;
        }
        return 0;
    case WM_DESTROY:
        tray_del();
        PostQuitMessage(0);
        return 0;
    }
    if (m == g_wmTaskbar && g_wmTaskbar) { tray_add(); return 0; }
    return DefWindowProcW(h, m, wp, lp);
}

#ifdef CAPTURA_TESTS
/* ------------------------------------------------------------------ modo de teste (sem interface)
 * Só entra no build de testes (build.ps1 -Tests); o binário de produção não tem /test nem /snaptest. */
/* monta a tela inteira em full, faixa por faixa, pelo mesmo caminho da pintura real */
static void test_frame(Dib *full) {
    int W = O.base.w, H = O.base.h;
    for (int y = 0; y < H; y += BANDH) {
        RECT b = { 0, y, W, y + BANDH < H ? y + BANDH : H };
        compose(b);
        GdiFlush();
        memcpy(full->px + (SIZE_T)y * W, O.back.px, (SIZE_T)(b.bottom - y) * W * 4);
    }
    for (SIZE_T i = 0, n = (SIZE_T)W * H; i < n; i++) full->px[i] |= 0xFF000000;
}

static int run_test(const WCHAR *dir) {
    WCHAR path[MAX_PATH];
    Shape s;
    if (!overlay_buffers()) return 1;
    int W = O.base.w, H = O.base.h, x0 = W / 10, y0 = H / 10;
    SetRect(&O.sel, x0, y0, x0 + (W * 6 / 10 < 900 ? W * 6 / 10 : 900), y0 + (H * 6 / 10 < 560 ? H * 6 / 10 : 560));
    O.hasSel = 1;
    int sx = O.sel.left, sy = O.sel.top;
#define NEWSHAPE(t) memset(&s, 0, sizeof s); s.type = t; s.color = g_color; s.width = effw(t)
    NEWSHAPE(T_PEN);
    for (int i = 0; i <= 40; i++) pts_add(&s, sx + 30 + i * 6, sy + 60 + ((i / 5) & 1 ? (i % 5) * 8 : (5 - i % 5) * 8));
    shapes_push(&s);
    NEWSHAPE(T_LINE); SetRect(&s.r, sx + 30, sy + 130, sx + 280, sy + 130); shapes_push(&s);
    NEWSHAPE(T_ARROW); SetRect(&s.r, sx + 320, sy + 260, sx + 520, sy + 90); s.color = PALETTE[5]; s.width = 4; shapes_push(&s);
    NEWSHAPE(T_RECT); SetRect(&s.r, sx + 30, sy + 170, sx + 280, sy + 290); s.color = PALETTE[3]; shapes_push(&s);
    NEWSHAPE(T_ELLIPSE); SetRect(&s.r, sx + 560, sy + 60, sx + 760, sy + 200); shapes_push(&s);
    NEWSHAPE(T_MARKER); pts_add(&s, sx + 40, sy + 340); pts_add(&s, sx + 400, sy + 345); s.color = PALETTE[2]; shapes_push(&s);
    NEWSHAPE(T_BLUR); SetRect(&s.r, sx + 560, sy + 240, sx + 820, sy + 360); shapes_push(&s);
    NEWSHAPE(T_TEXT); SetRect(&s.r, sx + 40, sy + 390, 0, 0);
    { const WCHAR *t = L"Olá, Captura!\r\nSegunda linha"; for (; *t; t++) txt_add(&s, *t); }
    shapes_push(&s);
    O.tool = T_RECT; O.hover = T_ARROW;
    layout();
    Dib full;
    if (!dib_create(&full, W, H)) { overlay_free(); return 1; }
    test_frame(&full);
    wsprintfW(path, L"%s\\overlay.png", dir);
    BOOL ok1 = save_image(&full, path);
    /* segunda imagem: paleta aberta */
    O.showPalette = 1; O.hover = -1;
    layout();
    test_frame(&full);
    wsprintfW(path, L"%s\\overlay_palette.png", dir);
    save_image(&full, path);
    dib_free(&full);
    Dib d;
    BOOL ok2 = export_sel(&d);
    wsprintfW(path, L"%s\\export.png", dir);
    if (ok2) ok2 = save_image(&d, path);
    dib_free(&d);
    overlay_free();
    return ok1 && ok2 ? 0 : 2;
}

/* teste do ímã: retângulo sintético (300,200)-(900,600) sobre fundo liso; só bordas de pixel */
static int run_snaptest(void) {
    int o, fails = 0;
    g_snap = FALSE; /* sem coleta de janelas reais */
    if (!overlay_buffers()) return 1;
    int W = O.base.w, H = O.base.h;
    if (W < 1000 || H < 700) { overlay_free(); return 3; }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            O.base.px[(SIZE_T)y * W + x] = (x >= 300 && x < 900 && y >= 200 && y < 600) ? 0x00F0F0F0 : 0x00202020;
    for (int y = 300; y < 309; y++) for (int x = 500; x < 512; x++) O.base.px[(SIZE_T)y * W + x] = 0x00202020; /* "texto" pequeno */
    {
        RECT f = snap_select((POINT){ 488, 290 }, (POINT){ 526, 322 });
        int pd = S(3);
        fails += !(f.left == 500 - pd && f.right == 512 + pd && f.top == 300 - pd && f.bottom == 309 + pd);
    }
    fails += !(snap_edge(TRUE, 304, 400, &o) && o == 300);   /* esquerda, perto */
    fails += !(snap_edge(TRUE, 895, 400, &o) && o == 900);   /* direita */
    fails += !(snap_edge(FALSE, 205, 500, &o) && o == 200);  /* topo */
    fails += !(snap_edge(FALSE, 593, 500, &o) && o == 600);  /* base */
    fails += snap_edge(TRUE, 330, 400, &o);                  /* longe: não gruda */
    fails += snap_edge(TRUE, 304, 100, &o);                  /* mouse acima do retângulo: sem borda perto */
    /* janela sintética como alvo */
    O.win = (RECT *)xalloc(sizeof(RECT)); O.nwin = 1;
    SetRect(&O.win[0], 1000, 100, 1200, 300);
    fails += !(snap_edge(TRUE, 1004, 200, &o) && o == 1000);
    fails += !(snap_edge(FALSE, 296, 1100, &o) && o == 300);
    overlay_free();
    return fails ? 10 + fails : 0;
}

/* /canary: estoura de propósito um buffer local; com o canário ativo o processo tem que morrer com
 * 0xC0000409 (STATUS_STACK_BUFFER_OVERRUN) em vez de seguir adiante */
__attribute__((noinline)) static int canary_victim(const WCHAR *src, int n) {
    WCHAR buf[8];
    volatile WCHAR *d = buf;
    for (int i = 0; i < n; i++) d[i] = src[i];
    return buf[0];
}
static int run_canary(void) {
    WCHAR big[256];
    for (int i = 0; i < 255; i++) big[i] = L'A';
    big[255] = 0;
    int r = canary_victim(big, 200);
    return 1000 + r; /* só chega aqui se o canário NÃO funcionou */
}
#endif /* CAPTURA_TESTS */

/* ------------------------------------------------------------------ entrada */
static const WCHAR *cmd_args(void) {
    const WCHAR *c = GetCommandLineW();
    if (*c == L'"') { c++; while (*c && *c != L'"') c++; if (*c) c++; }
    else while (*c && *c != L' ' && *c != L'\t') c++;
    while (*c == L' ' || *c == L'\t') c++;
    return c;
}
static BOOL arg_is(const WCHAR *a, const WCHAR *opt) {
    for (; *opt; a++, opt++) {
        WCHAR x = *a >= L'A' && *a <= L'Z' ? *a + 32 : *a;
        if (x != *opt) return FALSE;
    }
    return *a == 0 || *a == L' ';
}

/* Endurecimento do processo: DLLs só da System32 (nunca da pasta do programa ou da pasta atual) e imagens
 * carregadas só de disco local. Resolvido por GetProcAddress para funcionar também em Windows antigos. */
static void harden(void) {
    typedef BOOL (WINAPI *PFN_SDDD)(DWORD);
    typedef BOOL (WINAPI *PFN_SPMP)(int, void *, SIZE_T);
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    if (!k) return;
    PFN_SDDD sd = (PFN_SDDD)(void *)GetProcAddress(k, "SetDefaultDllDirectories");
    PFN_SPMP sp = (PFN_SPMP)(void *)GetProcAddress(k, "SetProcessMitigationPolicy");
    if (sd) sd(LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (sp) {
        DWORD img = 1 | 2 | 4; /* sem imagens remotas, sem imagens de integridade baixa, preferir System32 */
        sp(10 /* ProcessImageLoadPolicy */, &img, sizeof img);
    }
}
/* a janela da outra instância pertence mesmo a este programa? (impede que um processo qualquer, que criou a
 * janela/mutex antes, receba permissão de foco e comandos) */
static BOOL window_is_ours(HWND w) {
    DWORD pid = 0, n = MAX_PATH;
    WCHAR a[MAX_PATH], b[MAX_PATH];
    GetWindowThreadProcessId(w, &pid);
    if (!pid) return FALSE;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return FALSE;
    BOOL ok = QueryFullProcessImageNameW(h, 0, a, &n) && GetModuleFileNameW(NULL, b, MAX_PATH) < MAX_PATH && lstrcmpiW(a, b) == 0;
    CloseHandle(h);
    return ok;
}

static int run(void) {
    WNDCLASSEXW wc;
    MSG msg;
    const WCHAR *a = cmd_args();
    g_heap = GetProcessHeap();
    g_inst = GetModuleHandleW(NULL);
    harden();

#ifdef CAPTURA_TESTS
    if (arg_is(a, L"/test")) {
        WCHAR dir[MAX_PATH];
        const WCHAR *p = a + 5;
        int i = 0;
        while (*p == L' ') p++;
        for (; *p && i < MAX_PATH - 1; p++) if (*p != L'"') dir[i++] = *p;
        dir[i] = 0;
        while (i > 0 && (dir[i - 1] == L' ' || dir[i - 1] == L'\\')) dir[--i] = 0;
        settings_load();
        return run_test(dir);
    }
    if (arg_is(a, L"/snaptest")) return run_snaptest();
    if (arg_is(a, L"/canary")) return run_canary();
#endif
    if (arg_is(a, L"/autostart")) { autostart_set(TRUE); return 0; }
    if (arg_is(a, L"/noautostart")) { autostart_set(FALSE); return 0; }

    CreateMutexW(NULL, TRUE, L"Local\\Captura.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND w = FindWindowW(MAIN_CLASS, NULL);
        if (w && !arg_is(a, L"/tray") && window_is_ours(w)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(w, arg_is(a, L"/full") ? WM_DOFULL : WM_DOCAPTURE, 0, 0);
        }
        return 0;
    }

    settings_load();
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = g_inst;
    wc.lpszClassName = MAIN_CLASS;
    RegisterClassExW(&wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = OverlayProc;
    wc.lpszClassName = OVL_CLASS;
    wc.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);

    g_main = CreateWindowExW(WS_EX_TOOLWINDOW, MAIN_CLASS, L"Captura", WS_POPUP, 0, 0, 0, 0, NULL, NULL, g_inst, NULL);
    if (!g_main) return 1;
    g_wmTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
    BOOL trayOk = tray_add();
#ifdef CAPTURA_TESTS
    if (arg_is(a, L"/traytest")) { tray_del(); return trayOk ? 0 : 3; } /* 0 = o ícone da bandeja foi registrado */
#endif
    (void)trayOk;
    hotkeys_register();
    if (!g_hk1)
        balloon(L"Captura: PrtScr ocupada",
                L"Outro programa (Lightshot, OneDrive...) está usando a tecla PrtScr. Feche-o; enquanto isso, clique no ícone para capturar.");
    else if (!arg_is(a, L"/tray") && !arg_is(a, L"/capture") && !arg_is(a, L"/full"))
        balloon(L"Captura está rodando", L"Pressione PrtScr para capturar uma área. Shift+PrtScr salva a tela inteira.");
    if (arg_is(a, L"/capture")) PostMessageW(g_main, WM_DOCAPTURE, 0, 0);
    if (arg_is(a, L"/full")) PostMessageW(g_main, WM_DOFULL, 0, 0);
    trim();

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

/* Proteção de pilha (-fstack-protector-strong) sem runtime C: o compilador compara um "canário" antes de
 * cada retorno de função com buffer local; se um estouro o alterou, o processo termina na hora (fail-fast)
 * em vez de executar código desviado. O canário é sorteado a cada execução; o primeiro byte é zero para
 * cortar cópias de string. */
uintptr_t __stack_chk_guard = 0x2f1c5aa7e4d93b00ULL;
__attribute__((noreturn, noinline)) void __stack_chk_fail(void) { __fastfail(2 /* FAST_FAIL_STACK_COOKIE_CHECK_FAILURE */); }

__attribute__((no_stack_protector)) void WINAPI start(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    uintptr_t g = (uintptr_t)t.QuadPart ^ ((uintptr_t)GetCurrentProcessId() << 32) ^ ((uintptr_t)GetTickCount64() * 0x9E3779B97F4A7C15ULL)
                  ^ (uintptr_t)&t ^ (uintptr_t)__rdtsc();
    __stack_chk_guard = (g * 0x2545F4914F6CDD1DULL) & ~(uintptr_t)0xFF;
    ExitProcess((UINT)run());
}
