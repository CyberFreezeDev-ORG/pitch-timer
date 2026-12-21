/* Pitch Timer: a small countdown that stays on top of every screen.
 *
 * One process, one hidden main window (tray icon, hotkeys, the clock tick) and
 * one overlay window per monitor. All overlays show the same timer; a click on
 * any of them acts on it. Overlays never take focus, so a running slideshow
 * keeps the keyboard and the clicker.
 *
 * Overlays are per-pixel-alpha layered windows: the panel is see-through
 * (10% by default), while the digits (with a dark outline so they read on a
 * white slide) and the hexagon buttons stay solid.
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commctrl.h>
#include <mmsystem.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define APP_NAME   L"Pitch Timer"
#define MAIN_CLASS L"PitchTimerMain"
#define OVL_CLASS  L"PitchTimerOverlay"
#define SET_CLASS  L"PitchTimerSet"
#define REG_KEY    L"Software\\CyberFreezeDev\\PitchTimer"
#define RUN_KEY    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_VALUE  L"PitchTimer"

#define WM_TRAY    (WM_APP + 1)
#define MAX_MON    16
#define MIN_SECS   10
#define MAX_SECS   (99 * 60 + 59)
#define FLASH_MS   10000
#define HOVER_OPACITY 85      /* panel opacity while the mouse is on it */
#define HALO_OPACITY  80      /* the dark outline around digits */

/* Colours: deep purple panel, purple digits, purple hexagon buttons. Amber
   for the last minute and red at zero stay as the warnings. Flat colour
   only: no gradients or glows. */
#define C_BG     RGB(0x1E, 0x10, 0x30)
#define C_EDGE   RGB(0x3A, 0x26, 0x56)
#define C_TRACK  RGB(0x3A, 0x26, 0x56)
#define C_INK    RGB(0xBF, 0x94, 0xFF)
#define C_PAUSED RGB(0x8E, 0x74, 0xB8)
#define C_HEX    RGB(0x4A, 0x2D, 0x78)
#define C_HEXHOT RGB(0x7B, 0x4D, 0xC4)
#define C_GLYPH  RGB(0xEE, 0xE6, 0xFF)
#define C_AMBER  RGB(0xF2, 0xA9, 0x3B)
#define C_RED    RGB(0xFF, 0x5A, 0x5F)
#define C_REDBG  RGB(0x8E, 0x1B, 0x1F)
#define C_WHITE  RGB(0xFF, 0xFF, 0xFF)

enum { BTN_PLAY, BTN_RESET, BTN_HIDE, BTN_COUNT };
enum { CORNER_TR, CORNER_TL, CORNER_BR, CORNER_BL };
enum { HK_START = 1, HK_RESET, HK_SHOW };
enum {
    ID_START = 100, ID_RESET, ID_SHOW, ID_AUTOSTART, ID_EXIT, ID_SETTIME,
    ID_SMALLER, ID_LARGER, ID_SIZE_DEFAULT,
    ID_PRESET = 200,   /* + index into PRESETS */
    ID_CORNER = 300,   /* + CORNER_* */
    ID_OPACITY = 400   /* + index into OPACITIES */
};
enum { IDC_MIN = 11, IDC_SEC, IDC_MINSPIN, IDC_SECSPIN, IDC_NOTE };

static const int PRESETS[] = { 1, 2, 3, 4, 5, 8, 10, 15, 20, 30 };   /* minutes */
static const int OPACITIES[] = { 10, 25, 50, 85, 100 };              /* percent */
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef struct {
    RECT digits;
    RECT btn[BTN_COUNT];
    int  barh;         /* progress line height */
} Layout;

typedef struct {
    HWND  hwnd, tip;
    RECT  work;        /* monitor work area */
    int   monh;        /* monitor height, for sizing */
    int   w, h;
    HFONT fdig, fico;
    int   dw, cw;      /* digit slot and colon widths */
    int   capy;        /* baseline offset that centres the digits */
    int   hover, press;
    BOOL  dragging, tracking, inside;
    POINT grab;
} Overlay;

static HINSTANCE g_inst;
static HWND      g_main, g_setdlg;
static Overlay   g_ov[MAX_MON];
static int       g_nov;

static int        g_total = 480;       /* seconds */
static int        g_left_ms = 480000;  /* when not running */
static ULONGLONG  g_end_ms;            /* when running */
static ULONGLONG  g_done_at;
static BOOL       g_running, g_done, g_visible = TRUE, g_menu_open;
static int        g_corner = CORNER_BR;
static int        g_scale = 100;       /* percent */
static int        g_opacity = 10;      /* panel, percent */
static int        g_wheel;             /* wheel accumulator */

static NOTIFYICONDATAW g_nid;
static UINT  g_msg_show, g_msg_taskbar;
static BYTE *g_wav;
static HFONT g_uifont;
static const wchar_t *g_icon_face = L"Segoe Fluent Icons";

/* ---- settings ---------------------------------------------------------- */

static DWORD reg_get(const wchar_t *name, DWORD def)
{
    HKEY k; DWORD v = def, sz = sizeof v, type;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, name, NULL, &type, (BYTE *)&v, &sz) != ERROR_SUCCESS || type != REG_DWORD)
            v = def;
        RegCloseKey(k);
    }
    return v;
}

static void reg_set(const wchar_t *name, DWORD v)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof v);
        RegCloseKey(k);
    }
}

static BOOL autostart_on(void)
{
    HKEY k; BOOL on = FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        on = RegQueryValueExW(k, RUN_VALUE, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
        RegCloseKey(k);
    }
    return on;
}

static void autostart_set(BOOL on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_WRITE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t path[MAX_PATH], cmd[MAX_PATH + 4];
        GetModuleFileNameW(NULL, path, MAX_PATH);
        wsprintfW(cmd, L"\"%s\"", path);
        RegSetValueExW(k, RUN_VALUE, 0, REG_SZ, (const BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, RUN_VALUE);
    }
    RegCloseKey(k);
}

/* ---- the clock --------------------------------------------------------- */

static int left_ms(void)
{
    if (!g_running) return g_left_ms;
    ULONGLONG now = GetTickCount64();
    return now >= g_end_ms ? 0 : (int)(g_end_ms - now);
}

/* Round up, so a fresh 8-minute timer reads 08:00 and 00:00 appears only at
   the end. */
static int shown_secs(void) { return (left_ms() + 999) / 1000; }

static BOOL is_paused(void) { return !g_running && !g_done && g_left_ms < g_total * 1000; }

/* While running, Reset needs a second click within 2.5 s, so a slip next to
   Pause cannot throw away the elapsed time. */
static ULONGLONG g_reset_armed;
static BOOL reset_armed(void) { return g_reset_armed && GetTickCount64() - g_reset_armed < 2500; }

/* The colon blinks while paused, so paused reads from across the room. */
static BOOL colon_off(void) { return is_paused() && ((GetTickCount64() / 600) & 1); }

static const wchar_t *start_word(void)
{
    return g_running ? L"Pause" : g_done ? L"Start again" : is_paused() ? L"Resume" : L"Start";
}

static int flash_phase(void)
{
    if (!g_done) return 0;
    ULONGLONG e = GetTickCount64() - g_done_at;
    return e < FLASH_MS ? 1 + (int)((e / 500) & 1) : 0;
}

/* Four short beeps, made once at startup and played from memory, so it needs
   no sound file and uses the default audio device (the projector's, if HDMI
   audio is selected). */
static void build_beep(void)
{
    const int rate = 22050, beeps = 4;
    const int on = rate * 200 / 1000, off = rate * 130 / 1000, ramp = rate * 5 / 1000;
    const int n = beeps * (on + off);
    const DWORD bytes = 44 + (DWORD)n * 2;
    g_wav = calloc(1, bytes);
    if (!g_wav) return;

    BYTE *p = g_wav;
    DWORD v;
    memcpy(p, "RIFF", 4); v = bytes - 8; memcpy(p + 4, &v, 4);
    memcpy(p + 8, "WAVEfmt ", 8);
    v = 16; memcpy(p + 16, &v, 4);
    WORD fmt = 1, ch = 1, align = 2, bits = 16;
    memcpy(p + 20, &fmt, 2); memcpy(p + 22, &ch, 2);
    v = rate; memcpy(p + 24, &v, 4);
    v = rate * 2; memcpy(p + 28, &v, 4);
    memcpy(p + 32, &align, 2); memcpy(p + 34, &bits, 2);
    memcpy(p + 36, "data", 4); v = (DWORD)n * 2; memcpy(p + 40, &v, 4);

    short *s = (short *)(p + 44);
    for (int b = 0; b < beeps; b++) {
        short *t = s + b * (on + off);
        for (int i = 0; i < on; i++) {
            double env = 1.0;
            if (i < ramp) env = (double)i / ramp;
            if (on - i < ramp) env = (double)(on - i) / ramp;
            double x = 2.0 * 3.14159265358979 * i / rate;
            double y = 0.70 * sin(1000.0 * x) + 0.25 * sin(2000.0 * x);
            t[i] = (short)(y * env * 0.62 * 32767);
        }
    }
}

static void beep(void)
{
    if (g_wav) PlaySoundW((LPCWSTR)g_wav, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

static void stop_beep(void) { PlaySoundW(NULL, NULL, 0); }

/* ---- overlays: layout -------------------------------------------------- */

static void layout(const Overlay *o, Layout *L)
{
    int w = o->w, h = o->h;
    int pad = h / 8;
    L->barh = h / 28 > 3 ? h / 28 : 3;
    int bw = h * 40 / 100;
    int bx = w - bw - pad / 2;
    int top = pad / 3, bot = h - L->barh - pad / 3;
    int bh = (bot - top) / BTN_COUNT;
    for (int i = 0; i < BTN_COUNT; i++)
        SetRect(&L->btn[i], bx, top + i * bh, bx + bw, top + (i + 1) * bh);
    SetRect(&L->digits, pad / 2, 0, bx - pad / 3, h - L->barh);
}

/* x of the middle of the colon: scrolling left of it sets minutes, right of
   it seconds. */
static int colon_x(const Overlay *o, const Layout *L)
{
    int total = 4 * o->dw + o->cw;
    return (L->digits.left + L->digits.right - total) / 2 + 2 * o->dw + o->cw / 2;
}

static int hit(const Overlay *o, int x, int y)
{
    Layout L; layout(o, &L);
    POINT pt = { x, y };
    for (int i = 0; i < BTN_COUNT; i++)
        if (PtInRect(&L.btn[i], pt)) return i;
    return -1;
}

static HFONT make_font(const wchar_t *face, int px, int weight)
{
    return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH, face);
}

static BOOL font_is(HDC dc, HFONT f, const wchar_t *face)
{
    wchar_t got[LF_FACESIZE];
    HGDIOBJ old = SelectObject(dc, f);
    GetTextFaceW(dc, LF_FACESIZE, got);
    SelectObject(dc, old);
    return _wcsicmp(got, face) == 0;
}

static void make_fonts(Overlay *o)
{
    Layout L; layout(o, &L);
    if (o->fdig) DeleteObject(o->fdig);
    if (o->fico) DeleteObject(o->fico);

    HDC dc = GetDC(NULL);
    int width = L.digits.right - L.digits.left;
    int px = o->h * 64 / 100;
    for (;;) {
        o->fdig = make_font(L"Bahnschrift SemiBold", px, FW_NORMAL);
        if (!font_is(dc, o->fdig, L"Bahnschrift SemiBold")) {
            DeleteObject(o->fdig);
            o->fdig = make_font(L"Segoe UI", px, FW_SEMIBOLD);
        }
        HGDIOBJ old = SelectObject(dc, o->fdig);
        SIZE sz; int dw = 0;
        for (wchar_t c = L'0'; c <= L'9'; c++) {
            GetTextExtentPoint32W(dc, &c, 1, &sz);
            if (sz.cx > dw) dw = sz.cx;
        }
        GetTextExtentPoint32W(dc, L":", 1, &sz);
        o->dw = dw; o->cw = sz.cx;
        GLYPHMETRICS gm;
        MAT2 id = { {0, 1}, {0, 0}, {0, 0}, {0, 1} };
        if (GetGlyphOutlineW(dc, L'0', GGO_METRICS, &gm, 0, NULL, &id) != GDI_ERROR)
            o->capy = gm.gmptGlyphOrigin.y - (int)gm.gmBlackBoxY / 2;
        else
            o->capy = px * 35 / 100;
        SelectObject(dc, old);
        if (4 * dw + o->cw <= width * 94 / 100 || px < 12) break;
        DeleteObject(o->fdig);
        px = px * 92 / 100;
    }

    int bh = L.btn[0].bottom - L.btn[0].top;
    o->fico = make_font(g_icon_face, bh * 40 / 100, FW_NORMAL);
    ReleaseDC(NULL, dc);
}

/* ---- overlays: drawing ------------------------------------------------- */

static void fill(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    RECT rc = { l, t, r, b };
    SetDCBrushColor(dc, c);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
}

/* A flat-top hexagon filling cell r, drawn straight into a 32-bit DIB with
   4x4 supersampling so its edges are smooth. */
static void put_hex(BYTE *bits, int w, RECT r, COLORREF c)
{
    const double s3 = 1.7320508075688772;
    double cx = (r.left + r.right) / 2.0, cy = (r.top + r.bottom) / 2.0;
    double R = fmin((r.right - r.left) / 2.0, (r.bottom - r.top) / s3) * 0.86;   /* a small gap between stacked hexagons */
    for (int y = r.top; y < r.bottom; y++) {
        for (int x = r.left; x < r.right; x++) {
            int n = 0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) {
                    double ax = fabs(x + (i + 0.5) / 4 - cx), ay = fabs(y + (j + 0.5) / 4 - cy);
                    if (ay <= s3 / 2 * R && s3 * ax + ay <= s3 * R) n++;
                }
            if (!n) continue;
            BYTE *p = bits + ((size_t)y * w + x) * 4;
            p[0] = (BYTE)((p[0] * (16 - n) + GetBValue(c) * n) / 16);
            p[1] = (BYTE)((p[1] * (16 - n) + GetGValue(c) * n) / 16);
            p[2] = (BYTE)((p[2] * (16 - n) + GetRValue(c) * n) / 16);
        }
    }
}

/* Draws the panel twice: once in colour, once as a white-on-black mask of
   what must stay solid (digits, buttons, progress). The mask, widened by a
   few pixels for the digits' outline, becomes the alpha channel. */
static void render(Overlay *o)
{
    if (!o->hwnd || o->w <= 0) return;
    int w = o->w, h = o->h, n = w * h;
    Layout L; layout(o, &L);

    int left = left_ms(), secs = (left + 999) / 1000, flash = flash_phase();
    COLORREF bg = C_BG, ink = C_INK;
    if (g_done) {
        ink = C_RED;
        if (flash == 2) { bg = C_REDBG; ink = C_WHITE; }
    } else if (g_running && secs <= 60) {
        ink = C_AMBER;
    } else if (!g_running && left < g_total * 1000) {
        ink = C_PAUSED;
    }

    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(NULL), m = CreateCompatibleDC(screen);
    BYTE *px = NULL, *mk = NULL;
    HBITMAP bc = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    HBITMAP bk = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&mk, NULL, 0);
    BYTE *cov = malloc(n), *tmp = malloc(n), *halo = malloc(n);
    HGDIOBJ old = NULL;
    if (!bc || !bk || !cov || !tmp || !halo) goto out;

    wchar_t t[6];
    wsprintfW(t, L"%02d:%02d", secs / 60, secs % 60);
    const wchar_t *glyph[BTN_COUNT] = { g_running ? L"" : L"", L"", L"" };
    int gone = g_total > 0 ? (int)((long long)(w - 2) * (g_total * 1000 - left) / (g_total * 1000)) : 0;

    for (int pass = 0; pass < 2; pass++) {
        BOOL mask = pass == 0;
        BYTE *bits = mask ? mk : px;
        HGDIOBJ prev = SelectObject(m, mask ? bk : bc);
        if (!old) old = prev;

        fill(m, 0, 0, w, h, mask ? RGB(0, 0, 0) : bg);
        if (!mask) {
            fill(m, 0, 0, w, 1, C_EDGE); fill(m, 0, h - 1, w, h, C_EDGE);
            fill(m, 0, 0, 1, h, C_EDGE); fill(m, w - 1, 0, w, h, C_EDGE);
            fill(m, 1, h - 1 - L.barh, w - 1, h - 1, C_TRACK);
        }
        fill(m, 1, h - 1 - L.barh, 1 + gone, h - 1, mask ? C_WHITE : ink);

        /* Hexagon buttons, then their icons on top. */
        GdiFlush();
        for (int i = 0; i < BTN_COUNT; i++)
            put_hex(bits, w, L.btn[i], mask ? C_WHITE
                    : i == BTN_RESET && reset_armed() ? C_AMBER
                    : o->hover == i ? C_HEXHOT : C_HEX);

        SetBkMode(m, TRANSPARENT);
        SelectObject(m, o->fico);
        SetTextAlign(m, TA_LEFT | TA_TOP);
        for (int i = 0; i < BTN_COUNT; i++) {
            RECT r = L.btn[i];
            SetTextColor(m, mask ? C_WHITE : i == BTN_RESET && reset_armed() ? C_BG : C_GLYPH);
            DrawTextW(m, glyph[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }

        /* Digits in fixed slots, so the time does not wobble as it changes. */
        SelectObject(m, o->fdig);
        SetTextColor(m, mask ? C_WHITE : ink);
        SetTextAlign(m, TA_BASELINE | TA_CENTER);
        int x = colon_x(o, &L) - 2 * o->dw - o->cw / 2;
        int base = (L.digits.top + L.digits.bottom) / 2 + o->capy;
        BOOL blink = colon_off();
        for (int i = 0; i < 5; i++) {
            int slot = i == 2 ? o->cw : o->dw;
            if (i != 2 || !blink) TextOutW(m, x + slot / 2, base, &t[i], 1);
            x += slot;
        }
        GdiFlush();
    }

    /* Alpha: the solid parts, a dark outline around them, and the panel. */
    for (int i = 0; i < n; i++) cov[i] = mk[i * 4 + 2];
    int r = h / 30 > 2 ? h / 30 : 2;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            BYTE v = 0;
            for (int d = -r; d <= r; d++) {
                int xx = x + d;
                if (xx >= 0 && xx < w && cov[y * w + xx] > v) v = cov[y * w + xx];
            }
            tmp[y * w + x] = v;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            BYTE v = 0;
            for (int d = -r; d <= r; d++) {
                int yy = y + d;
                if (yy >= 0 && yy < h && tmp[yy * w + x] > v) v = tmp[yy * w + x];
            }
            halo[y * w + x] = v;
        }

    int pct = g_opacity;
    if (o->inside && pct < HOVER_OPACITY) pct = HOVER_OPACITY;
    if (flash == 2 && pct < 92) pct = 92;
    int pa = pct * 255 / 100;
    for (int i = 0; i < n; i++) {
        int a = pa, hl = halo[i] * HALO_OPACITY / 100;
        if (hl > a) a = hl;
        if (cov[i] > a) a = cov[i];
        BYTE *p = px + (size_t)i * 4;
        p[0] = (BYTE)(p[0] * a / 255);
        p[1] = (BYTE)(p[1] * a / 255);
        p[2] = (BYTE)(p[2] * a / 255);
        p[3] = (BYTE)a;
    }

    SelectObject(m, bc);
    {
        POINT src = { 0, 0 };
        SIZE sz = { w, h };
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(o->hwnd, screen, NULL, &sz, m, &src, 0, &bf, ULW_ALPHA);
    }

out:
    if (old) SelectObject(m, old);
    if (bc) DeleteObject(bc);
    if (bk) DeleteObject(bk);
    free(cov); free(tmp); free(halo);
    DeleteDC(m);
    ReleaseDC(NULL, screen);
}

static void redraw_all(void)
{
    for (int i = 0; i < g_nov; i++)
        if (g_ov[i].hwnd) render(&g_ov[i]);
}

/* ---- overlays: windows ------------------------------------------------- */

static const wchar_t *play_tip(void)
{
    static wchar_t tip[48];
    wsprintfW(tip, L"%s  (Ctrl+Alt+S)", start_word());
    return tip;
}

static void tips_sync(Overlay *o, BOOL add)
{
    const wchar_t *text[BTN_COUNT] = {
        play_tip(),
        reset_armed() ? L"Click again to reset" : L"Reset  (Ctrl+Alt+R)",
        L"Hide to tray  (Ctrl+Alt+H)"
    };
    Layout L; layout(o, &L);
    for (int i = 0; i < BTN_COUNT; i++) {
        TOOLINFOW ti = { sizeof ti };
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = o->hwnd;
        ti.uId = (UINT_PTR)(i + 1);
        ti.rect = L.btn[i];
        ti.lpszText = (LPWSTR)text[i];
        SendMessageW(o->tip, add ? TTM_ADDTOOLW : TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
        if (!add) SendMessageW(o->tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
    }
}

static void place(Overlay *o)
{
    o->h = o->monh * 85 / 1000 * g_scale / 100;
    if (o->h < 85) o->h = 85;   /* keeps each button at least 24x24 px */
    o->w = o->h * 29 / 10;
    int m = o->h / 4;
    BOOL right = g_corner == CORNER_TR || g_corner == CORNER_BR;
    BOOL bottom = g_corner == CORNER_BR || g_corner == CORNER_BL;
    int x = right ? o->work.right - o->w - m : o->work.left + m;
    int y = bottom ? o->work.bottom - o->h - m : o->work.top + m;
    make_fonts(o);
    SetWindowPos(o->hwnd, HWND_TOPMOST, x, y, o->w, o->h, SWP_NOACTIVATE);
    if (o->tip) tips_sync(o, FALSE);
    render(o);
}

static BOOL CALLBACK mon_cb(HMONITOR hm, HDC dc, LPRECT r, LPARAM lp)
{
    (void)dc; (void)r; (void)lp;
    if (g_nov >= MAX_MON) return FALSE;
    MONITORINFO mi = { sizeof mi };
    if (!GetMonitorInfoW(hm, &mi)) return TRUE;
    Overlay *o = &g_ov[g_nov++];
    memset(o, 0, sizeof *o);
    o->work = mi.rcWork;
    o->monh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    o->hover = o->press = -1;
    return TRUE;
}

static void destroy_overlays(void)
{
    for (int i = 0; i < g_nov; i++) {
        if (g_ov[i].hwnd) DestroyWindow(g_ov[i].hwnd);   /* takes its tooltip with it */
        if (g_ov[i].fdig) DeleteObject(g_ov[i].fdig);
        if (g_ov[i].fico) DeleteObject(g_ov[i].fico);
    }
    g_nov = 0;
}

static void build_overlays(void)
{
    destroy_overlays();
    EnumDisplayMonitors(NULL, NULL, mon_cb, 0);
    for (int i = 0; i < g_nov; i++) {
        Overlay *o = &g_ov[i];
        o->hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                                  OVL_CLASS, APP_NAME, WS_POPUP, 0, 0, 10, 10,
                                  NULL, NULL, g_inst, o);
        if (!o->hwnd) continue;
        o->tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
                                 WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                 CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                 o->hwnd, NULL, g_inst, NULL);
        place(o);
        if (o->tip) tips_sync(o, TRUE);
        if (g_visible) ShowWindow(o->hwnd, SW_SHOWNOACTIVATE);
    }
}

/* Something else may have come to the front since (a slideshow starting is
   the usual one), so put the overlays back on top now and then. */
static void keep_on_top(void)
{
    if (!g_visible || g_menu_open) return;
    for (int i = 0; i < g_nov; i++)
        if (g_ov[i].hwnd && !g_ov[i].dragging)
            SetWindowPos(g_ov[i].hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

/* ---- tray -------------------------------------------------------------- */

static void tray_tip(void)
{
    int s = shown_secs();
    const wchar_t *state = g_done ? L"time up" : g_running ? L"running" : is_paused() ? L"paused" : L"ready";
    wsprintfW(g_nid.szTip, L"%s  %02d:%02d %s", APP_NAME, s / 60, s % 60, state);
    g_nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void tray_add(void)
{
    g_nid.cbSize = sizeof g_nid;
    g_nid.hWnd = g_main;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    lstrcpyW(g_nid.szTip, APP_NAME);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

/* ---- actions ----------------------------------------------------------- */

static void changed(void)
{
    for (int i = 0; i < g_nov; i++)
        if (g_ov[i].tip) tips_sync(&g_ov[i], FALSE);
    redraw_all();
    tray_tip();
}

static void set_visible(BOOL on)
{
    g_visible = on;
    reg_set(L"Visible", on);
    for (int i = 0; i < g_nov; i++)
        if (g_ov[i].hwnd) ShowWindow(g_ov[i].hwnd, on ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (on) keep_on_top();
}

static void start_pause(void)
{
    if (g_running) {
        g_left_ms = left_ms();
        g_running = FALSE;
    } else {
        if (g_done || g_left_ms <= 0) { g_left_ms = g_total * 1000; g_done = FALSE; }
        stop_beep();
        g_end_ms = GetTickCount64() + (ULONGLONG)g_left_ms;
        g_running = TRUE;
    }
    changed();
}

static void reset(void)
{
    g_reset_armed = 0;
    stop_beep();
    g_running = g_done = FALSE;
    g_left_ms = g_total * 1000;
    changed();
}

static void set_total(int secs)
{
    if (secs < MIN_SECS) secs = MIN_SECS;
    if (secs > MAX_SECS) secs = MAX_SECS;
    g_total = secs;
    reg_set(L"Seconds", (DWORD)secs);
    reset();
}

static void set_scale(int pct)
{
    if (pct < 50) pct = 50;
    if (pct > 250) pct = 250;
    g_scale = pct;
    reg_set(L"Scale", (DWORD)pct);
    for (int i = 0; i < g_nov; i++)
        if (g_ov[i].hwnd) place(&g_ov[i]);
}

static void set_opacity(int pct)
{
    g_opacity = pct;
    reg_set(L"Opacity", (DWORD)pct);
    redraw_all();
}

static void time_up(void)
{
    g_running = FALSE;
    g_done = TRUE;
    g_left_ms = 0;
    g_done_at = GetTickCount64();
    if (!g_visible) set_visible(TRUE);
    beep();
    changed();
}

/* ---- "Set time" box: minutes and seconds ------------------------------- */

static HWND add_ctl(HWND parent, const wchar_t *cls, const wchar_t *text, DWORD style, DWORD ex,
                    int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                             parent, (HMENU)(INT_PTR)id, g_inst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_uifont, TRUE);
    return c;
}

static LRESULT CALLBACK set_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            BOOL ok1, ok2;
            int mins = (int)GetDlgItemInt(hwnd, IDC_MIN, &ok1, FALSE);
            int secs = (int)GetDlgItemInt(hwnd, IDC_SEC, &ok2, FALSE);
            if (!ok1) mins = 0;
            if (!ok2) secs = 0;
            if (mins > 99) mins = 99;
            if (secs > 59) secs = 59;
            if (mins * 60 + secs < MIN_SECS) {
                SetDlgItemTextW(hwnd, IDC_NOTE, L"Set at least 10 seconds.");
                MessageBeep(MB_ICONWARNING);
                SetFocus(GetDlgItem(hwnd, IDC_SEC));
                return 0;
            }
            set_total(mins * 60 + secs);
            DestroyWindow(hwnd);
        } else if (LOWORD(wp) == IDCANCEL) {
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_setdlg = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void open_set_time(void)
{
    if (g_setdlg) { SetForegroundWindow(g_setdlg); return; }

    HDC dc = GetDC(NULL);
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
#define U(v) MulDiv((v), dpi, 96)
    if (!g_uifont) {
        NONCLIENTMETRICSW ncm = { sizeof ncm };
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
        ncm.lfMessageFont.lfHeight = -MulDiv(10, dpi, 72);
        g_uifont = CreateFontIndirectW(&ncm.lfMessageFont);
    }

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    const DWORD ex = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST | WS_EX_CONTROLPARENT;
    int cw = U(280), ch = U(156);
    RECT rc = { 0, 0, cw, ch };
    AdjustWindowRectEx(&rc, style, FALSE, ex);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;

    POINT pt; GetCursorPos(&pt);
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    int x = (mi.rcWork.left + mi.rcWork.right - ww) / 2;
    int y = (mi.rcWork.top + mi.rcWork.bottom - wh) / 2;

    HWND d = CreateWindowExW(ex, SET_CLASS, L"Set time", style, x, y, ww, wh, NULL, NULL, g_inst, NULL);
    if (!d) return;
    g_setdlg = d;

    int fw = U(116), gap = U(16);
    add_ctl(d, L"STATIC", L"Minutes", 0, 0, gap, U(14), fw, U(20), -1);
    add_ctl(d, L"STATIC", L"Seconds", 0, 0, gap * 2 + fw, U(14), fw, U(20), -1);
    HWND em = add_ctl(d, L"EDIT", NULL, WS_TABSTOP | ES_NUMBER | ES_CENTER, WS_EX_CLIENTEDGE,
                      gap, U(36), fw, U(28), IDC_MIN);
    HWND es = add_ctl(d, L"EDIT", NULL, WS_TABSTOP | ES_NUMBER | ES_CENTER, WS_EX_CLIENTEDGE,
                      gap * 2 + fw, U(36), fw, U(28), IDC_SEC);
    SendMessageW(em, EM_SETLIMITTEXT, 2, 0);
    SendMessageW(es, EM_SETLIMITTEXT, 2, 0);

    const DWORD ud = UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS;
    HWND um = add_ctl(d, UPDOWN_CLASSW, NULL, ud, 0, 0, 0, 0, 0, IDC_MINSPIN);
    SendMessageW(um, UDM_SETBUDDY, (WPARAM)em, 0);
    SendMessageW(um, UDM_SETRANGE32, 0, 99);
    SendMessageW(um, UDM_SETPOS32, 0, g_total / 60);
    HWND us = add_ctl(d, UPDOWN_CLASSW, NULL, ud, 0, 0, 0, 0, 0, IDC_SECSPIN);
    SendMessageW(us, UDM_SETBUDDY, (WPARAM)es, 0);
    SendMessageW(us, UDM_SETRANGE32, 0, 59);
    SendMessageW(us, UDM_SETPOS32, 0, g_total % 60);

    add_ctl(d, L"STATIC", L"Enter sets the time, Esc cancels.", 0, 0, gap, U(74), cw - 2 * gap, U(20), IDC_NOTE);
    int bw = U(88), bh = U(30), by = ch - gap - bh;
    add_ctl(d, L"BUTTON", L"Set", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, cw - gap - 2 * bw - U(8), by, bw, bh, IDOK);
    add_ctl(d, L"BUTTON", L"Cancel", WS_TABSTOP, 0, cw - gap - bw, by, bw, bh, IDCANCEL);
#undef U

    ShowWindow(d, SW_SHOW);
    SetForegroundWindow(d);
    SetFocus(em);
    SendMessageW(em, EM_SETSEL, 0, -1);
}

/* ---- menu -------------------------------------------------------------- */

static void show_menu(void)
{
    HMENU m = CreatePopupMenu(), times = CreatePopupMenu(), pos = CreatePopupMenu(),
          size = CreatePopupMenu(), bgm = CreatePopupMenu();
    wchar_t label[64];

    wsprintfW(label, L"%s\tCtrl+Alt+S", start_word());
    AppendMenuW(m, MF_STRING, ID_START, label);
    AppendMenuW(m, MF_STRING, ID_RESET, L"Reset\tCtrl+Alt+R");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);

    wsprintfW(label, L"Set minutes and seconds... (now %d:%02d)", g_total / 60, g_total % 60);
    AppendMenuW(m, MF_STRING, ID_SETTIME, label);
    for (int i = 0; i < COUNT(PRESETS); i++) {
        wsprintfW(label, PRESETS[i] == 1 ? L"%d minute" : L"%d minutes", PRESETS[i]);
        AppendMenuW(times, MF_STRING | (g_total == PRESETS[i] * 60 ? MF_CHECKED : 0), ID_PRESET + i, label);
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)times, L"Quick times");

    static const wchar_t *corners[] = { L"Top right", L"Top left", L"Bottom right", L"Bottom left" };
    for (int i = 0; i < 4; i++)
        AppendMenuW(pos, MF_STRING | (g_corner == i ? MF_CHECKED : 0), ID_CORNER + i, corners[i]);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)pos, L"Position");

    AppendMenuW(size, MF_STRING, ID_LARGER, L"Larger\tCtrl+scroll up");
    AppendMenuW(size, MF_STRING, ID_SMALLER, L"Smaller\tCtrl+scroll down");
    AppendMenuW(size, MF_STRING | (g_scale == 100 ? MF_CHECKED : 0), ID_SIZE_DEFAULT, L"Default size");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)size, L"Size");

    for (int i = 0; i < COUNT(OPACITIES); i++) {
        if (OPACITIES[i] == 100) lstrcpyW(label, L"Solid");
        else wsprintfW(label, L"%d%%", OPACITIES[i]);
        AppendMenuW(bgm, MF_STRING | (g_opacity == OPACITIES[i] ? MF_CHECKED : 0), ID_OPACITY + i, label);
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)bgm, L"Background");

    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_SHOW, g_visible ? L"Hide to tray\tCtrl+Alt+H" : L"Show timer\tCtrl+Alt+H");
    AppendMenuW(m, MF_STRING | (autostart_on() ? MF_CHECKED : 0), ID_AUTOSTART, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit Pitch Timer");

    /* A popup menu needs its owner in front to close properly; hand the
       foreground back afterwards so the slideshow keeps the keyboard. */
    HWND prev = GetForegroundWindow();
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_main);
    g_menu_open = TRUE;
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_main, NULL);
    g_menu_open = FALSE;
    PostMessageW(g_main, WM_NULL, 0, 0);
    DestroyMenu(m);   /* destroys the submenus too */
    if (prev && prev != g_main && cmd != ID_EXIT && cmd != ID_SETTIME) SetForegroundWindow(prev);
    if (cmd) SendMessageW(g_main, WM_COMMAND, cmd, 0);
}

/* ---- window procedures ------------------------------------------------- */

static void press(int btn)
{
    if (btn == BTN_PLAY) start_pause();
    else if (btn == BTN_RESET) {
        if (g_running && !reset_armed()) { g_reset_armed = GetTickCount64(); changed(); return; }
        reset();
    }
    else if (btn == BTN_HIDE) set_visible(FALSE);
}

static LRESULT CALLBACK overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Overlay *o = (Overlay *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE:
        o = (Overlay *)((CREATESTRUCTW *)lp)->lpCreateParams;
        o->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)o);
        break;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        ValidateRect(hwnd, NULL);   /* drawn by UpdateLayeredWindow */
        return 0;
    case WM_SETCURSOR:
        if (o && LOWORD(lp) == HTCLIENT) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
            SetCursor(LoadCursorW(NULL, hit(o, pt.x, pt.y) >= 0 ? IDC_HAND : IDC_SIZEALL));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        if (!o) break;
        if (o->dragging) {
            POINT pt; GetCursorPos(&pt);
            SetWindowPos(hwnd, NULL, pt.x - o->grab.x, pt.y - o->grab.y, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        int h = hit(o, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (h != o->hover || !o->inside) { o->hover = h; o->inside = TRUE; render(o); }
        if (!o->tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, hwnd, 0 };
            o->tracking = TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (o) { o->tracking = o->inside = FALSE; o->hover = -1; render(o); }
        return 0;
    case WM_LBUTTONDBLCLK:
        /* Double-click on the digits: type minutes and seconds. */
        if (o && hit(o, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)) < 0) {
            open_set_time();
            return 0;
        }
        /* A quick second click on a button is just a click. */
        /* fall through */
    case WM_LBUTTONDOWN:
        if (!o) break;
        o->press = hit(o, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (o->press < 0) {
            /* Drag the panel by its digits. */
            RECT r; GetWindowRect(hwnd, &r);
            POINT pt; GetCursorPos(&pt);
            o->grab.x = pt.x - r.left;
            o->grab.y = pt.y - r.top;
            o->dragging = TRUE;
        }
        SetCapture(hwnd);
        return 0;
    case WM_LBUTTONUP:
        if (!o) break;
        if (!o->dragging && o->press >= 0 && hit(o, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)) == o->press) {
            int b = o->press;
            o->press = -1;
            ReleaseCapture();
            press(b);
            return 0;
        }
        o->press = -1;
        o->dragging = FALSE;
        ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        if (o) { o->dragging = FALSE; o->press = -1; }
        return 0;
    case WM_RBUTTONUP:
        show_menu();
        return 0;
    case WM_MOUSEWHEEL: {
        /* While stopped: scroll over the minutes for +/- 1 minute, over the
           seconds for +/- 5 seconds (Shift: 1 second). Ctrl+scroll: size. */
        if (!o) break;
        g_wheel += GET_WHEEL_DELTA_WPARAM(wp);
        int steps = g_wheel / WHEEL_DELTA;
        if (!steps) return 0;
        g_wheel -= steps * WHEEL_DELTA;
        WORD keys = GET_KEYSTATE_WPARAM(wp);
        if (keys & MK_CONTROL) { set_scale(g_scale + steps * 10); return 0; }
        if (g_running || is_paused()) return 0;   /* never wipe a run in progress */
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        Layout L; layout(o, &L);
        int step = pt.x < colon_x(o, &L) ? 60 : (keys & MK_SHIFT) ? 1 : 5;
        set_total(g_total + steps * step);
        return 0;
    }
    case WM_DPICHANGED:
        return 0;   /* sized from the monitor's pixels, not its DPI */
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_msg_show && g_msg_show) { set_visible(TRUE); return 0; }
    if (msg == g_msg_taskbar && g_msg_taskbar) { tray_add(); tray_tip(); return 0; }

    switch (msg) {
    case WM_TIMER:
        if (wp == 1) {
            static int last = -1, ticks;
            if (g_running && left_ms() == 0) time_up();
            int key = shown_secs() * 64 + reset_armed() * 32 + colon_off() * 16
                    + flash_phase() * 4 + g_running * 2 + g_done;
            if (key != last) {
                if ((last & 32) && !reset_armed()) changed();   /* tooltip back to "Reset" */
                last = key;
                redraw_all();
                tray_tip();
            }
            if (++ticks >= 10) { ticks = 0; keep_on_top(); }
        } else if (wp == 2) {
            KillTimer(hwnd, 2);
            build_overlays();
        }
        return 0;
    case WM_DISPLAYCHANGE:
        SetTimer(hwnd, 2, 700, NULL);   /* let the new screen layout settle */
        return 0;
    case WM_HOTKEY:
        if (wp == HK_START) start_pause();
        else if (wp == HK_RESET) reset();
        else if (wp == HK_SHOW) set_visible(!g_visible);
        return 0;
    case WM_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP) set_visible(!g_visible);
        else if (LOWORD(lp) == WM_RBUTTONUP) show_menu();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == ID_START) start_pause();
        else if (id == ID_RESET) reset();
        else if (id == ID_SETTIME) open_set_time();
        else if (id == ID_SHOW) set_visible(!g_visible);
        else if (id == ID_AUTOSTART) autostart_set(!autostart_on());
        else if (id == ID_EXIT) DestroyWindow(hwnd);
        else if (id == ID_LARGER) set_scale(g_scale + 10);
        else if (id == ID_SMALLER) set_scale(g_scale - 10);
        else if (id == ID_SIZE_DEFAULT) set_scale(100);
        else if (id >= ID_PRESET && id < ID_PRESET + COUNT(PRESETS))
            set_total(PRESETS[id - ID_PRESET] * 60);
        else if (id >= ID_OPACITY && id < ID_OPACITY + COUNT(OPACITIES))
            set_opacity(OPACITIES[id - ID_OPACITY]);
        else if (id >= ID_CORNER && id < ID_CORNER + 4) {
            g_corner = id - ID_CORNER;
            reg_set(L"Corner", (DWORD)g_corner);
            for (int i = 0; i < g_nov; i++)
                if (g_ov[i].hwnd) place(&g_ov[i]);   /* also undoes any dragging */
        }
        return 0;
    }
    case WM_DESTROY:
        stop_beep();
        if (g_setdlg) DestroyWindow(g_setdlg);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        destroy_overlays();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---- start ------------------------------------------------------------- */

/* Optional arguments: a duration ("8", "8:00", "0:30") and /start. */
static void parse_args(BOOL *autostart)
{
    int argc;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"/start") == 0 || _wcsicmp(argv[i], L"--start") == 0) {
            *autostart = TRUE;
        } else if (iswdigit(argv[i][0])) {
            wchar_t *end;
            long mins = wcstol(argv[i], &end, 10), secs = 0;
            if (*end == L':') secs = wcstol(end + 1, NULL, 10);
            g_total = (int)(mins * 60 + secs);
            if (g_total < MIN_SECS) g_total = MIN_SECS;
            if (g_total > MAX_SECS) g_total = MAX_SECS;
        }
    }
    LocalFree(argv);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)cmd; (void)show;
    g_inst = inst;
    g_msg_show = RegisterWindowMessageW(L"PitchTimer.Show");
    g_msg_taskbar = RegisterWindowMessageW(L"TaskbarCreated");

    /* One copy only: running the exe again brings the timer back. */
    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\PitchTimer.Single");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(MAIN_CLASS, NULL);
        if (other) PostMessageW(other, g_msg_show, 0, 0);
        return 0;
    }

    g_total = (int)reg_get(L"Seconds", 480);
    if (g_total < MIN_SECS || g_total > MAX_SECS) g_total = 480;
    g_corner = (int)reg_get(L"Corner", CORNER_BR) & 3;
    g_scale = (int)reg_get(L"Scale", 100);
    if (g_scale < 50 || g_scale > 250) g_scale = 100;
    g_opacity = (int)reg_get(L"Opacity", 10);
    if (g_opacity < 5 || g_opacity > 100) g_opacity = 10;
    g_visible = reg_get(L"Visible", 1) != 0;
    BOOL start_now = FALSE;
    parse_args(&start_now);
    g_left_ms = g_total * 1000;

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    /* Prefer the Windows 11 icon font, fall back to Windows 10's. */
    {
        HDC dc = GetDC(NULL);
        HFONT f = make_font(g_icon_face, 16, FW_NORMAL);
        if (!font_is(dc, f, g_icon_face)) g_icon_face = L"Segoe MDL2 Assets";
        DeleteObject(f);
        ReleaseDC(NULL, dc);
    }

    build_beep();

    WNDCLASSEXW wc = { sizeof wc };
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpfnWndProc = main_proc;
    wc.lpszClassName = MAIN_CLASS;
    RegisterClassExW(&wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = overlay_proc;
    wc.lpszClassName = OVL_CLASS;
    RegisterClassExW(&wc);
    wc.style = 0;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpfnWndProc = set_proc;
    wc.lpszClassName = SET_CLASS;
    RegisterClassExW(&wc);

    /* A plain hidden top-level window (not message-only), so it hears
       display changes and the taskbar restarting. */
    g_main = CreateWindowExW(WS_EX_TOOLWINDOW, MAIN_CLASS, APP_NAME, WS_POPUP,
                             0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_main) return 1;

    tray_add();
    RegisterHotKey(g_main, HK_START, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');
    RegisterHotKey(g_main, HK_RESET, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'R');
    RegisterHotKey(g_main, HK_SHOW, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H');

    build_overlays();
    if (start_now) start_pause();
    tray_tip();
    SetTimer(g_main, 1, 100, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (g_setdlg && IsDialogMessageW(g_setdlg, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    free(g_wav);
    if (g_uifont) DeleteObject(g_uifont);
    if (mutex) CloseHandle(mutex);
    return 0;
}
