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
#define COBJMACROS
#include <ole2.h>
#include <uiautomation.h>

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
       B_COLOR = 20, B_UNDO, B_FULL, B_PAGE, B_QSAVE, B_SAVE, B_COPY, B_CLOSE };
enum { M_IDLE, M_SELECTING, M_MOVING, M_RESIZING, M_DRAWING };

static const int TOOLS_V[] = { T_PEN, T_LINE, T_ARROW, T_RECT, T_ELLIPSE, T_MARKER, T_TEXT, T_BLUR, B_COLOR, B_UNDO };
static const int ACTS_H[] = { B_FULL, B_PAGE, B_QSAVE, B_SAVE, B_COPY, B_CLOSE };
#define NV ((int)(sizeof TOOLS_V / sizeof TOOLS_V[0]))
#define NH ((int)(sizeof ACTS_H / sizeof ACTS_H[0]) - O.page) /* no modo página o botão da página não aparece */
#define ACT(i) ACTS_H[(i) + (O.page && (i) > 0)]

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
    Dib base, back;         /* base: a imagem (só os monitores reais são escritos); back: faixa de BANDH linhas */
    /* Duas coordenadas: seleção, formas, guias e pontos do mouse guardados são da imagem; barras, dicas e alças são
     * da janela (W x H). imagem = janela + (dx, dy). Na captura normal a janela cobre a imagem e dx = dy = 0 */
    int W, H, dx, dy;
    BOOL page, leaving;     /* modo página: imagem comprida numa janela que rola; leaving: o 1o Esc já avisou */
    RECT note, noteMon;     /* aviso no alto da tela noteMon */
    WCHAR noteText[160];
    LPARAM last;            /* último ponto do mouse, para rolar sozinho junto à borda */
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
static BOOL g_hk1, g_hk2, g_hk3;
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
#define TIP_CLASS L"CapturaAviso"
#ifdef CAPTURA_TESTS /* o build de testes não divide configurações nem instância com o programa instalado */
#define REGKEY L"Software\\Captura-test"
#define MUTEX L"Local\\Captura.Test"
#else
#define REGKEY L"Software\\Captura"
#define MUTEX L"Local\\Captura.SingleInstance"
#endif
#define RUNKEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define WM_TRAY (WM_APP + 1)
#define WM_DOCAPTURE (WM_APP + 2)
#define WM_DOFULL (WM_APP + 3)
#define WM_DOPAGE (WM_APP + 4)
#define HK_REGION 1
#define HK_FULL 2
#define HK_ESC 3
#define HK_PAGE 4
#define ID_TRAY 1
enum { IDM_CAPTURE = 100, IDM_PAGE, IDM_FULL, IDM_FOLDER, IDM_SNAP, IDM_AUTOSTART, IDM_EXIT };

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
    if (!g_hk3) g_hk3 = RegisterHotKey(g_main, HK_PAGE, MOD_CONTROL | MOD_NOREPEAT, VK_SNAPSHOT);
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
static BOOL copy_clip(const Dib *d) {
    SIZE_T px = (SIZE_T)d->w * d->h * 4;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + px);
    if (!g) return FALSE;
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)GlobalLock(g);
    if (!bh) { GlobalFree(g); return FALSE; }
    memset(bh, 0, sizeof *bh);
    bh->biSize = sizeof *bh; bh->biWidth = d->w; bh->biHeight = d->h; bh->biPlanes = 1;
    bh->biBitCount = 32; bh->biCompression = BI_RGB; bh->biSizeImage = (DWORD)px;
    DWORD *dst = (DWORD *)(bh + 1);
    for (int y = 0; y < d->h; y++) memcpy(dst + (SIZE_T)(d->h - 1 - y) * d->w, d->px + (SIZE_T)y * d->w, (SIZE_T)d->w * 4);
    GlobalUnlock(g);
    for (int i = 0; i < 10; i++) {
        if (OpenClipboard(g_main)) {
            EmptyClipboard();
            BOOL ok = SetClipboardData(CF_DIB, g) != NULL;
            if (!ok) GlobalFree(g);
            CloseClipboard();
            return ok;
        }
        Sleep(30);
    }
    GlobalFree(g);
    return FALSE;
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
static RECT to_win(RECT r) { OffsetRect(&r, -O.dx, -O.dy); return r; }
static POINT to_img(POINT p) { p.x = clampi(p.x + O.dx, 0, O.base.w); p.y = clampi(p.y + O.dy, 0, O.base.h); return p; }
static BOOL is_vtool(int id) { for (int i = 0; i < NV; i++) if (TOOLS_V[i] == id) return TRUE; return FALSE; }
static BOOL btn_rect(int id, RECT *r) {
    int bs = S(BTN), pad = S(PAD);
    for (int i = 0; i < NV; i++) if (TOOLS_V[i] == id) {
        SetRect(r, O.tbV.left + pad, O.tbV.top + pad + i * bs, O.tbV.left + pad + bs, O.tbV.top + pad + (i + 1) * bs);
        return TRUE;
    }
    for (int i = 0; i < NH; i++) if (ACT(i) == id) {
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
static RECT mon_of(POINT p) { /* área onde a seleção pode ficar */
    if (O.page) return (RECT){ 0, 0, O.base.w, O.base.h };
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

static BOOL snap_on(void) { return g_snap && !O.page && GetKeyState(VK_CONTROL) >= 0; }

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
    SetRectEmpty(gv); SetRectEmpty(gh); /* saem em coordenadas da janela */
    if (O.gx >= 0) SetRect(gv, O.gx, clampi(s.top - e, 0, O.base.h), O.gx + 1, clampi(s.bottom + e, 0, O.base.h));
    if (O.gy >= 0) SetRect(gh, clampi(s.left - e, 0, O.base.w), O.gy, clampi(s.right + e, 0, O.base.w), O.gy + 1);
    if (O.gx >= 0) *gv = to_win(*gv);
    if (O.gy >= 0) *gh = to_win(*gh);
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
    case B_PAGE: return L"Página inteira, rolando (I)";
    case B_QSAVE: return L"Salvar direto na pasta (Ctrl+Shift+S)";
    case B_SAVE: return L"Salvar como... (Ctrl+S)";
    case B_COPY: return L"Copiar (Ctrl+C ou Enter)";
    case B_CLOSE: return L"Fechar (Esc)";
    }
    return L"";
}
static void handle_rect(int i, RECT *r) {
    static const int HX[8] = { 0, 1, 2, 2, 2, 1, 0, 0 }, HY[8] = { 0, 0, 0, 1, 2, 2, 2, 1 };
    RECT q = to_win(O.sel);
    int cx[3] = { q.left, (q.left + q.right) / 2, q.right };
    int cy[3] = { q.top, (q.top + q.bottom) / 2, q.bottom };
    int h = S(GRIP) / 2;
    SetRect(r, cx[HX[i]] - h, cy[HY[i]] - h, cx[HX[i]] + h + 1, cy[HY[i]] + h + 1);
}

/* modo página: sobra para a imagem fora das barras, que ficam presas à direita e embaixo */
static int page_uw(void) { return O.W - S(BTN) - 2 * S(PAD) - 2 * S(GAP); }
static int page_uh(void) { return O.H - S(BTN) - 2 * S(PAD) - 2 * S(GAP); }
static BOOL sel_full(void) { return O.sel.left <= 0 && O.sel.top <= 0 && O.sel.right >= O.base.w && O.sel.bottom >= O.base.h; }
static void page_select_all(void) { SetRect(&O.sel, 0, 0, O.base.w, O.base.h); O.hasSel = 1; }

static void layout(void) {
    SetRectEmpty(&O.tbV); SetRectEmpty(&O.tbH); SetRectEmpty(&O.pal); SetRectEmpty(&O.lbl); SetRectEmpty(&O.tip);
    RECT s = to_win(O.sel);
    SetRectEmpty(&O.note);
    if (O.noteText[0]) {
        const RECT *m = O.page ? &O.mon[0] : &O.noteMon;
        SIZE q;
        HGDIOBJ f0 = SelectObject(O.back.dc, O.uiFont);
        GetTextExtentPoint32W(O.back.dc, O.noteText, lstrlenW(O.noteText), &q);
        SelectObject(O.back.dc, f0);
        int nw = q.cx + S(24), nx = m->left + (m->right - m->left - nw) / 2;
        SetRect(&O.note, nx, m->top + S(10), nx + nw, m->top + S(10) + q.cy + S(12));
    }
    if (!O.page && (IsRectEmpty(&s) || !(O.hasSel || O.mode == M_SELECTING))) return;
    int W = O.W, H = O.H, bs = S(BTN), pad = S(PAD), gap = S(GAP);
    HDC d = O.back.dc;
    HGDIOBJ of = SelectObject(d, O.uiFont);
    SIZE z;

    wsprintfW(O.lblText, L"%d × %d", s.right - s.left, s.bottom - s.top);
    GetTextExtentPoint32W(d, O.lblText, lstrlenW(O.lblText), &z);
    int lw = z.cx + S(12), lh = z.cy + S(6), lx = s.left, ly = s.top - lh - S(4);
    if (ly < 0) { ly = s.top + S(4); lx = s.left + S(4); }
    if (O.page) { /* a borda da seleção pode estar fora da tela */
        lx = clampi(lx, gap, W - lw - gap); ly = clampi(ly, gap, H - lh - gap);
    }
    SetRect(&O.lbl, lx, ly, lx + lw, ly + lh);

    if (O.hasSel || O.page) {
        int vw = bs + 2 * pad, vh = NV * bs + 2 * pad;
        int x = s.right + gap;
        if (x + vw > W) { x = s.left - gap - vw; if (x < 0) x = s.right - vw - gap; }
        int y = s.bottom - vh;
        if (y + vh > H) y = H - vh;
        if (y < 0) y = 0;
        if (O.page) { x = W - vw - gap; y = (H - bs - 2 * pad - gap - vh) / 2; if (y < 0) y = 0; }
        SetRect(&O.tbV, x, y, x + vw, y + vh);

        int hw = NH * bs + 2 * pad, hh = bs + 2 * pad;
        int ax = s.right - hw;
        if (ax + hw > W) ax = W - hw;
        if (ax < 0) ax = 0;
        int ay = s.bottom + gap;
        if (ay + hh > H) { ay = s.top - gap - hh; if (ay < 0) ay = s.bottom - hh - gap; }
        if (O.page) { ax = W - vw - 2 * gap - hw; ay = H - hh - gap; }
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
            if (O.hover == B_COLOR) wsprintfW(O.tipText, O.page ? L"Cor  •  espessura %d (Ctrl + role o mouse)" : L"Cor  •  espessura %d (role o mouse)", g_width);
            else lstrcpynW(O.tipText, O.page && O.hover == B_FULL ? L"Página inteira, sem recorte (Ctrl+A)" : tip_for(O.hover), 96);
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
        RECT s = to_win(O.sel);
        InflateRect(&s, S(GRIP) + 2, S(GRIP) + 2);
        UnionRect(b, b, &s);
    }
    UnionRect(b, b, &O.lbl); UnionRect(b, b, &O.tip); UnionRect(b, b, &O.note);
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
    case B_PAGE: return 0xE7C3;   /* Page */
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
        int id = k < NV ? TOOLS_V[k] : ACT(k - NV);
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
        RECT b = to_win(O.sel);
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
    if (!IsRectEmpty(&O.note)) { draw_label(d, &O.note, O.noteText); frame(d, &O.note, ACCENT); }
    if (O.hasSel || O.page) {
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

/* Pinta em O.back a faixa c (no máximo BANDH linhas; coordenadas da janela). O.back só guarda essa
 * faixa: o resto da tela nunca vira um segundo bitmap inteiro na memória. */
static void compose(RECT c) {
    int W = O.back.w;
    RECT im = { 0, 0, O.base.w, O.base.h };
    im = to_win(im);
    GdiFlush();
    for (int y = c.top; y < c.bottom; y++) {
        DWORD *t = O.back.px + (SIZE_T)(y - c.top) * W;
        int x0 = clampi(im.left, c.left, c.right), x1 = y >= im.top && y < im.bottom ? clampi(im.right, x0, c.right) : x0;
        for (int x = c.left; x < x0; x++) t[x] = 0x1E1E1E; /* em volta da imagem, no modo página */
        if (x1 > x0) darken_row(t + x0, O.base.px + (SIZE_T)(y + O.dy) * O.base.w + x0 + O.dx, x1 - x0);
        for (int x = x1; x < c.right; x++) t[x] = 0x1E1E1E;
    }
    if (!O.page && IsRectEmpty(&O.note) && (IsRectEmpty(&O.sel) || !(O.hasSel || O.mode == M_SELECTING))) return;
    RECT si, sw = to_win(O.sel);
    if (IntersectRect(&si, &sw, &c)) {
        for (int y = si.top; y < si.bottom; y++)
            memcpy(O.back.px + (SIZE_T)(y - c.top) * W + si.left, O.base.px + (SIZE_T)(y + O.dy) * O.base.w + si.left + O.dx,
                   (SIZE_T)(si.right - si.left) * 4);
        const Shape *extra = (O.mode == M_DRAWING || O.editing) ? &O.cur : NULL;
        OffsetRect(&si, 0, -c.top); /* em coordenadas da faixa; o deslocamento devolve às da imagem */
        render_shapes(&O.back, O.dx, c.top + O.dy, si, extra, O.editing);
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
    if (O.page && O.base.px) VirtualFree(O.base.px, 0, MEM_RELEASE);
    dib_free(&O.base); dib_free(&O.back);
    if (O.uiFont) DeleteObject(O.uiFont);
    if (O.iconFont) DeleteObject(O.iconFont);
    memset(&O, 0, sizeof O);
    gp_unload();
}

static void overlay_fonts(void) {
    O.uiFont = mkfont(S(13), FW_NORMAL, L"Segoe UI", CLEARTYPE_QUALITY);
    O.iconFont = mkfont(S(16), FW_NORMAL, L"Segoe MDL2 Assets", CLEARTYPE_QUALITY);
}
static BOOL overlay_buffers(void) {
    overlay_free();
    O.vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    O.vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int W = GetSystemMetrics(SM_CXVIRTUALSCREEN), H = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (W <= 0 || H <= 0) return FALSE;
    if (!dib_create(&O.base, W, H)) return FALSE;
    O.W = W; O.H = H;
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
    overlay_fonts();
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
                             O.vx, O.vy, O.W, O.H, NULL, NULL, g_inst, NULL);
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
    GdiFlush();
    for (int y = 0; y < h; y++) memcpy(d->px + (SIZE_T)y * w, O.base.px + (SIZE_T)(y + s.top) * O.base.w + s.left, (SIZE_T)w * 4);
    RECT c = { 0, 0, w, h };
    render_shapes(d, s.left, s.top, c, NULL, FALSE);
    GdiFlush();
    SIZE_T n = (SIZE_T)w * h;
    for (SIZE_T i = 0; i < n; i++) d->px[i] |= 0xFF000000;
    return TRUE;
}

/* imagem a copiar ou salvar. Página sem formas nem recorte: é a própria, sem uma segunda cópia na memória
 * (dib_free não solta nada nesse caso) */
static BOOL export_get(Dib *d) {
    text_commit();
    if (O.page && !O.n && sel_full()) {
        memset(d, 0, sizeof *d);
        d->px = O.base.px; d->w = O.base.w; d->h = O.base.h;
        return TRUE;
    }
    if (export_sel(d)) return TRUE;
    MessageBoxW(O.hwnd, L"Falta memória para esta imagem. Feche outros programas ou recorte um trecho menor.", L"Captura", MB_ICONERROR);
    return FALSE;
}
static void do_copy(void) {
    Dib d;
    if (!export_get(&d)) return;
    BOOL ok = copy_clip(&d);
    dib_free(&d);
    if (!ok) {
        MessageBoxW(O.hwnd, L"Não deu para copiar: falta memória ou a área de transferência está ocupada. A imagem continua aberta.", L"Captura", MB_ICONERROR);
        return;
    }
    overlay_close();
}
static void do_quicksave(void) {
    Dib d;
    WCHAR path[MAX_PATH];
    if (!export_get(&d)) return;
    BOOL ok = make_quick_path(path) && save_image(&d, path);
    if (!ok && path[0]) DeleteFileW(path); /* não deixa o arquivo vazio reservado para trás */
    dib_free(&d);
    if (!ok && O.page) { MessageBoxW(O.hwnd, L"Falha ao salvar a imagem. Ela continua aberta.", L"Captura", MB_ICONERROR); return; }
    overlay_close();
    if (ok) notify_saved(path);
    else MessageBoxW(NULL, L"Falha ao salvar a imagem.", L"Captura", MB_ICONERROR | MB_TOPMOST);
}
static void do_saveas(void) {
    typedef BOOL (WINAPI *PFN_GSFN)(OPENFILENAMEW *);
    typedef HRESULT (WINAPI *PFN_COINIT)(void *, DWORD);
    static BOOL comInit;
    Dib d;
    if (!export_get(&d)) return;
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
    if (O.page) { page_select_all(); redraw(); return; }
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
/* ------------------------------------------------------------------ página inteira (rolagem)
 * Rola a janela sob a seleção com a roda do mouse, captura a mesma área a cada passo e emenda os quadros.
 * Cada linha do quadro é dividida em PG_N faixas verticais e cada pedaço vira um hash de 32 bits; comparar
 * quadros é comparar hashes. Só contam os pedaços que mudaram no lugar: cabeçalho e rodapé fixos ficam de
 * fora da conta. A última faixa é a da barra de rolagem e é ignorada.
 * O resultado fica numa reserva de endereços com memória entregue aos poucos: só ocupa o que já foi emendado. */
#define PG_N 17
#define PG_MAXH 30000              /* altura máxima da imagem final */
#define PG_MAXB ((SIZE_T)256 << 20) /* e memória máxima dela */
/* marcas de cada pedaço do quadro: mudou agora; conteúdo no quadro novo e no anterior; já mudou alguma vez;
 * ficou parado quando a página rolou (fixo = PF_STUCK sem PF_MOVED). As duas últimas valem a captura toda */
enum { PF_CH = 1, PF_NEW = 2, PF_OLD = 4, PF_MOVED = 8, PF_STUCK = 16 };
enum { PG_END, PG_LIMIT, PG_LOST, PG_COVERED, PG_GAP, PG_CANCEL, PG_NOSCROLL, PG_SMALL, PG_ERR };

/* ------------------------------------------------------------------ rolagem por posição (UI Automation)
 * O Captura pede ao navegador "vá para a linha X" e lê de volta onde ele parou, em pixels físicos. Não usa mouse,
 * teclado nem foco. Tudo é carregado ao usar e solto no fim. */
static const CLSID UA_CLSID = { 0xe22ad333, 0xb25f, 0x460c, { 0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9 } };
static const IID UA_IID = { 0x30cbe57d, 0xd9d0, 0x452a, { 0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee } };
static const IID UA_IID2 = { 0x34723aff, 0x0c9d, 0x49d0, { 0x98, 0x96, 0x7a, 0xb5, 0x2d, 0xf8, 0xcd, 0x8a } };
static const IID UA_IIDSCROLL = { 0x88f4d42a, 0xe881, 0x459d, { 0xa7, 0x7c, 0x73, 0xbb, 0xbb, 0x7e, 0x02, 0xdc } };
static struct {
    HMODULE ole;
    BOOL com;
    IUIAutomation *u;
    IUIAutomationScrollPattern *s;
    IUIAutomationElement *e;
} U;

static BOOL pg_wait(DWORD ms);

/* posição e máximo (M) da rolagem e retângulo do elemento, em pixels da tela */
static BOOL ua_state(IUIAutomationElement *e, IUIAutomationScrollPattern *s, int *pos, int *M, RECT *rc) {
    double pct = 0, view = 0;
    if (FAILED(IUIAutomationElement_get_CurrentBoundingRectangle(e, rc))) return FALSE;
    if (FAILED(IUIAutomationScrollPattern_get_CurrentVerticalScrollPercent(s, &pct))) return FALSE;
    if (FAILED(IUIAutomationScrollPattern_get_CurrentVerticalViewSize(s, &view))) return FALSE;
    int h = rc->bottom - rc->top;
    if (h <= 0 || h > 100000 || rc->right <= rc->left || !(view > 0.0001 && view <= 100)) return FALSE;
    double m = h * 100.0 / view - h;
    if (!(m >= 0 && m < 2e9)) return FALSE;
    *M = (int)(m + 0.5);
    *pos = pct > 0 && pct <= 100.001 ? (int)(pct * *M / 100 + 0.5) : 0; /* -1: não rola */
    return TRUE;
}
static BOOL ua_read(int *pos, int *M, RECT *rc) { return U.s && ua_state(U.e, U.s, pos, M, rc); }

static void ua_drop(void) {
    if (U.s) IUIAutomationScrollPattern_Release(U.s);
    if (U.e) IUIAutomationElement_Release(U.e);
    U.s = NULL; U.e = NULL;
}
static void ua_close(void) {
    ua_drop();
    if (U.u) IUIAutomation_Release(U.u);
    if (U.com) {
        void (WINAPI *un)(void) = (void (WINAPI *)(void))(void *)GetProcAddress(U.ole, "CoUninitialize");
        if (un) un();
    }
    if (U.ole) FreeLibrary(U.ole);
    memset(&U, 0, sizeof U);
}
/* uma busca: guarda em U o elemento rolável de maior área visível. *good: rola o bastante para valer a pena */
static void ua_find(IUIAutomationElement *w, IUIAutomationCondition *cond, BOOL raw, const RECT *wr, LONGLONG *area, BOOL *good) {
    IUIAutomationCacheRequest *cr = NULL;
    IUIAutomationCondition *all = NULL;
    IUIAutomationElementArray *a = NULL;
    int n = 0;
    LONGLONG least = (LONGLONG)(wr->right - wr->left) * (wr->bottom - wr->top) / 10;
    if (FAILED(IUIAutomation_CreateCacheRequest(U.u, &cr))) return;
    if (raw && SUCCEEDED(IUIAutomation_get_RawViewCondition(U.u, &all))) IUIAutomationCacheRequest_put_TreeFilter(cr, all);
    if (SUCCEEDED(IUIAutomationElement_FindAllBuildCache(w, TreeScope_Subtree, cond, cr, &a)) && a)
        IUIAutomationElementArray_get_Length(a, &n);
    for (int i = 0; i < n && i < 500; i++) {
        IUIAutomationElement *e = NULL;
        IUIAutomationScrollPattern *s = NULL;
        BOOL can = FALSE;
        int pos, M;
        RECT r, v;
        if (FAILED(IUIAutomationElementArray_GetElement(a, i, &e)) || !e) continue;
        if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(e, UIA_ScrollPatternId, &UA_IIDSCROLL, (void **)&s)) && s
            && SUCCEEDED(IUIAutomationScrollPattern_get_CurrentVerticallyScrollable(s, &can)) && can
            && ua_state(e, s, &pos, &M, &r) && M > 0 && IntersectRect(&v, &r, wr)) {
            int h = r.bottom - r.top;
            LONGLONG ar = (LONGLONG)(v.right - v.left) * (v.bottom - v.top);
            BOOL g = M >= (h / 10 > 40 ? h / 10 : 40) && ar >= least;
            if (g > *good || (g == *good && ar > *area)) {
                ua_drop();
                U.e = e; U.s = s; *area = ar; *good = g;
                continue;
            }
        }
        if (s) IUIAutomationScrollPattern_Release(s);
        IUIAutomationElement_Release(e);
    }
    if (a) IUIAutomationElementArray_Release(a);
    if (all) IUIAutomationCondition_Release(all);
    IUIAutomationCacheRequest_Release(cr);
}
/* acha o que rola na janela. A visão de controles acorda a acessibilidade do navegador; só a crua mostra áreas
 * internas: as duas são consultadas em toda rodada. Até 5 s */
static BOOL ua_open(HWND w) {
    typedef HRESULT (WINAPI *PFN_INIT)(void *, DWORD);
    typedef HRESULT (WINAPI *PFN_CREATE)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
    IUIAutomation2 *u2 = NULL;
    IUIAutomationElement *root = NULL;
    IUIAutomationCondition *cond = NULL;
    RECT wr;
    LONGLONG area = 0;
    BOOL good = FALSE;
    ua_close();
    U.ole = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    PFN_INIT ci = U.ole ? (PFN_INIT)(void *)GetProcAddress(U.ole, "CoInitializeEx") : NULL;
    PFN_CREATE cc = U.ole ? (PFN_CREATE)(void *)GetProcAddress(U.ole, "CoCreateInstance") : NULL;
    if (!ci || !cc) { ua_close(); return FALSE; }
    U.com = SUCCEEDED(ci(NULL, COINIT_APARTMENTTHREADED));
    if (!GetWindowRect(w, &wr) || FAILED(cc(&UA_CLSID, NULL, CLSCTX_INPROC_SERVER, &UA_IID, (void **)&U.u))) { ua_close(); return FALSE; }
    if (SUCCEEDED(IUIAutomation_QueryInterface(U.u, &UA_IID2, (void **)&u2))) {
        IUIAutomation2_put_AutoSetFocus(u2, FALSE); /* com foco automático cada pedido leva 2 s */
        IUIAutomation2_put_ConnectionTimeout(u2, 3000);
        IUIAutomation2_put_TransactionTimeout(u2, 3000);
        IUIAutomation2_Release(u2);
    }
    VARIANT yes;
    memset(&yes, 0, sizeof yes);
    yes.vt = VT_BOOL; yes.boolVal = VARIANT_TRUE;
    ULONGLONG t0 = GetTickCount64();
    if (SUCCEEDED(IUIAutomation_ElementFromHandle(U.u, w, &root)) && root
        && SUCCEEDED(IUIAutomation_CreatePropertyCondition(U.u, UIA_IsScrollPatternAvailablePropertyId, yes, &cond))) {
        for (int k = 0, seen = 0; GetTickCount64() - t0 < 5000; k++) {
            ULONGLONG t1 = GetTickCount64();
            ua_find(root, cond, FALSE, &wr, &area, &good);
            ua_find(root, cond, TRUE, &wr, &area, &good);
            /* achou: mais uma volta, caso a página ainda esteja se montando; só algo que mal rola: insiste um pouco */
            if (good && (seen++ || GetTickCount64() - t1 > 600)) break;
            if (area && !good && k >= 6) break;
            if (!pg_wait(150)) break;
        }
    }
    if (cond) IUIAutomationCondition_Release(cond);
    if (root) IUIAutomationElement_Release(root);
    if (U.s) return TRUE;
    ua_close();
    return FALSE;
}
/* vai para a linha pos e espera a página parar; devolve em *pos onde parou de verdade */
static BOOL ua_seek(int *pos, int *M, RECT *rc) {
    int p = -1, m = -1, want = *pos, eq = 0, ask = 0;
    if (!ua_read(&p, &m, rc) || m <= 0) return FALSE;
    want = clampi(want, 0, m);
    /* pede sempre, mesmo que a leitura diga que já está lá: ela pode estar atrasada em relação à página */
    if (FAILED(IUIAutomationScrollPattern_SetScrollPercent(U.s, -1, want * 100.0 / m))) return FALSE;
    for (ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < 2500;) {
        int q = p, n = m;
        if (!pg_wait(40)) return FALSE;
        if (!ua_read(&p, &m, rc)) return FALSE;
        eq = p == q && m == n ? eq + 1 : 0;
        if (absi(p - want) <= 1) { if (eq >= 2) break; }
        else if (eq == 4 && ask < 3) { /* parado longe do pedido: o navegador às vezes perde um pedido feito logo após outro */
            ask++; eq = 0;
            if (FAILED(IUIAutomationScrollPattern_SetScrollPercent(U.s, -1, clampi(want, 0, m) * 100.0 / (m > 0 ? m : 1)))) return FALSE;
        } else if (eq >= 8) break;
    }
    *pos = p; *M = m;
    return TRUE;
}

typedef struct { Dib d; DWORD *h; } PgFrame;
static struct {
    BOOL busy, cancel, quit;
    RECT rc;                /* área em coordenadas da tela */
    float s;
    HWND target, tip;
    POINT cur;              /* onde a roda é girada: 35% da altura */
    HFONT font;
    WCHAR text[64];
    DWORD *px; int w, hgt, maxh; /* imagem emendada */
    BYTE *flag;
    BOOL ua;                /* rolagem por posição (UI Automation) em vez da roda do mouse */
    RECT el;                /* retângulo inteiro do elemento que rola; rc é a parte visível dele */
    Dib win;                /* foto da janela inteira, de onde sai cada quadro */
} P;

#ifdef CAPTURA_TESTS
static BOOL (*s_simGrab)(Dib *);
static void (*s_simWheel)(int);
static void (*s_simSeek)(int *, int *);
#endif

static BOOL pg_wait(DWORD ms) {
#ifdef CAPTURA_TESTS
    if (s_simGrab) return TRUE;
#endif
    ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) { P.cancel = P.quit = TRUE; PostQuitMessage((int)m.wParam); return FALSE; }
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (GetAsyncKeyState(VK_ESCAPE) < 0) P.cancel = TRUE;
        if (P.cancel) return FALSE;
        ULONGLONG now = GetTickCount64();
        if (now >= end) return TRUE;
        MsgWaitForMultipleObjects(0, NULL, FALSE, end - now < 30 ? (DWORD)(end - now) : 30, QS_ALLINPUT);
    }
}
static HWND root_at(POINT p) {
    HWND w = WindowFromPoint(p);
    return w ? GetAncestor(w, GA_ROOT) : NULL;
}
/* gira a roda n dentes (n > 0 desce). Posição e giro vão no mesmo lote; e só se a janela certa estiver ali */
static BOOL pg_wheel(int n) {
#ifdef CAPTURA_TESTS
    if (s_simWheel) { s_simWheel(n); return TRUE; }
#endif
    INPUT in[33];
    int k = clampi(absi(n), 1, 32);
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    while (GetAsyncKeyState(VK_CONTROL) < 0 || GetAsyncKeyState(VK_SHIFT) < 0 || GetAsyncKeyState(VK_MENU) < 0)
        if (!pg_wait(30)) return FALSE; /* Ctrl + roda seria zoom */
    if (vw <= 0 || vh <= 0 || root_at(P.cur) != P.target) return FALSE;
    memset(in, 0, sizeof in);
    in[0].type = INPUT_MOUSE;
    in[0].mi.dx = (LONG)((((LONGLONG)(P.cur.x - vx) << 16) + 32768) / vw);
    in[0].mi.dy = (LONG)((((LONGLONG)(P.cur.y - vy) << 16) + 32768) / vh);
    in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    for (int i = 1; i <= k; i++) {
        in[i].type = INPUT_MOUSE;
        in[i].mi.dwFlags = MOUSEEVENTF_WHEEL;
        in[i].mi.mouseData = (DWORD)(n > 0 ? -WHEEL_DELTA : WHEEL_DELTA);
    }
    SendInput((UINT)k + 1, in, sizeof(INPUT));
    return TRUE;
}

static void pg_hash(const Dib *d, DWORD *h) {
    int bar = clampi((int)(20 * P.s), 1, d->w / 4), body = d->w - bar;
    for (int y = 0; y < d->h; y++) {
        const DWORD *r = d->px + (SIZE_T)y * d->w;
        for (int s = 0; s < PG_N; s++) {
            int a = s < PG_N - 1 ? s * body / (PG_N - 1) : body, b = s < PG_N - 1 ? (s + 1) * body / (PG_N - 1) : d->w;
            DWORD first = r[a] & 0xFFFFFF, v = 0x811C9DC5, df = 0;
            for (int x = a; x < b; x++) {
                DWORD p = r[x] & 0xFFFFFF;
                v = (((v << 5) | (v >> 27)) ^ p) * 0x9E3779B1u;
                df |= p ^ first;
            }
            *h++ = (v & ~1u) | (df != 0); /* bit 0: o pedaço tem mais de uma cor */
        }
    }
}
static void pg_grab(PgFrame *f) {
#ifdef CAPTURA_TESTS
    if (s_simGrab) { s_simGrab(&f->d); pg_hash(&f->d, f->h); return; }
#endif
    HDC sdc = GetDC(NULL);
    BitBlt(f->d.dc, 0, 0, f->d.w, f->d.h, sdc, P.rc.left, P.rc.top, SRCCOPY);
    ReleaseDC(NULL, sdc);
    GdiFlush();
    pg_hash(&f->d, f->h);
}
/* captura até a tela parar de mexer (rolagem suave); animação que não para: desiste em 1,2 s */
static BOOL pg_settle(PgFrame *f, DWORD *tmp) {
    int n = f->d.h * PG_N;
    if (!pg_wait(120)) return FALSE;
    pg_grab(f);
    for (ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < 1200;) {
        int df = 0;
        memcpy(tmp, f->h, (SIZE_T)n * sizeof(DWORD));
        if (!pg_wait(60)) return FALSE;
        pg_grab(f);
        for (int i = 0; i < n; i++) df += tmp[i] != f->h[i];
        if (df <= n / 200) break;
    }
    return TRUE;
}

/* o pedaço tem conteúdo (mais de uma cor, ou diferente do pedaço de cima)? */
static BOOL pg_info(const DWORD *h, int y, int s) {
    return (h[y * PG_N + s] & 1) || (y && h[y * PG_N + s] != h[(y - 1) * PG_N + s]);
}
/* pedaço de cabeçalho, rodapé ou botão que não acompanha a rolagem */
static BOOL pg_fixed(const DWORD *h, int y, int s) {
    return (P.flag[y * PG_N + s] & (PF_STUCK | PF_MOVED)) == PF_STUCK && pg_info(h, y, s);
}
/* de a para b não há o que casar? Abaixo de y0, fora o que é fixo, nada com conteúdo ficou parado e tudo que
 * sobraria na tela depois de subir d linhas é vazio */
static BOOL pg_blank(const DWORD *a, const DWORD *b, int H, int y0, int d) {
    for (int y = y0 + 1; y < H; y++) for (int s = 0; s < PG_N - 1; s++) {
        int i = y * PG_N + s;
        if (!pg_info(a, y, s) || pg_fixed(a, y, s) || pg_fixed(a, y - 1, s)) continue;
        if (y > y0 + d || (pg_info(b, y, s) && a[i] == b[i])) return FALSE;
    }
    return TRUE;
}
/* quantas linhas o conteúdo subiu de a para b. 0 = parado; -1 = não casa. *same: nada mudou */
static int pg_match(const DWORD *a, const DWORD *b, int H, int expect, BOOL *same) {
    int stat = 0, tot = 0, best = 0, bd = 0, bok = 0, btot = 0, n = H * PG_N;
    for (int y = 0, i = 0; y < H; y++) for (int s = 0; s < PG_N; s++, i++) {
        BOOL ia = pg_info(a, y, s), ib = pg_info(b, y, s), ch = a[i] != b[i];
        P.flag[i] = s == PG_N - 1 ? 0 : (BYTE)((P.flag[i] & (PF_MOVED | PF_STUCK)) | (ch ? PF_CH | PF_MOVED : 0) | (ib ? PF_NEW : 0) | (ia ? PF_OLD : 0));
        if (s < PG_N - 1 && (ia || ib)) { tot++; stat += !ch; }
    }
    *same = stat == tot;
    for (int d = 1, lim = H - H / 8; d <= lim; d++) {
        int t = 0, ok = 0, sure = 0, k = d * PG_N;
        for (int i = 0; i + k < n; i++) {
            BYTE o = P.flag[i + k];
            if (!(P.flag[i] & PF_CH) || !((P.flag[i] & PF_NEW) | (o & PF_OLD))) continue;
            if ((o & (PF_OLD | PF_MOVED | PF_STUCK)) == (PF_OLD | PF_STUCK)) continue; /* a origem é fixa: não prova nada */
            t++;
            if (a[i + k] == b[i]) { ok++; sure += b[i] & 1; }
        }
        if (sure < 12) continue; /* pedaço de uma cor só casa em qualquer lugar: sozinho não prova nada */
        int sc = (int)((LONGLONG)ok * 10000 / (t + 10)) + (absi(d - expect) <= 2 ? 50 - 10 * absi(d - expect) : 0);
        if (sc > best) { best = sc; bd = d; bok = ok; btot = t; }
    }
    if (bd && bok * 2 >= btot) return bd;
    return stat * 5 >= tot * 4 ? 0 : -1;
}

/* põe na imagem final as linhas y0..H do quadro, cujo topo está na linha pos da página. FALSE: passou do teto */
static BOOL pg_put(const Dib *d, int pos, int y0) {
    int end = pos + d->h;
    BOOL fit = end <= P.maxh;
    if (!fit) end = P.maxh;
    if (end > P.hgt) {
        if (!VirtualAlloc(P.px, (SIZE_T)end * P.w * 4, MEM_COMMIT, PAGE_READWRITE)) return FALSE;
        P.hgt = end;
    }
    for (int y = pos + y0; y < end; y++) memcpy(P.px + (SIZE_T)y * P.w, d->px + (SIZE_T)(y - pos) * P.w, (SIZE_T)P.w * 4);
    return fit;
}

static void pg_progress(void) {
    wsprintfW(P.text, L"Página inteira: %d px  •  Esc para e mostra", P.hgt);
    if (P.tip) InvalidateRect(P.tip, NULL, FALSE);
}

static int pg_run(PgFrame *a, PgFrame *b, DWORD *tmp) {
    int H = a->d.h, cy = H * 35 / 100 + clampi((int)(60 * P.s), 1, H / 6);
    int pos = 0, expn = 0, notch = 1, pend = 0, still = 0;
    int top = 0, bot = 0;    /* maior cabeçalho e rodapé fixos já vistos */
    int real = 0, blanks = 0; /* última posição confirmada, e passos dados no vazio desde então */
    int room = H - cy - H / 6; /* passo máximo: a emenda fica abaixo do mouse e acima do sexto final da área */
    BOOL same, gap = FALSE;    /* gap: algum trecho entrou por estimativa, sem conteúdo que confirme */
    /* começa do alto da página */
    pg_grab(a);
    for (int i = 0, n = 0; i < 40 && n < 2; i++) {
        if (!pg_wheel(-32)) return P.cancel ? PG_CANCEL : PG_COVERED;
        if (!pg_settle(b, tmp)) return PG_CANCEL;
        n = pg_match(a->h, b->h, H, 0, &same) == 0 ? n + 1 : 0;
        PgFrame t = *a; *a = *b; *b = t;
    }
    memset(P.flag, 0, (SIZE_T)H * PG_N);
    if (!pg_put(&a->d, 0, 0)) return PG_ERR;
    for (;;) {
        pg_progress();
        if (!pg_wheel(notch)) return P.cancel ? PG_CANCEL : pos ? PG_COVERED : PG_ERR;
        pend += notch;
        if (!pg_settle(b, tmp)) return PG_CANCEL;
        int d = pg_match(a->h, b->h, H, expn * pend, &same);
        if (d <= 0) { /* parado ou sem casar: dá mais um tempo (página lenta) antes de decidir */
            if (!pg_wait(350)) return PG_CANCEL;
            if (!pg_settle(b, tmp)) return PG_CANCEL;
            d = pg_match(a->h, b->h, H, expn * pend, &same);
        }
        if (d <= 0 && expn && blanks < 40 && pg_blank(a->h, b->h, H, top, expn * pend)) {
            /* trecho vazio: não há o que casar, então vale o passo já medido. Se for só o fim da página, desfaz */
            d = expn * pend;
            blanks = same ? blanks + 1 : 0;
            gap = TRUE;
        } else if (d > 0) {
            blanks = 0;
        } else if (d < 0) {
            return pos ? PG_LOST : PG_ERR;
        } else if (++still < 3 && !blanks) {
            continue;
        } else {
            /* parou com algo ainda mexendo, ou sem nada abaixo do mouse: pode não ser o fim de verdade */
            if (!same || pg_blank(a->h, b->h, H, cy, 0)) gap = TRUE;
            break;
        }
        /* marca o que ficou igual no lugar e incoerente com a rolagem. T: fim do cabeçalho; F: altura do rodapé */
        int T = top, F = 0;
        for (int y = 0; y < H; y++) for (int s = 0; s < PG_N - 1; s++) {
            int i = y * PG_N + s, j = y < H / 2 ? i + d * PG_N : i - d * PG_N;
            if (!blanks && j >= 0 && j < H * PG_N && a->h[i] == b->h[i] && pg_info(b->h, y, s)
                && (y < H / 2 ? a->h[j] != b->h[i] : b->h[j] != a->h[i])) P.flag[i] |= PF_STUCK;
            if (!pg_fixed(b->h, y, s)) continue;
            if (y < H / 2) { if (y + 1 > T) T = y + 1; }
            else if (!F) F = H - y;
        }
        if (F < bot) F = bot;
        /* a emenda fica logo abaixo do mouse (onde há destaque de "hover"); só sobe por causa do rodapé se o
         * passo foi maior que o normal */
        int y0 = cy > T ? cy : T;
        if (d > room && y0 > H - F - d) y0 = H - F - d;
        if (y0 < T) y0 = T;
        if (T > top) top = T;
        if (F > bot) bot = F;
        if (!still && d / pend > expn) expn = d / pend;
        if (expn > room) return PG_SMALL; /* um dente da roda já passa do que dá para emendar */
        pos += d;
        if (!blanks) real = pos;
        if (!pg_put(&b->d, pos, y0)) return PG_LIMIT;
        pend = still = 0;
        if (expn) notch = clampi(room / expn, 1, 16);
        PgFrame t = *a; *a = *b; *b = t;
    }
    if (blanks) { /* os passos no vazio não aconteceram: a página tinha acabado */
        P.hgt = real + H;
        pg_put(&a->d, real, cy > top ? cy : top);
    }
    return !pos ? PG_NOSCROLL : gap ? PG_GAP : PG_END;
}

/* ---- emenda por posição: a rolagem diz onde cada quadro começa; os pixels só conferem */
#define UA_BARMAX 64
static struct { int w, bad[UA_BARMAX]; BYTE text[UA_BARMAX]; } B; /* colunas da direita que podem ser barra de rolagem */

/* foto da janela (mesmo coberta por outra), recortada na área que rola */
static BOOL ua_grab(PgFrame *f) {
#ifdef CAPTURA_TESTS
    if (s_simGrab) { s_simGrab(&f->d); pg_hash(&f->d, f->h); return TRUE; }
#endif
    RECT wr;
    DWORD any = 0;
    if (!GetWindowRect(P.target, &wr) || IsIconic(P.target) || IsHungAppWindow(P.target)) return FALSE;
    if (wr.right - wr.left != P.win.w || wr.bottom - wr.top != P.win.h) return FALSE; /* a janela mudou de tamanho */
    int x = P.rc.left - wr.left, y = P.rc.top - wr.top;
    if (x < 0 || y < 0 || x + f->d.w > P.win.w || y + f->d.h > P.win.h) return FALSE;
    BOOL ok = PrintWindow(P.target, P.win.dc, 2 /* PW_RENDERFULLCONTENT */);
    GdiFlush();
    for (int i = 0; ok && i < f->d.h; i++) {
        const DWORD *s = P.win.px + (SIZE_T)(y + i) * P.win.w + x;
        DWORD *t = f->d.px + (SIZE_T)i * f->d.w;
        for (int j = 0; j < f->d.w; j++) any |= t[j] = s[j] & 0xFFFFFF;
    }
    if (!any) { pg_grab(f); return TRUE; } /* alguma placa de vídeo devolve tudo preto: copia da tela */
    pg_hash(&f->d, f->h);
    return TRUE;
}
/* rola até *pos; a área tem de continuar do mesmo tamanho (a janela pode até andar) */
static BOOL ua_goto(int *pos, int *M) {
#ifdef CAPTURA_TESTS
    if (s_simSeek) { s_simSeek(pos, M); return !P.cancel; }
#endif
    RECT r;
    if (!ua_seek(pos, M, &r)) return FALSE;
    if (r.right - r.left != P.el.right - P.el.left || r.bottom - r.top != P.el.bottom - P.el.top) return FALSE;
    OffsetRect(&P.rc, r.left - P.el.left, r.top - P.el.top);
    P.el = r;
    return TRUE;
}
/* posição agora, sem rolar */
static BOOL ua_where(int *pos, int *M) {
#ifdef CAPTURA_TESTS
    if (s_simSeek) { *pos = -1; s_simSeek(pos, M); return TRUE; }
#endif
    RECT r;
    return ua_read(pos, M, &r);
}
/* Página pesada informa a posição com atraso: a lida pode ser a de um pedido anterior. Quando ela não bate com a
 * pedida (want), os pixels decidem entre as duas, e espera-se um pouco se nenhuma se confirma. Devolve em *np */
static BOOL ua_confirm(PgFrame *a, PgFrame *b, int pos, int want, int *np, int *M, BOOL *gap) {
    int H = a->d.h, m = 0;
    BOOL same = FALSE;
    for (int k = 0; k < 5 && absi(*np - want) > 1; k++) {
        if (k) {
            if (!pg_wait(300)) return TRUE;
            if (!ua_where(np, M) || !ua_grab(b)) return FALSE;
            if (absi(*np - want) <= 1) return TRUE;
        }
        m = pg_match(a->h, b->h, H, want - pos, &same);
        if (m > 0 && absi(m - (want - pos)) <= 1) { *np = pos + m; return TRUE; }
        if (k && m > 0 && m == *np - pos) return TRUE;      /* parou noutro lugar, e é o que ela diz */
        if (k && same && *np <= pos) return TRUE;           /* não saiu do lugar */
        if (k && *np - pos >= H) return TRUE;               /* saltou uma tela: não há o que comparar */
    }
    if (absi(*np - want) <= 1) return TRUE;
    *gap = TRUE;
    if (m > 0) *np = pos + m;
    else if (!same) *np = want;
    return TRUE;
}
static BOOL memdiff(const DWORD *a, const DWORD *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return TRUE; return FALSE; }
/* marca o que ficou igual no lugar e incoerente com a rolagem de d linhas; mede cabeçalho (*T) e rodapé (*F) fixos.
 * Faixa com parte fixa também no meio da tela é coluna lateral: não entra na medida. Devolve se há uma */
static BOOL ua_fixed(const DWORD *a, const DWORD *b, int H, int d, int *T, int *F) {
    BOOL side = FALSE;
    *T = *F = 0;
    for (int s = 0; s < PG_N - 1; s++) {
        int mid = 0, t = 0, f = 0;
        for (int y = 0; y < H; y++) {
            int i = y * PG_N + s, j = y < H / 2 ? i + d * PG_N : i - d * PG_N;
            if (j >= 0 && j < H * PG_N && a[i] == b[i] && (b[i] & 1) && (y < H / 2 ? a[j] != b[i] : b[j] != a[i])) P.flag[i] |= PF_STUCK;
            if (!pg_fixed(b, y, s)) continue;
            if (y > H * 35 / 100 && y < H * 65 / 100) mid++;
            if (y < H / 2) t = y + 1; else if (!f) f = H - y;
        }
        if (mid >= 4) { side = TRUE; continue; }
        if (t > *T) *T = t;
        if (f > *F) *F = f;
    }
    /* a margem lisa da barra não prova nada sozinha: estica enquanto a linha toda estiver igual nos dois quadros */
    for (int n = H / 10; *T && n && *T < H && !memdiff(a + *T * PG_N, b + *T * PG_N, PG_N - 1); n--) ++*T;
    for (int n = H / 10; *F && n && *F < H && !memdiff(a + (H - *F - 1) * PG_N, b + (H - *F - 1) * PG_N, PG_N - 1); n--) ++*F;
    return side;
}
/* pedaços com conteúdo de b[y0..y1) que não batem com a deslocado de d, fora o que é fixo. *tot: quantos havia */
static int ua_diff(const DWORD *a, const DWORD *b, int d, int y0, int y1, int *tot) {
    int bad = 0;
    *tot = 0;
    for (int y = y0; y < y1; y++) for (int s = 0; s < PG_N - 1; s++) {
        int i = y * PG_N + s, k = i + d * PG_N;
        if (!pg_info(b, y, s) && !pg_info(a, y + d, s)) continue;
        if (pg_fixed(b, y, s) || pg_fixed(a, y + d, s)) continue;
        (*tot)++;
        bad += a[k] != b[i];
    }
    return bad;
}
/* colunas da direita: linha em que elas não acompanham a rolagem e o vizinho acompanha é sinal de barra de rolagem */
static void ua_barcheck(const Dib *a, const Dib *b, int d, int y0, int y1) {
    int W = a->w, x0 = W - B.w;
    for (int y = y0 > 1 ? y0 : 1; y < y1; y++) {
        const DWORD *p = a->px + (SIZE_T)(y + d) * W, *q = b->px + (SIZE_T)y * W;
        BOOL ok = TRUE;
        for (int x = x0 - 3 * B.w; ok && x < x0; x++) ok = !((p[x] ^ q[x]) & 0xFFFFFF);
        for (int x = x0; ok && x < W; x++) {
            if ((p[x] ^ q[x]) & 0xFFFFFF) B.bad[x - x0]++;
            else if ((q[x] ^ q[x - W]) & 0xFFFFFF) B.text[x - x0] = 1;
        }
    }
}
/* tira a barra de rolagem da imagem pronta. Coluna com conteúdo à esquerda da parte que se mexe fica */
static void ua_barcut(void) {
    int first = -1, cut = 0, n = 0;
    for (int i = 0; i < B.w; i++) if (B.bad[i] >= 4) { n++; if (first < 0) first = i; }
    if (first < 0) return;
    if (n < 3 && first >= B.w - 2) cut = first; /* escala quebrada: só a última coluna, meio fora da página, sai suja */
    else for (int i = 0; i < first; i++) if (B.text[i]) cut = i + 1;
    int nw = P.w - B.w + cut;
    for (int y = 1; y < P.hgt; y++) memmove(P.px + (SIZE_T)y * nw, P.px + (SIZE_T)y * P.w, (SIZE_T)nw * 4);
    P.w = nw;
}

static int pg_run_ua(PgFrame *a, PgFrame *b) {
    int H = a->d.h, pos = 0, M = 0, img = 0, tries = 0, ends = 0, step = H * 6 / 10, steps = 0, sides = 0, back = 0;
    BOOL gap = FALSE, same;
    memset(&B, 0, sizeof B);
    B.w = clampi((int)(15 * P.s + 0.999f), 1, UA_BARMAX);
    /* passada de ida: acorda imagens preguiçosas e animações de entrada. Não persegue página que cresce */
    if (!ua_goto(&pos, &M)) return P.cancel ? PG_CANCEL : PG_ERR;
    if (M < 1) return PG_NOSCROLL;
    for (int p = H * 9 / 10, end = M < PG_MAXH ? M : PG_MAXH; ; p += H * 9 / 10) {
        int q = p < end ? p : end, m;
#ifdef CAPTURA_TESTS
        if (s_simSeek) s_simSeek(&q, &m); else
#endif
        {
            RECT r;
            int now;
            if (!ua_read(&now, &m, &r)) return PG_ERR;
            if (m > 0) IUIAutomationScrollPattern_SetScrollPercent(U.s, -1, clampi(q, 0, m) * 100.0 / m);
        }
        if (!pg_wait(60)) return PG_CANCEL;
        if (p >= end) break;
    }
    if (!pg_wait(250)) return PG_CANCEL;
    for (int k = 0; k < 4; k++) { /* volta ao alto, com uma segunda leitura para confirmar */
        pos = 0;
        if (!ua_goto(&pos, &M)) return P.cancel ? PG_CANCEL : PG_ERR;
        if (k && !pos) break;
        if (!pg_wait(150)) return PG_CANCEL;
    }
    for (int k = 0; k < 3; k++) { /* 1o quadro: não há com o que conferir, então espera dois iguais */
        PgFrame t = *a; *a = *b; *b = t;
        if (!ua_grab(a)) return PG_ERR;
        int df = 0;
        for (int i = 0; k && i < H * PG_N; i++) df += a->h[i] != b->h[i];
        if (k && !df) break;
        if (!pg_wait(120)) return PG_CANCEL;
    }
    if (pos) gap = TRUE; /* não voltou ao alto */
    if (!pg_put(&a->d, 0, 0)) return PG_ERR;
    for (;;) {
        BOOL doubt = FALSE; /* só conta se este quadro entrar na imagem */
        int np = pos, want, d, T, F, strip, y0, yf, tot, ftot, bad, fbad, e;
        pg_progress();
        if (pos >= M - 1) { /* fim? espera um pouco: a página pode crescer ao chegar aqui */
            if (ends++ >= 2) break;
            if (!pg_wait(250)) return PG_CANCEL;
            if (!ua_goto(&np, &M)) return P.cancel ? PG_CANCEL : PG_LOST;
            continue;
        }
        ends = 0;
        want = pos + step + (tries > 1 ? (tries - 1) * (H * 2 / 5) : 0);
        if (want > M) want = M;
        np = want;
        if (!ua_goto(&np, &M)) return P.cancel ? PG_CANCEL : PG_LOST;
        if (!ua_grab(b) || !ua_confirm(a, b, pos, want, &np, &M, &doubt)) return PG_LOST;
        if (P.cancel) return PG_CANCEL;
        d = np - pos;
        if (d <= 0) {
            if (pos >= M - 1) continue;
            if (++tries >= 4) return PG_LOST;
            if (!pg_wait(300)) return PG_CANCEL;
            continue;
        }
        tries = 0;
        if (d > H && back < 3) { back++; continue; } /* saltou mais que uma tela: tenta de novo */
        if (d >= H) { /* a página só para de tela em tela: borda com borda */
            gap |= doubt || d > H;
            img += d;
            if (!pg_put(&b->d, img, 0)) return PG_LIMIT;
            pos = np;
            PgFrame t = *a; *a = *b; *b = t;
            continue;
        }
        e = d; /* quanto a imagem andou: igual à rolagem, a não ser que a página tenha se rearrumado */
        for (int k = 0; ; k++) {
            int m = pg_match(a->h, b->h, H, d, &same);
            BOOL side = ua_fixed(a->h, b->h, H, d, &T, &F);
            if (!k) { steps++; sides += side; }
            strip = F + H / 12 > H / 8 ? F + H / 12 : H / 8;
            y0 = H - d - strip; if (y0 < 0) y0 = 0;
            yf = T > H / 8 ? T : H / 8 < H - d - F ? H / 8 : T;
            bad = ua_diff(a->h, b->h, d, y0 > T ? y0 : T, H - d - F, &tot);
            fbad = ua_diff(a->h, b->h, d, yf, H - d - F, &ftot);
            if (!bad && !same && fbad * 2 <= ftot) break;
            if (!k) { /* a tela pode não ter atualizado ainda, ou algo estava se mexendo */
                if (!pg_wait(300)) return PG_CANCEL;
                if (!ua_grab(b)) return PG_LOST;
                continue;
            }
            if (m > 0 && m != d && (bad * 2 > tot || fbad * 2 > ftot)) {
                int mt, mb = ua_diff(a->h, b->h, m, H / 8 < H - m - F ? H / 8 : 0, H - m - F, &mt);
                if (mt && mb * 4 < mt) { e = m; break; }
            }
            if (bad * 50 > tot) doubt = TRUE;
            break;
        }
        y0 = H - e - strip;
        if (y0 < T) {
            /* o cabeçalho fixo entraria na emenda: volta e anda menos */
            int less = H - strip - T;
            if (less < H / 5) less = H / 5;
            if (d > less && back < 3) { step = less; back++; continue; }
            if (T) gap = TRUE;
            if (y0 < 0) y0 = 0;
        }
        back = 0;
        if (e == d) {
            int edge = (int)(10 * P.s); /* o canto arredondado da janela não é barra */
            ua_barcheck(&a->d, &b->d, d, T > yf ? T : yf, H - d - (F > edge ? F : edge));
        }
        gap |= doubt;
        img += e; pos = np;
        if (!pg_put(&b->d, img, y0)) return PG_LIMIT;
        PgFrame t = *a; *a = *b; *b = t;
    }
    return gap || sides * 2 > steps ? PG_GAP : PG_END; /* menu lateral fixo sai repetido: avisa */
}

static void page_free(void) {
    if (P.px) VirtualFree(P.px, 0, MEM_RELEASE);
    P.px = NULL; P.hgt = 0;
}
/* captura a página da área P.rc; a imagem fica em P.px (w x hgt) */
static int page_grab(void) {
    PgFrame a, b;
    DWORD *tmp;
    int r = PG_ERR, W = P.rc.right - P.rc.left, H = P.rc.bottom - P.rc.top;
    if (W < 64 || H < (int)(160 * P.s)) return PG_SMALL; /* menos que isso não sobra sobreposição para emendar */
    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    SIZE_T n = (SIZE_T)H * PG_N, lim = PG_MAXB / ((SIZE_T)W * 4);
    P.w = W; P.hgt = 0;
    P.maxh = lim < PG_MAXH ? (int)lim : PG_MAXH;
    P.px = (DWORD *)VirtualAlloc(NULL, (SIZE_T)P.maxh * W * 4, MEM_RESERVE, PAGE_READWRITE);
    a.h = (DWORD *)xalloc(n * sizeof(DWORD)); b.h = (DWORD *)xalloc(n * sizeof(DWORD));
    tmp = (DWORD *)xalloc(n * sizeof(DWORD)); P.flag = (BYTE *)xalloc(n);
    if (P.px && H <= P.maxh && a.h && b.h && tmp && P.flag && dib_create(&a.d, W, H) && dib_create(&b.d, W, H))
        r = P.ua ? pg_run_ua(&a, &b) : pg_run(&a, &b, tmp);
    if (P.ua) ua_barcut();
    dib_free(&a.d); dib_free(&b.d);
    xfree(a.h); xfree(b.h); xfree(tmp); xfree(P.flag);
    P.flag = NULL;
    for (SIZE_T i = 0, m = (SIZE_T)P.w * P.hgt; i < m; i++) P.px[i] |= 0xFF000000;
    return r;
}

/* abre a rolagem da janela w e prepara P para page_grab. FALSE: nada que role foi encontrado */
static BOOL page_ua_open(HWND w) {
    int pos, M;
    RECT wr;
    P.target = w;
    P.s = GetDpiForWindow(w) / 96.f;
    if (P.s < 0.5f) P.s = 1.f;
    if (!ua_open(w)) return FALSE;
    if (!ua_read(&pos, &M, &P.el) || M < 1 || !GetWindowRect(w, &wr) || !IntersectRect(&P.rc, &P.el, &wr)
        || !dib_create(&P.win, wr.right - wr.left, wr.bottom - wr.top)) { ua_close(); return FALSE; }
    P.ua = TRUE;
    return TRUE;
}
/* captura por posição e devolve a página ao lugar onde estava */
static int page_ua_grab(void) {
    int pos = 0, M = 0;
    RECT r;
    ua_read(&pos, &M, &r);
    int res = page_grab();
    if (ua_read(&(int){ 0 }, &M, &r) && M > 0) IUIAutomationScrollPattern_SetScrollPercent(U.s, -1, clampi(pos, 0, M) * 100.0 / M);
    dib_free(&P.win);
    ua_close();
    P.ua = FALSE;
    return res;
}

static LRESULT CALLBACK PageTipProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(h, &ps);
        GetClientRect(h, &r);
        fill(dc, &r, RGB(32, 32, 32));
        HGDIOBJ of = SelectObject(dc, P.font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, P.text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
/* aviso de andamento: não recebe mouse nem foco e não sai na captura (fora da área, ou excluído dela) */
static void page_tip_open(void) {
    int w = (int)(290 * P.s), h = (int)(26 * P.s), g = (int)(6 * P.s);
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint(P.cur, MONITOR_DEFAULTTONEAREST), &mi);
    int x = clampi(P.rc.left, mi.rcMonitor.left, mi.rcMonitor.right - w), y = P.rc.top - h - g;
    BOOL inside = FALSE;
    if (y < mi.rcMonitor.top) y = P.rc.bottom + g;
    if (y + h > mi.rcMonitor.bottom) { y = P.rc.top + g; inside = TRUE; }
    P.font = mkfont((int)(13 * P.s + 0.5f), FW_NORMAL, L"Segoe UI", CLEARTYPE_QUALITY);
    P.tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                            TIP_CLASS, L"Captura", WS_POPUP, x, y, w, h, NULL, NULL, g_inst, NULL);
    if (!P.tip) return;
    SetLayeredWindowAttributes(P.tip, 0, 235, LWA_ALPHA);
    BOOL hidden = SetWindowDisplayAffinity(P.tip, 0x11 /* WDA_EXCLUDEFROMCAPTURE, Windows 10 2004+ */);
    if (inside && !hidden) return; /* Windows antigo e sem lugar fora da área: fica sem aviso */
    pg_progress();
    ShowWindow(P.tip, SW_SHOWNOACTIVATE);
}

static POINT mouse_pt(LPARAM lp) { /* na janela */
    POINT p = { (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
    p.x = clampi(p.x, 0, O.W);
    p.y = clampi(p.y, 0, O.H);
    return p;
}

/* ------------------------------------------------------------------ modo página: o editor da imagem comprida */
/* rola até (dx, dy), com uma margem em volta; imagem menor que a janela fica centralizada */
static void page_scroll(int dx, int dy) {
    int uw = page_uw(), uh = page_uh(), w = O.base.w, h = O.base.h, m = S(12);
    dx = w + 2 * m <= uw ? -(uw - w) / 2 : clampi(dx, -m, w + m - uw);
    dy = h + 2 * m <= uh ? -(uh - h) / 2 : clampi(dy, -m, h + m - uh);
    BOOL moved = dx != O.dx || dy != O.dy;
    O.dx = dx; O.dy = dy;
    if (!O.hwnd) return;
    SCROLLINFO si = { sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS, -m, h + m - 1, (UINT)uh, dy, 0 };
    SetScrollInfo(O.hwnd, SB_VERT, &si, TRUE);
    si.nMax = w + m - 1; si.nPage = (UINT)uw; si.nPos = dx;
    SetScrollInfo(O.hwnd, SB_HORZ, &si, TRUE);
    if (moved) { InvalidateRect(O.hwnd, NULL, FALSE); redraw(); UpdateWindow(O.hwnd); }
}
static void page_note(const WCHAR *t) { lstrcpynW(O.noteText, t, 160); redraw(); }
/* Esc e o botão de fechar: primeiro desfaz o recorte (só o Esc), depois avisa, e só então fecha */
static void page_leave(BOOL key) {
    if (key && !sel_full()) { page_select_all(); redraw(); return; }
    if (O.leaving) { overlay_close(); return; }
    O.leaving = TRUE;
    page_note(key ? L"Esc de novo fecha sem salvar" : L"Clique de novo para fechar sem salvar");
}
/* arrastando junto à borda: quanto rolar */
static POINT page_edge(void) {
    POINT p = mouse_pt(O.last), v = { 0, 0 };
    int e = S(28);
    if (p.y < e) v.y = p.y - e; else if (p.y > O.H - e) v.y = p.y - (O.H - e);
    if (p.x < e) v.x = p.x - e; else if (p.x > O.W - e) v.x = p.x - (O.W - e);
    v.x *= 3; v.y *= 3;
    return v;
}
static void page_bar(int bar, WPARAM wp) {
    SCROLLINFO si;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si; si.fMask = SIF_ALL;
    GetScrollInfo(O.hwnd, bar, &si);
    int p = bar == SB_VERT ? O.dy : O.dx;
    switch (LOWORD(wp)) { /* na barra horizontal os códigos têm os mesmos valores */
    case SB_LINEUP: p -= S(60); break;
    case SB_LINEDOWN: p += S(60); break;
    case SB_PAGEUP: p -= (int)si.nPage * 9 / 10; break;
    case SB_PAGEDOWN: p += (int)si.nPage * 9 / 10; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: p = si.nTrackPos; break;
    case SB_TOP: p = si.nMin; break;
    case SB_BOTTOM: p = si.nMax; break;
    default: return;
    }
    if (bar == SB_VERT) page_scroll(O.dx, p); else page_scroll(p, O.dy);
}
/* recebe a posse da imagem (P.px) e prepara o editor para uma janela de ww x wh */
static BOOL page_edit_init(int ww, int wh) {
    overlay_free();
    O.page = TRUE;
    O.base.px = P.px; O.base.w = P.w; O.base.h = P.hgt;
    P.px = NULL; P.hgt = 0;
    O.s = P.s;
    O.W = ww; O.H = wh;
    O.nmon = 1;
    SetRect(&O.mon[0], 0, 0, ww, wh);
    O.gx = O.gy = O.hover = -1;
    if (!dib_create(&O.back, ww, BANDH)) { overlay_free(); return FALSE; }
    overlay_fonts();
    page_select_all();
    page_scroll(-S(12), -S(12));
    return TRUE;
}
static BOOL page_edit_open(const WCHAR *note) {
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromRect(&P.rc, MONITOR_DEFAULTTONEAREST), &mi);
    RECT r = mi.rcWork;
    if (!page_edit_init(r.right - r.left, r.bottom - r.top)) return FALSE;
    lstrcpynW(O.noteText, note, 160);
    HWND h = CreateWindowExW(WS_EX_APPWINDOW, OVL_CLASS, L"Captura: página inteira", WS_POPUP | WS_VSCROLL | WS_HSCROLL,
                             r.left, r.top, O.W, O.H, NULL, NULL, g_inst, NULL);
    if (!h) { overlay_free(); return FALSE; }
    O.hwnd = h;
    page_scroll(O.dx, O.dy);           /* mostra ou esconde as barras de rolagem */
    SendMessageW(h, WM_SIZE, 0, 0);    /* e acerta O.W e O.H com o que sobrou */
    ShowWindow(h, SW_SHOW);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); /* vem para a frente mesmo sem ter o foco */
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(h);
    SetFocus(h);
    UpdateWindow(h);
    return TRUE;
}

/* ------------------------------------------------------------------ página inteira: do pedido ao editor */
static void page_begin(void) {
    P.busy = TRUE; P.cancel = P.quit = FALSE;
    RegisterHotKey(g_main, HK_ESC, 0, VK_ESCAPE); /* durante a rolagem o Esc não chega ao outro programa */
}
/* fecha o aviso de andamento e abre o resultado no editor, mesmo incompleto: quem decide o que fazer é o usuário */
static void page_finish(int r) {
    static const WCHAR *const NOTE[] = {
        L"Arraste para recortar  •  Ctrl+S salva  •  Ctrl+C copia  •  Esc fecha",        /* PG_END */
        L"Parou no limite de tamanho: o resto da página ficou de fora",                  /* PG_LIMIT */
        L"Parou antes do fim: a página ou a janela mudou",                               /* PG_LOST */
        L"Parou antes do fim: outra janela cobriu a área",                               /* PG_COVERED */
        L"Confira as emendas: há parte fixa, animada ou que não deu para conferir",      /* PG_GAP */
        L"Interrompida: só até onde já tinha capturado",                                 /* PG_CANCEL */
    };
    UnregisterHotKey(g_main, HK_ESC);
    if (P.tip) DestroyWindow(P.tip);
    if (P.font) DeleteObject(P.font);
    P.tip = NULL; P.font = NULL;
    P.busy = FALSE;
    if (P.quit) {
        page_free();
    } else if (r <= PG_CANCEL && P.hgt) {
        if (!page_edit_open(NOTE[r])) {
            page_free();
            MessageBoxW(NULL, L"Não foi possível abrir o editor da página (falta memória).", L"Captura", MB_ICONERROR | MB_TOPMOST);
        }
    } else {
        page_free();
        if (r == PG_NOSCROLL)
            MessageBoxW(NULL, L"Esta área não rola.\n\nSelecione a parte da janela que rola e tente de novo. Programas abertos como administrador não aceitam a rolagem.",
                        L"Captura", MB_ICONINFORMATION | MB_TOPMOST);
        else if (r == PG_SMALL)
            MessageBoxW(NULL, L"Área pequena demais para a página inteira. Use uma janela ou área mais alta.", L"Captura", MB_ICONINFORMATION | MB_TOPMOST);
        else if (r != PG_CANCEL)
            MessageBoxW(NULL, L"Não deu para capturar a página desta janela.", L"Captura", MB_ICONINFORMATION | MB_TOPMOST);
    }
    trim();
}
/* método antigo, para o que não oferece UI Automation: gira a roda do mouse sobre a área P.rc */
static void page_wheel(void) {
    POINT old;
    if (P.busy || O.hwnd) return;
    GetCursorPos(&old);
    page_begin();
    page_tip_open();
    int r = page_grab();
    SetCursorPos(old.x, old.y);
    page_finish(r);
}
/* página da janela w, por posição. Sem rolagem que se ache: abre a captura normal com a dica */
static void page_window(HWND w) {
    WCHAR cls[24];
    if (P.busy) return;
    if (O.hwnd) { SetForegroundWindow(O.hwnd); return; }
    w = w ? GetAncestor(w, GA_ROOT) : NULL;
    cls[0] = 0;
    if (w) GetClassNameW(w, cls, 24);
    page_begin();
    if (w && w != g_main && !IsIconic(w) && lstrcmpW(cls, L"Progman") && lstrcmpW(cls, L"WorkerW") && lstrcmpW(cls, L"Shell_TrayWnd")
        && page_ua_open(w)) {
        P.cur.x = (P.rc.left + P.rc.right) / 2; P.cur.y = (P.rc.top + P.rc.bottom) / 2;
        page_tip_open();
        page_finish(page_ua_grab());
        return;
    }
    UnregisterHotKey(g_main, HK_ESC);
    P.busy = FALSE;
    if (P.cancel) { trim(); return; }
    overlay_open();
    if (!O.hwnd) return;
    POINT c;
    GetCursorPos(&c);
    c.x -= O.vx; c.y -= O.vy;
    O.noteMon = mon_of(c);
    lstrcpynW(O.noteText, L"Não achei o que rola nesta janela. Selecione a parte que rola e aperte I", 160);
    redraw();
}
/* janela de navegador mais à frente (o menu da bandeja tira o foco dela) */
static BOOL CALLBACK enum_browser(HWND w, LPARAM lp) {
    static const WCHAR *const EXE[] = { L"\\chrome.exe", L"\\brave.exe", L"\\msedge.exe", L"\\firefox.exe", L"\\opera.exe", L"\\vivaldi.exe" };
    WCHAR p[MAX_PATH];
    RECT r;
    DWORD pid = 0, n = MAX_PATH;
    if (!IsWindowVisible(w) || IsIconic(w) || !GetWindowTextLengthW(w) || (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
    if (!GetWindowRect(w, &r) || r.right - r.left < 300 || r.bottom - r.top < 300) return TRUE;
    GetWindowThreadProcessId(w, &pid);
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return TRUE;
    BOOL ok = QueryFullProcessImageNameW(h, 0, p, &n);
    CloseHandle(h);
    for (int i = 0; ok && i < (int)(sizeof EXE / sizeof EXE[0]); i++)
        if (ends_with_i(p, EXE[i])) { *(HWND *)lp = w; return FALSE; }
    return TRUE;
}
static void page_browser(void) {
    HWND w = NULL;
    EnumWindows(enum_browser, (LPARAM)&w);
    if (w) page_window(w);
    else MessageBoxW(NULL, L"Nenhuma janela de navegador aberta na tela.", L"Captura", MB_ICONINFORMATION | MB_TOPMOST);
}
/* tecla I ou botão da folha. Com área: roda do mouse naquela área. Sem área: página da janela sob o mouse.
 * Começa depois que a janela da captura fechar */
static void do_page(void) {
    if (P.busy || O.page) return;
    text_commit();
    BOOL area = O.hasSel;
    if (area) {
        P.rc = O.sel;
        OffsetRect(&P.rc, O.vx, O.vy);
        P.s = O.s;
        P.cur.x = (P.rc.left + P.rc.right) / 2;
        P.cur.y = P.rc.top + (P.rc.bottom - P.rc.top) * 35 / 100;
    } else {
        GetCursorPos(&P.cur);
    }
    ShowWindow(O.hwnd, SW_HIDE);
    P.target = root_at(P.cur);
    if (area && P.target) SetForegroundWindow(P.target);
    overlay_close();
    PostMessageW(g_main, WM_DOPAGE, !area, (LPARAM)P.target);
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
    case B_PAGE: do_page(); break;
    case B_QSAVE: do_quicksave(); break;
    case B_SAVE: do_saveas(); break;
    case B_COPY: do_copy(); break;
    case B_CLOSE: if (O.page) page_leave(FALSE); else overlay_close(); break;
    default: set_tool(b); break;
    }
}

static int hit_button(POINT p) {
    if (!O.hasSel && !O.page) return -1;
    for (int k = 0; k < NV + NH; k++) {
        int id = k < NV ? TOOLS_V[k] : ACT(k - NV);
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
    case WM_SIZE:
        if (O.page && O.hwnd) {
            RECT r;
            GetClientRect(h, &r);
            O.W = r.right; O.H = r.bottom;
            SetRect(&O.mon[0], 0, 0, O.W, O.H);
            page_scroll(O.dx, O.dy);
            InvalidateRect(h, NULL, FALSE);
            redraw();
        }
        return 0;
    case WM_VSCROLL: page_bar(SB_VERT, wp); return 0;
    case WM_HSCROLL: page_bar(SB_HORZ, wp); return 0;
    case WM_TIMER: { /* modo página: rola sozinho enquanto se arrasta junto à borda */
        POINT v = page_edge();
        if (O.mode == M_IDLE || (!v.x && !v.y)) { KillTimer(h, 1); return 0; }
        page_scroll(O.dx + v.x, O.dy + v.y);
        OverlayProc(h, WM_MOUSEMOVE, 0, O.last);
        return 0;
    }
    case WM_SETCURSOR: {
        if (O.page && LOWORD(lp) != HTCLIENT) break; /* barras de rolagem */
        static const LPCWSTR HC[8] = { IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE,
                                       IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE };
        POINT p; LPCWSTR c = IDC_CROSS; int hh;
        GetCursorPos(&p); ScreenToClient(h, &p);
        if (O.mode == M_MOVING) c = IDC_SIZEALL;
        else if (O.mode == M_RESIZING) c = HC[O.handle];
        else if (O.mode == M_IDLE && O.hasSel) {
            if (hit_button(p) > 0 || (O.showPalette && PtInRect(&O.pal, p))) c = IDC_HAND;
            else if ((hh = hit_handle(p)) >= 0) c = HC[hh];
            else if (PtInRect(&O.sel, to_img(p))) c = O.tool == T_NONE ? (O.page && sel_full() ? IDC_CROSS : IDC_SIZEALL) : O.tool == T_TEXT ? IDC_IBEAM : IDC_CROSS;
        }
        SetCursor(LoadCursorW(NULL, c));
        return TRUE;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT p = mouse_pt(lp), q = to_img(p); /* p: na janela; q: na imagem */
        if (m == WM_LBUTTONDBLCLK && O.hasSel && O.tool == T_NONE && PtInRect(&O.sel, q) && !in_ui(p)) {
            do_copy();
            return 0;
        }
        if (O.noteText[0] && !(O.page && hit_button(p) == B_CLOSE)) { O.leaving = FALSE; O.noteText[0] = 0; redraw(); }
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
                O.mode = M_RESIZING; O.handle = hh; O.anchor = q; O.selStart = O.sel;
                SetCapture(h);
                return 0;
            }
            if (O.tool != T_NONE) {
                if (PtInRect(&O.sel, q)) begin_shape(h, q);
                return 0;
            }
            if (PtInRect(&O.sel, q) && !(O.page && sel_full())) {
                O.mode = M_MOVING; O.anchor = q; O.selStart = O.sel;
                SetCapture(h);
                return 0;
            }
        }
        O.press = q;
        O.gx = O.gy = -1;
        O.hasSel = 0; O.hover = -1; O.mode = M_SELECTING; O.anchor = q;
        SetRect(&O.sel, q.x, q.y, q.x, q.y);
        SetCapture(h);
        redraw();
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT w0 = mouse_pt(lp), p = to_img(w0);
        O.last = lp;
        if (O.page && O.mode != M_IDLE && h) {
            POINT v = page_edge();
            if (v.x || v.y) SetTimer(h, 1, 30, NULL);
        }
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
                int b = hit_button(w0);
                if (b != O.hover) { O.hover = b; redraw(); }
            }
        }
        return 0;
    }
    case WM_LBUTTONUP:
        O.gx = O.gy = -1;
        if (O.mode == M_SELECTING) {
            O.hasSel = O.sel.right - O.sel.left >= 3 && O.sel.bottom - O.sel.top >= 3;
            if (!O.hasSel) { SetRectEmpty(&O.sel); if (O.page) page_select_all(); }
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
        else if (O.page) { if (O.mode == M_IDLE) { page_select_all(); redraw(); } }
        else if (O.mode == M_IDLE && O.hasSel) clear_selection();
        else if (O.mode == M_IDLE) overlay_close();
        return 0;
    case WM_MOUSEWHEEL:
        if (O.page && !(LOWORD(wp) & MK_CONTROL)) {
            int n = -(short)HIWORD(wp) * S(120) / WHEEL_DELTA;
            if (LOWORD(wp) & MK_SHIFT) page_scroll(O.dx + n, O.dy); else page_scroll(O.dx, O.dy + n);
            return 0;
        }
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
        if (O.page) {
            int st = S(60), pg = page_uh() * 9 / 10;
            switch (wp) {
            case VK_ESCAPE: if (!(lp & (1 << 30))) page_leave(TRUE); return 0; /* tecla presa (a que parou a captura) não conta */
            case VK_UP: page_scroll(O.dx, O.dy - st); return 0;
            case VK_DOWN: page_scroll(O.dx, O.dy + st); return 0;
            case VK_LEFT: page_scroll(O.dx - st, O.dy); return 0;
            case VK_RIGHT: page_scroll(O.dx + st, O.dy); return 0;
            case VK_PRIOR: page_scroll(O.dx, O.dy - pg); return 0;
            case VK_NEXT: case VK_SPACE: page_scroll(O.dx, O.dy + pg); return 0;
            case VK_HOME: page_scroll(O.dx, -S(12)); return 0;
            case VK_END: page_scroll(O.dx, O.base.h); return 0;
            case VK_CONTROL: case VK_SHIFT: return 0;
            }
            O.leaving = FALSE; O.noteText[0] = 0;
            redraw();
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
        if (!ctrl && !O.hasSel && wp == 'I') { do_page(); return 0; }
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
            case 'I': do_page(); break;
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
    if (!g_hk3) {
        AppendMenuW(mn, MF_STRING | MF_GRAYED, 0, L"⚠ Ctrl+PrtScr está em uso por outro programa");
        AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(mn, MF_STRING, IDM_CAPTURE, L"Capturar área\tPrtScr");
    AppendMenuW(mn, MF_STRING, IDM_PAGE, g_hk3 ? L"Página inteira do navegador\tCtrl+PrtScr" : L"Página inteira do navegador");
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
    case IDM_PAGE: Sleep(250); page_browser(); break;
    case IDM_FULL: Sleep(250); full_save(); break;
    case IDM_FOLDER: open_dir(); break;
    case IDM_SNAP: g_snap = !g_snap; settings_save(); break;
    case IDM_AUTOSTART: autostart_set(!autostart_get()); break;
    case IDM_EXIT: DestroyWindow(g_main); break;
    }
    trim();
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (P.busy) { /* rolando uma página: só o Esc vale; nada de abrir outra captura ou menu no meio */
        if (m == WM_HOTKEY && wp == HK_ESC) P.cancel = TRUE;
        if (m == WM_HOTKEY || m == WM_TRAY || (m >= WM_DOCAPTURE && m <= WM_DOPAGE)) return 0;
    }
    switch (m) {
    case WM_HOTKEY:
        if (wp == HK_REGION) overlay_open();
        else if (wp == HK_FULL) full_save();
        else if (wp == HK_PAGE) page_window(GetForegroundWindow());
        return 0;
    case WM_DOCAPTURE: overlay_open(); return 0;
    case WM_DOFULL: full_save(); return 0;
    case WM_DOPAGE: if (wp) page_window((HWND)lp); else page_wheel(); return 0;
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
static void t_say(const WCHAR *f, int a, int b, int c, int d, int e) { /* saída padrão, se redirecionada */
    WCHAR w[200]; char u[200]; DWORD n;
    int k = wsprintfW(w, f, a, b, c, d, e);
    for (int i = 0; i < k; i++) u[i] = (char)w[i];
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u, (DWORD)k, &n, NULL);
}
/* monta a tela inteira em full, faixa por faixa, pelo mesmo caminho da pintura real */
static void test_frame(Dib *full) {
    int W = O.W, H = O.H;
    for (int y = 0; y < H; y += BANDH) {
        RECT b = { 0, y, W, y + BANDH < H ? y + BANDH : H };
        compose(b);
        GdiFlush();
        for (int i = y; i < b.bottom; i++) memcpy(full->px + (SIZE_T)i * W, O.back.px + (SIZE_T)(i - y) * O.back.w, (SIZE_T)W * 4);
    }
    for (SIZE_T i = 0, n = (SIZE_T)W * H; i < n; i++) full->px[i] |= 0xFF000000;
}

/* fundo fixo no lugar da tela: a mesma imagem em toda execução */
static void test_background(void) {
    for (int y = 0; y < O.base.h; y++) for (int x = 0; x < O.base.w; x++) {
        DWORD c = ((DWORD)(x * 255 / O.base.w) << 16) | ((DWORD)(y * 255 / O.base.h) << 8) | (DWORD)((x ^ y) & 255);
        if ((x / 160 + y / 120) & 1) c = 0xF4F4F4;
        if (y % 30 > 20 && x % 200 < 120 && ((x * 7 + y / 30 * 13) % 11) < 5) c = 0x202020;
        O.base.px[(SIZE_T)y * O.base.w + x] = c;
    }
}
static int run_test(const WCHAR *dir, BOOL fixed) {
    WCHAR path[MAX_PATH];
    Shape s;
    if (!overlay_buffers()) return 1;
    if (fixed) test_background();
    wsprintfW(path, L"%s\\fundo.raw", dir); /* se existir: imagem de fundo do tamanho da tela, BGRX */
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD got;
        ReadFile(f, O.base.px, (DWORD)((SIZE_T)O.base.w * O.base.h * 4), &got, NULL);
        CloseHandle(f);
    }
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

/* /uitest: run_test com fundo fixo e mais telas montadas por mensagens de mouse, como no uso real */
static void t_mouse(UINT m, int x, int y) { OverlayProc(NULL, m, 0, MAKELPARAM(x, y)); }
static void t_drag(int x0, int y0, int x1, int y1) {
    t_mouse(WM_LBUTTONDOWN, x0, y0);
    t_mouse(WM_MOUSEMOVE, (x0 + x1) / 2, (y0 + y1) / 2);
    t_mouse(WM_MOUSEMOVE, x1, y1);
    t_mouse(WM_LBUTTONUP, x1, y1);
}
static BOOL t_shot(Dib *full, const WCHAR *dir, int n) {
    WCHAR path[MAX_PATH];
    redraw();
    test_frame(full);
    wsprintfW(path, L"%s\\ui%02d.png", dir, n);
    return save_image(full, path);
}
static int run_uitest(const WCHAR *dir) {
    Dib full, d;
    WCHAR path[MAX_PATH];
    int n = 0, r;
    BOOL ok = TRUE;
    g_snap = FALSE; g_color = PALETTE[0]; g_width = 3;
    if ((r = run_test(dir, TRUE)) != 0) return r;
    if (!overlay_buffers()) return 1;
    test_background();
    int W = O.base.w, H = O.base.h;
    if (W < 1000 || H < 700) return 3;
    O.win = (RECT *)xalloc(sizeof(RECT)); O.nwin = 1;
    SetRect(&O.win[0], 210, 160, 820, 560);
    if (!dib_create(&full, W, H)) return 1;
    ok &= t_shot(&full, dir, n++);                       /* sem seleção */
    g_snap = TRUE;
    t_mouse(WM_LBUTTONDOWN, 213, 163); t_mouse(WM_MOUSEMOVE, 816, 556);
    ok &= t_shot(&full, dir, n++);                       /* selecionando, com guias do ímã */
    t_mouse(WM_LBUTTONUP, 816, 556);
    t_mouse(WM_LBUTTONDOWN, 500, 300); t_mouse(WM_MOUSEMOVE, 640, 340);
    ok &= t_shot(&full, dir, n++);                       /* movendo */
    t_mouse(WM_LBUTTONUP, 640, 340);
    t_drag(O.sel.right, O.sel.bottom, O.sel.right - 97, O.sel.bottom + 41); /* alça do canto */
    g_snap = FALSE;
    for (int i = 0; i < NV - 2; i++) {                   /* uma forma de cada, pelo mouse */
        if (O.tool != TOOLS_V[i]) set_tool(TOOLS_V[i]);
        int x = O.sel.left + 20 + i % 4 * 110, y = O.sel.top + 30 + i / 4 * 150;
        t_drag(x, y, x + 90, y + 70);
        if (O.editing) { O.cur.width = effw(T_TEXT); OverlayProc(NULL, WM_CHAR, L'a', 0); OverlayProc(NULL, WM_CHAR, L'g', 0); ok &= t_shot(&full, dir, n++); }
    }
    text_commit();
    ok &= t_shot(&full, dir, n++);
    O.hover = B_SAVE; ok &= t_shot(&full, dir, n++);     /* dicas */
    O.hover = B_COLOR; ok &= t_shot(&full, dir, n++);
    O.hover = -1;
    OverlayProc(NULL, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0);
    undo();
    ok &= t_shot(&full, dir, n++);
    SetRect(&O.sel, 0, 0, W, H); ok &= t_shot(&full, dir, n++); /* bordas da tela */
    SetRect(&O.sel, W - 200, H - 90, W, H); ok &= t_shot(&full, dir, n++);
    SetRect(&O.sel, 0, 0, 60, 40); ok &= t_shot(&full, dir, n++);
    dib_free(&full);
    SetRect(&O.sel, 150, 120, 900, 680);
    ok &= export_sel(&d);
    wsprintfW(path, L"%s\\ui_export.png", dir);
    ok = ok && save_image(&d, path);
    dib_free(&d);
    overlay_free();
    return ok ? 0 : 2;
}

/* /pageedit <pasta>: editor da página com imagem sintética de 1.900 x 30.000, sem janela, por mensagens de mouse */
static void t_page_new(int w, int h) {
    P.px = (DWORD *)VirtualAlloc(NULL, (SIZE_T)w * h * 4, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    P.w = w; P.hgt = h; P.s = 1.f;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
        P.px[(SIZE_T)y * w + x] = 0xFF000000 | (y % 40 < 20 ? 0xFFFFFF : ((DWORD)(y / 40) * 2654435761u >> 8) ^ (DWORD)(x / 50 * 0x030507));
}
/* a tela no ponto em que está (fora barras e avisos) tem de ser igual ao trecho da imagem exportada */
static int t_same(const Dib *ex) {
    Dib f;
    int bad = 0;
    O.noteText[0] = 0;
    layout();
    if (!dib_create(&f, O.W, O.H)) return -1;
    test_frame(&f);
    for (int y = 0; y < O.H; y++) for (int x = 0; x < O.W; x++) {
        POINT p = { x, y };
        RECT r[4] = { O.tbV, O.tbH, O.lbl, O.tip };
        BOOL ui = FALSE;
        for (int i = 0; i < 4; i++) { InflateRect(&r[i], 4, 4); ui |= PtInRect(&r[i], p); }
        for (int i = 0; i < 8; i++) { RECT q; handle_rect(i, &q); InflateRect(&q, 1, 1); ui |= PtInRect(&q, p); }
        int ix = x + O.dx, iy = y + O.dy;
        if (ui || ix < 1 || iy < 1 || ix >= ex->w - 1 || iy >= ex->h - 1) continue;
        bad += f.px[(SIZE_T)y * O.W + x] != ex->px[(SIZE_T)iy * ex->w + ix];
    }
    dib_free(&f);
    return bad;
}
static int run_pageedit(const WCHAR *dir) {
    int fails = 0, h = 30000, at[3];
    WCHAR path[MAX_PATH];
    Dib d, e;
    g_color = PALETTE[0]; g_width = 5;
#define CHECK(c) do { if (!(c)) { fails++; t_say(L"FALHA linha %d\r\n", __LINE__, 0, 0, 0, 0); } } while (0)
    t_page_new(1900, h);
    if (!page_edit_init(1600, 900)) return 1;
    CHECK(sel_full() && O.dx == -12 && O.dy == -12);
    CHECK(export_get(&d) && d.px == O.base.px); dib_free(&d); /* sem formas: sem cópia */
    for (int k = 0; k < 3; k++) {
        page_scroll(0, k == 0 ? 0 : k == 1 ? 14550 : h);
        at[k] = O.dy;
        for (int i = 0; i < NV - 2; i++) {
            if (O.tool != TOOLS_V[i]) set_tool(TOOLS_V[i]);
            int x = 120 + i % 4 * 260, y = 120 + i / 4 * 320;
            t_drag(x, y, x + 150, y + 120);
            if (O.editing) { OverlayProc(NULL, WM_CHAR, L'a', 0); OverlayProc(NULL, WM_CHAR, L'g', 0); text_commit(); }
        }
        if (O.tool) set_tool(O.tool);
    }
    CHECK(O.n == 24);
    CHECK(at[2] == h + 12 - page_uh());
    CHECK(export_get(&d) && d.w == 1900 && d.h == h);
    for (int k = 0; k < 3; k++) {
        page_scroll(0, at[k]);
        int bad = t_same(&d);
        if (bad) { fails++; t_say(L"FALHA tela x imagem: trecho %d, %d pixels\r\n", k, bad, 0, 0, 0); }
        for (int i = 0; i < 8; i++) { /* toda forma deixou marca onde foi desenhada */
            int x = 120 + i % 4 * 260, y = at[k] + 120 + i / 4 * 320, n = 0;
            for (int yy = y - 10; yy < y + 140; yy++) for (int xx = x - 10; xx < x + 170; xx++)
                n += d.px[(SIZE_T)yy * 1900 + xx] != O.base.px[(SIZE_T)yy * 1900 + xx];
            CHECK(n > 50 && O.shapes[k * 8 + i].type == TOOLS_V[i]);
        }
    }
    wsprintfW(path, L"%s\\pagina.png", dir);
    CHECK(save_image(&d, path));
    undo();
    CHECK(O.n == 23 && export_get(&e));
    { int n = 0, out = 0; /* só some a última forma (borrar, no fim) */
      for (SIZE_T i = 0; i < (SIZE_T)1900 * h; i++) if (d.px[i] != e.px[i]) { n++; out += (int)(i / 1900) < at[2]; }
      CHECK(n > 50 && !out); }
    dib_free(&d); dib_free(&e);
    /* recorte no meio, arrastando até a borda de baixo: a página rola sozinha */
    page_scroll(0, 14000);
    t_mouse(WM_LBUTTONDOWN, 200, 300);
    t_mouse(WM_MOUSEMOVE, 700, 899);
    for (int i = 0; i < 20; i++) OverlayProc(NULL, WM_TIMER, 1, 0);
    CHECK(O.dy > 14500);
    int dy = O.dy;
    t_mouse(WM_MOUSEMOVE, 700, 600);
    t_mouse(WM_LBUTTONUP, 700, 600);
    CHECK(O.sel.left == 200 && O.sel.top == 14300 && O.sel.right == 700 && O.sel.bottom == dy + 600);
    CHECK(export_get(&d) && d.w == 500 && d.h == dy + 600 - 14300);
    CHECK(d.px[7 * 500 + 9] == O.base.px[(SIZE_T)14307 * 1900 + 209]);
    dib_free(&d);
    t_drag(450, 300, 460, 310);                       /* por dentro: move o recorte */
    CHECK(O.sel.left == 210 && O.sel.right == 710 && O.sel.top == 14310);
    { RECT q = to_win(O.sel); t_drag(q.right, q.bottom, q.right + 50, q.bottom - 30); } /* alça */
    CHECK(O.sel.right == 760 && O.sel.bottom == dy + 580);
    Dib f;
    if (dib_create(&f, O.W, O.H)) { test_frame(&f); wsprintfW(path, L"%s\\editor-recorte.png", dir); save_image(&f, path); }
    OverlayProc(NULL, WM_KEYDOWN, VK_ESCAPE, 0);      /* 1o Esc: desfaz o recorte */
    CHECK(sel_full() && O.n == 23);
    page_scroll(0, 0);
    OverlayProc(NULL, WM_KEYDOWN, VK_ESCAPE, 0);      /* 2o: avisa */
    CHECK(O.leaving && O.noteText[0] && O.page);
    OverlayProc(NULL, WM_MOUSEWHEEL, MAKEWPARAM(0, -120), 0);
    CHECK(O.dy == 120 && g_width == 5);
    OverlayProc(NULL, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, 120), 0);
    CHECK(O.dy == 120 && g_width == 6);
    OverlayProc(NULL, WM_KEYDOWN, VK_END, 0); CHECK(O.dy == h + 12 - page_uh());
    OverlayProc(NULL, WM_KEYDOWN, VK_HOME, 0); CHECK(O.dy == -12);
    layout();
    if (f.px) { test_frame(&f); wsprintfW(path, L"%s\\editor-aviso.png", dir); save_image(&f, path); }
    CHECK(hit_button((POINT){ O.tbH.left + S(PAD) + S(BTN) + 5, O.tbH.top + 10 }) == B_QSAVE); /* sem o botão da página */
    dib_free(&f);
    t_page_new(500, 300);                             /* página pequena: centralizada */
    CHECK(page_edit_init(1600, 900) && O.dx < 0 && O.dy < 0 && export_get(&d) && !t_same(&d));
    dib_free(&d);
    overlay_free();
    t_say(L"editor: falhas=%d\r\n", fails, 0, 0, 0, 0);
    return fails;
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

/* ------------------------------------------------------------------ teste da página inteira
 * /pagesim: rolagem simulada na memória (não toca no mouse nem na tela); confere a imagem emendada pixel a pixel.
 * Opções (bits): 1 cabeçalho fixo, 2 rodapé fixo, 4 botão flutuante, 8 trecho em branco, 16 barra de rolagem,
 * 32 destaque sob o mouse, 64 animação pequena, 128 linhas quase idênticas, 256 fim da página em branco. */
static int t_opt, t_pos, t_len, t_step, t_W, t_H, t_gap;
/* só no motorista por posição: rodapé de 30%, cabeçalho que só aparece depois de 1.000 px, página que cresce no meio,
 * conteúdo que desce 200 px no meio, parada de tela em tela, menu lateral fixo, 1o quadro atrasado */
enum { TS_FOOT = 512, TS_LATE = 1024, TS_GROW = 2048, TS_SHIFT = 4096, TS_SNAP = 8192, TS_SIDE = 16384, TS_STALE = 32768, TS_LAG = 65536 };
static int t_pass, t_shift, t_shown, t_told, t_reads;
static DWORD t_page(int x, int y) { /* pixel da página longa (sem nada fixo) */
    int ln = y / 20, col = x / 6, yy = y % 20;
    if ((t_opt & 8) && y > 1500 && y < t_gap) return 0xFFFFFF;
    if ((t_opt & 256) && y > 5000) return 0xFFFFFF;
    if (yy < 4 || yy > 15 || x % 6 == 5) return 0xFFFFFF;
    if (col < 8) return ((ln >> col) & 1) ? 0x102030 : 0xD0D0E0; /* número da linha em binário */
    if (col > 60 || (t_opt & 128)) return col > 20 ? 0xFFFFFF : 0x808080;
    return (((DWORD)(ln * 7919 + col * 104729) * 2654435761u) >> 13) & 1 ? 0x303030 : 0xFFFFFF;
}
static BOOL t_grab(Dib *d) {
    static int tick;
    tick++;
    int real = t_pos;
    if (t_opt & TS_STALE) { t_pos = t_shown; t_shown = real; }
    for (int y = 0; y < t_H; y++) for (int x = 0; x < t_W; x++) {
        int py = y + t_pos;
        if (t_shift && py >= 1200) py -= 200;
        DWORD c = t_page(x, py);
        if ((t_opt & TS_FOOT) && y >= t_H - t_H * 3 / 10) c = (x / 13 + y / 6) & 1 ? 0x705010 : 0x806020;
        if ((t_opt & TS_LATE) && t_pos > 1000 && y < 60) c = (x / 9 + y / 7) & 1 ? 0xA05020 : 0xB06030;
        if ((t_opt & TS_SIDE) && x < 90) c = (x / 8 + y / 9) & 1 ? 0x404040 : 0xE0E0E0;
        if ((t_opt & 32) && y / 20 == t_H * 35 / 100 / 20 && c == 0xFFFFFF) c = 0xFFF0C0;
        if ((t_opt & 64) && x > 300 && x < 340 && (y + t_pos) % 900 > 860) c = (DWORD)tick * 0x10305;
        if ((t_opt & 1) && y < 50) c = (x / 9 + y / 7) & 1 ? 0x2050A0 : 0x3060B0;
        if ((t_opt & 2) && y >= t_H - 40) c = (x / 11 + y / 5) & 1 ? 0x50A020 : 0x60B030;
        if ((t_opt & 4) && x > t_W - 90 && x < t_W - 40 && y > t_H - 80 && y < t_H - 30) c = 0xFF00FF;
        if ((t_opt & 16) && x >= t_W - 14) c = y >= t_pos * t_H / t_len && y < (t_pos + t_H) * t_H / t_len ? 0x909090 : 0xF0F0F0;
        d->px[(SIZE_T)y * t_W + x] = c;
    }
    t_pos = real;
    return TRUE;
}
static void t_seek(int *pos, int *M) {
    *M = t_len - t_H;
    if (*pos < 0) { *pos = (t_opt & TS_LAG) && ++t_reads % 7 ? t_told : t_pos; return; } /* só leitura; às vezes atrasada */
    int before = t_pos;
    int p = clampi(*pos, 0, t_len - t_H);
    if (t_opt & TS_SNAP) p = clampi((p + t_H / 2) / t_H * t_H, 0, t_len - t_H);
    if (p == 0 && t_pos) t_pass++;
    if (t_pass >= 2 && p > 3000) { /* só na passada que fotografa */
        if ((t_opt & TS_GROW) && t_len == 6137) t_len = 8000;
        if ((t_opt & TS_SHIFT) && !t_shift) { t_shift = 1; t_len += 200; }
    }
    t_pos = p; *pos = p; *M = t_len - t_H;
    if ((t_opt & TS_LAG) && p && t_pass >= 2 && ++t_reads % 3) *pos = t_told = before;
}
static void t_wheel(int n) { t_pos = clampi(t_pos + n * t_step, 0, t_len - t_H); }
static void t_text(const WCHAR *w) {
    char u[600]; DWORD n;
    int k = WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, NULL, NULL);
    if (k > 1) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u, (DWORD)k - 1, &n, NULL);
}
/* roda uma captura simulada; devolve os pixels errados (-1: altura errada) e o resultado em *r */
static int t_case(int opt, int step, int gap, int *r) {
    int bad = 0;
    t_opt = opt; t_step = step; t_gap = gap;
    t_W = 640; t_H = 420; t_len = 6137; t_pos = 700;
    P.s = 1.f; P.cancel = FALSE;
    SetRect(&P.rc, 0, 0, t_W, t_H);
    *r = page_grab();
    if (opt & 256 ? P.hgt > t_len || P.hgt < 5000 : P.hgt != t_len) bad = -1;
    for (int y = 0; !(bad < 0) && y < P.hgt; y++) for (int x = 0; x < t_W - 20; x++) {
        if ((opt & 1) && y < 50) continue;                  /* cabeçalho: uma vez, no alto */
        if ((opt & 6) && y >= P.hgt - 80) continue;         /* rodapé: uma vez, no fim */
        if ((opt & 64) && x > 300 && x < 340) continue;
        if ((opt & 32) && y < t_H) continue;                /* destaque do 1o quadro */
        bad += (P.px[(SIZE_T)y * t_W + x] & 0xFFFFFF) != t_page(x, y);
    }
    page_free();
    return bad;
}
/* o mesmo, com a rolagem por posição */
static int t_case_ua(int opt, int gap, int *r, int *hgt) {
    int bad = 0;
    t_opt = opt; t_gap = gap;
    t_W = 640; t_H = 420; t_len = gap + 1500 > 6137 ? gap + 1500 : 6137; t_pos = t_shown = 700;
    t_pass = t_shift = t_reads = 0;
    if (opt & TS_SNAP) t_len = t_H * 15;
    P.s = 1.f; P.cancel = FALSE; P.ua = TRUE;
    SetRect(&P.rc, 0, 0, t_W, t_H);
    *r = page_grab();
    *hgt = P.hgt;
    int len = t_len - (t_shift ? 200 : 0), foot = opt & TS_FOOT ? t_H * 3 / 10 : opt & 2 ? 40 : 0;
    if (opt & 4) foot = 80;
    if (P.hgt != len) bad = -1;
    if (P.w != ((opt & 16) ? t_W - 15 : t_W)) bad = -2;
    for (int y = 0; bad >= 0 && y < P.hgt; y++) for (int x = 0; x < P.w; x++) {
        DWORD c = P.px[(SIZE_T)y * P.w + x] & 0xFFFFFF;
        if ((opt & 1) && y < 50) { bad += c != ((x / 9 + y / 7) & 1 ? 0x2050A0u : 0x3060B0u); continue; }
        if (foot && y >= P.hgt - foot) continue;            /* rodapé: uma vez, no fim */
        if ((opt & 64) && x > 300 && x < 340) continue;
        if ((opt & TS_SIDE) && x < 90) continue;
        bad += c != t_page(x, y);
    }
    page_free();
    P.ua = FALSE;
    return bad;
}
static int run_seeksim(void) {
    static const struct { int opt, gap, want; } C[] = {
        { 0, 0, PG_END }, { 8, 2200, PG_END }, { 8, 3500, PG_END }, { 8, 5500, PG_END }, { 8, 10500, PG_END },
        { 1, 0, PG_END }, { 2, 0, PG_END }, { TS_FOOT, 0, PG_END }, { TS_FOOT | 1, 0, PG_END }, { 4, 0, PG_END },
        { 1 | 2 | 4, 0, PG_END }, { 1 | 2 | 8 | 16, 5500, PG_END }, { 16, 0, PG_END }, { 8 | 16, 10500, PG_END },
        { TS_GROW, 0, PG_END }, { TS_GROW | 1 | 2, 0, PG_END }, { TS_SHIFT, 0, PG_END }, { TS_SHIFT | 1, 0, PG_END },
        { TS_SNAP, 0, PG_END }, { TS_LATE, 0, PG_END }, { TS_LATE | 2, 0, PG_END }, { 128, 0, PG_END }, { 128 | 3, 0, PG_END },
        { 64, 0, -1 }, { TS_SIDE, 0, PG_GAP }, { TS_SIDE | 1, 0, PG_GAP }, { TS_STALE, 0, PG_END }, { TS_STALE | 8 | 1, 3500, PG_END },
        { TS_LAG, 0, PG_END }, { TS_LAG | 1 | 2, 0, PG_END }, { TS_LAG | TS_FOOT | 1, 0, PG_END },
    };
    int fails = 0, n = (int)(sizeof C / sizeof C[0]), r, h;
    s_simGrab = t_grab; s_simSeek = t_seek;
    for (int i = 0; i < n; i++) {
        int bad = t_case_ua(C[i].opt, C[i].gap, &r, &h);
        if (bad || (C[i].want >= 0 && r != C[i].want)) { fails++; t_say(L"FALHA posicao opt=%d vazio=%d r=%d errados=%d altura=%d\r\n", C[i].opt, C[i].gap, r, bad, h); }
    }
    s_simSeek = NULL;
    t_say(L"posicao: cenarios=%d falhas=%d\r\n", n, fails, 0, 0, 0);
    return fails;
}
/* devolve o número de falhas; a lista sai na saída padrão */
static int run_pagesim(BOOL quick) {
    static const int OPT[] = { 0, 1, 2, 3, 7, 8, 11, 16, 32, 64, 128, 131, 256, 259, 1 | 2 | 4 | 16 | 32 | 64 };
    static const int STEP[] = { 100, 57, 120 };
    static const int SOPT[] = { 8, 9, 10, 11, 12, 15, 24, 40, 72, 8 | 1 | 2 | 4 | 16 | 32 | 64, 8 | 128, 8 | 256, 8 | 256 | 3 };
    static const int SGAP[] = { 1700, 1900, 1930, 2100, 2500, 3600, 3607, 4990 };
    static const int SSTEP[] = { 100, 57, 120, 37, 133, 200 };
    int fails = 0, n = 0, good = 0, warn = 0, r;
    fails += run_seeksim();
    s_simGrab = t_grab; s_simWheel = t_wheel;
    for (int k = 0; k < (int)(sizeof OPT / sizeof OPT[0]); k++) for (int st = 0; st < 3; st++) {
        int bad = t_case(OPT[k], STEP[st], 3600, &r), want = OPT[k] & (8 | 256) ? PG_GAP : PG_END;
        n++;
        if (r != want || bad) { fails++; t_say(L"FALHA opt=%d passo=%d r=%d errados=%d\r\n", OPT[k], STEP[st], r, bad, 0); }
    }
    /* área que não rola, página maior que o teto e roda que pula demais */
    t_opt = 0; t_len = t_H;
    n++; r = page_grab();
    if (r != PG_NOSCROLL) { fails++; t_say(L"FALHA nao rola: r=%d\r\n", r, 0, 0, 0, 0); }
    page_free();
    t_len = 40000; t_step = 120;
    n++; r = page_grab();
    if (r != PG_LIMIT || P.hgt != PG_MAXH) { fails++; t_say(L"FALHA teto: r=%d altura=%d\r\n", r, P.hgt, 0, 0, 0); }
    page_free();
    t_step = 200;
    n++; r = page_grab();
    if (r != PG_SMALL) { fails++; t_say(L"FALHA passo grande: r=%d\r\n", r, 0, 0, 0, 0); }
    page_free();
    t_say(L"cenarios=%d falhas=%d\r\n", n, fails, 0, 0, 0);
    if (quick) return fails;
    /* varredura de vazios: pode acertar ou avisar, nunca dizer "inteira" com a imagem errada */
    n = 0;
    for (int k = 0; k < (int)(sizeof SOPT / sizeof SOPT[0]); k++) for (int g = 0; g < 8; g++) for (int st = 0; st < 6; st++) {
        int bad = t_case(SOPT[k], SSTEP[st], SGAP[g], &r);
        n++;
        if (!bad) good++;
        else if (r != PG_END) warn++;
        else { fails++; t_say(L"FALHA varredura opt=%d fim=%d passo=%d errados=%d\r\n", SOPT[k], SGAP[g], SSTEP[st], bad, 0); }
    }
    t_say(L"varredura=%d certas=%d erradas com aviso=%d falhas no total=%d\r\n", n, good, warn, fails, 0);
    return fails;
}

/* /pagereal <hwnd> <escala em %> <saida.png>: captura a página inteira da janela e salva, sem editor */
static int run_pagereal(const WCHAR *a, BOOL demo) {
    LONGLONG v = 0;
    int sc = 0, r;
    Dib d;
    for (; *a >= L'0' && *a <= L'9'; a++) v = v * 10 + (*a - L'0');
    while (*a == L' ') a++;
    for (; *a >= L'0' && *a <= L'9'; a++) sc = sc * 10 + (*a - L'0');
    while (*a == L' ') a++;
    if (!page_ua_open((HWND)(INT_PTR)v)) return 50;
    P.s = sc / 100.f;
    int pos, M;
    RECT rc;
    ua_read(&pos, &M, &rc);
    ULONGLONG t0 = GetTickCount64();
    r = page_ua_grab();
    t_say(L"r=%d larg=%d alt=%d ms=%d M+H=", r, P.w, P.hgt, (int)(GetTickCount64() - t0), 0);
    t_say(L"%d vista=%d\r\n", M + rc.bottom - rc.top, rc.right - rc.left, 0, 0, 0);
    if (!P.hgt) return 60 + r;
    memset(&d, 0, sizeof d);
    d.px = P.px; d.w = P.w; d.h = P.hgt;
    if (!demo) return save_image(&d, a) ? r : 70;
    /* /pagedemo <hwnd> <escala> <pasta>: abre no editor (sem janela), anota e salva a tela em dois pontos e o resultado */
    WCHAR path[MAX_PATH];
    Dib f;
    g_color = PALETTE[0]; g_width = 4;
    if (!page_edit_init(1600, 900) || !dib_create(&f, 1600, 900)) return 71;
    set_tool(T_RECT); t_drag(470, 180, 1120, 262);
    g_color = PALETTE[5]; set_tool(T_ARROW); t_drag(300, 420, 455, 250);
    g_color = PALETTE[0]; set_tool(T_TEXT); t_mouse(WM_LBUTTONDOWN, 130, 430);
    for (const WCHAR *t = L"olha aqui"; *t; t++) OverlayProc(NULL, WM_CHAR, *t, 0);
    set_tool(T_ELLIPSE); t_drag(790, 320, 1150, 480);
    t_shot(&f, a, 1);
    set_tool(T_ELLIPSE);
    page_scroll(O.dx, O.base.h / 2);
    t_drag(380, 120, 1180, 700);
    t_shot(&f, a, 2);
    page_select_all();
    page_scroll(O.dx, O.base.h);
    t_shot(&f, a, 3);
    dib_free(&f);
    wsprintfW(path, L"%s\\final.png", a);
    if (!export_get(&d) || !save_image(&d, path)) return 72;
    dib_free(&d);
    overlay_free();
    return r;
}

/* /uaprobe <hwnd>: passeia pela página e imprime posição lida, máximo, retângulo e o título da janela */
static int run_uaprobe(const WCHAR *a) {
    LONGLONG v = 0;
    int pos, M, r = 0;
    RECT rc;
    for (; *a >= L'0' && *a <= L'9'; a++) v = v * 10 + (*a - L'0');
    HWND w = (HWND)(INT_PTR)v;
    ULONGLONG t0 = GetTickCount64();
    BOOL ok = ua_open(w);
    t_say(L"abrir=%d ms=%d\r\n", ok, (int)(GetTickCount64() - t0), 0, 0, 0);
    if (!ok) return 5;
    if (!ua_read(&pos, &M, &rc)) return 6;
    for (int i = 0; i < 12 && !r; i++) {
        static const int P10[12] = { 0, 1, 50, 1234, 5000, 9999, 10000, 7777, 3333, 20, 6000, 0 };
        WCHAR t[120], line[200];
        pos = (int)((LONGLONG)M * P10[i] / 10000);
        int want = pos;
        t0 = GetTickCount64();
        if (!ua_seek(&pos, &M, &rc)) { r = 7; break; }
        int ms = (int)(GetTickCount64() - t0);
        Sleep(500); /* o título da página de teste leva um instante */
        t[0] = 0; line[0] = 0;
        GetWindowTextW(w, t, 120);
        wsprintfW(line, L" ms=%d alt=%d ", ms, rc.bottom - rc.top);
        wcat(line, 200, t);
        t_say(L"pedido=%d pos=%d M=%d x=%d larg=%d", want, pos, M, rc.left, rc.right - rc.left);
        wcat(line, 200, L"\r\n");
        t_text(line);
    }
    ua_close();
    return r;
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
    BOOL uit = arg_is(a, L"/uitest"), ped = arg_is(a, L"/pageedit");
    if (uit || ped || arg_is(a, L"/test")) {
        WCHAR dir[MAX_PATH];
        const WCHAR *p = a + (ped ? 9 : uit ? 7 : 5);
        int i = 0;
        while (*p == L' ') p++;
        for (; *p && i < MAX_PATH - 1; p++) if (*p != L'"') dir[i++] = *p;
        dir[i] = 0;
        while (i > 0 && (dir[i - 1] == L' ' || dir[i - 1] == L'\\')) dir[--i] = 0;
        if (ped) return run_pageedit(dir);
        if (uit) return run_uitest(dir);
        settings_load();
        return run_test(dir, FALSE);
    }
    if (arg_is(a, L"/snaptest")) return run_snaptest();
    if (arg_is(a, L"/seeksim")) return run_seeksim();
    if (arg_is(a, L"/pagesim")) return run_pagesim(arg_is(a + 8, L" rapido"));
    if (arg_is(a, L"/pagereal")) return run_pagereal(a + 10, FALSE);
    if (arg_is(a, L"/pagedemo")) return run_pagereal(a + 10, TRUE);
    if (arg_is(a, L"/uaprobe")) return run_uaprobe(a + 9);
    if (arg_is(a, L"/canary")) return run_canary();
#endif
    if (arg_is(a, L"/autostart")) { autostart_set(TRUE); return 0; }
    if (arg_is(a, L"/noautostart")) { autostart_set(FALSE); return 0; }

    CreateMutexW(NULL, TRUE, MUTEX);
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
    wc.lpfnWndProc = PageTipProc;
    wc.lpszClassName = TIP_CLASS;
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
        balloon(L"Captura está rodando", L"Pressione PrtScr para capturar uma área. Ctrl+PrtScr captura a página inteira. Shift+PrtScr salva a tela inteira.");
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
