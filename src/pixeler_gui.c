/* pixeler_gui.c - Pixel-Art Custom-Shaped Tablet GUI for Pixeler Studio.
 * Features:
 *   - Frameless rounded pixel-art tablet window with true chroma-key transparency
 *   - Protruding circular pixel Minimize (-) and Close (x) buttons on upper-right rim
 *   - Draggable top handlebar with centered Concept #5 Bayer Mascot Logo
 *   - Live animated pixel-art fish aquarium (interactive: click to feed fish!)
 *   - Custom pixel-art mouse cursors (arrow, hand, crosshair)
 *   - Full Pixeler feature parity (palettes, Bayer/Atkinson dithering, FX, HTML,
 *     video input, all 6 terminal preview styles, TUI editor, webcam, overlay, call)
 *
 * Build (gcc/mingw):
 *   windres pixeler.rc -O coff -o pixeler_res.o
 *   gcc -O2 -Wall -Wextra -std=c99 pixeler_gui.c pixeler_core.c pixeler_res.o \
 *       -o pixeler_gui.exe -lm -mwindows -lgdi32 -lcomdlg32 -lcomctl32 -lshell32 -lmsimg32
 */

#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include "pixeler_core.h"
#include "pixeler_mascot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define CLIENT_W 1226
#define CLIENT_H 716

/* Custom rounded tablet silhouette inside transparent chroma-key canvas */
#define TAB_X    12
#define TAB_Y    20
#define TAB_W    1178
#define TAB_H    682
#define TAB_RAD  50

/* Top handlebar elements */
#define BAR_H    68
#define LOGO_X   566
#define LOGO_Y   10
#define LOGO_W   70
#define LOGO_H   70

#define TANK_X   690
#define TANK_Y   28
#define TANK_W   248
#define TANK_H   50
#define TANK_PX  2   /* 2x2 pixel grid -> 124 x 25 logical pixel aquarium! */
#define AQ_W     (TANK_W / TANK_PX)
#define AQ_H     (TANK_H / TANK_PX)

/* Protruding circular window buttons on upper-right rim (exact match to sketch) */
#define MIN_CX   1146
#define MIN_CY   32
#define MIN_R    18

#define CLS_CX   1186
#define CLS_CY   58
#define CLS_R    24

/* Inner "the app" recessed screen frame */
#define APP_X    36
#define APP_Y    94
#define APP_W    1130
#define APP_H    584

#define SCR_X    490
#define SCR_Y    108
#define SCR_W    662
#define SCR_H    528

/* Chroma-key transparent color (NEVER use this exact RGB in any UI pixel!) */
#define COL_KEY         RGB(255, 0, 255)

/* Pixel-Art Tablet Palette */
#define COL_SHELL       RGB(31, 37, 48)
#define COL_SHELL_HI    RGB(62, 74, 92)
#define COL_SHELL_LO    RGB(16, 20, 26)
#define COL_APP_BG      RGB(18, 22, 29)
#define COL_PANEL       RGB(25, 30, 39)
#define COL_PANEL_EDGE  RGB(48, 57, 72)
#define COL_WELL        RGB(11, 14, 19)
#define COL_OUTLINE     RGB(4, 6, 9)
#define COL_TEXT        RGB(234, 240, 248)
#define COL_TEXT_DIM    RGB(140, 152, 172)
#define COL_ACID        RGB(216, 255, 42)
#define COL_AMBER       RGB(255, 184, 52)
#define COL_CYAN        RGB(64, 224, 255)
#define COL_GREEN       RGB(86, 255, 146)
#define COL_CORAL       RGB(255, 86, 128)   /* not magenta key! */
#define COL_VIOLET      RGB(172, 128, 255)
#define COL_ORANGE      RGB(255, 122, 54)

/* Control IDs */
#define IDC_BTN_OPEN       101
#define IDC_BTN_SAVE       102
#define IDC_BTN_HTML       103
#define IDC_COMBO_MODE     104
#define IDC_FADER_SCALE    105
#define IDC_FADER_LEVELS   106
#define IDC_FADER_SPEED    107
#define IDC_BTN_NEAREST    108
#define IDC_BTN_ANIM       109
#define IDC_BTN_PREV       110
#define IDC_BTN_NEXT       111

#define IDC_BTN_USE_PAL    120
#define IDC_BTN_ADD_COLOR  122
#define IDC_BTN_PICK       123
#define IDC_BTN_CLEAR_PAL  124
#define IDC_EDIT_HEX       126
#define IDC_BTN_HEX_ADD    127
#define IDC_COMBO_PRESET   128
#define IDC_COMBO_DITHER   129
#define IDC_BTN_DUOTONE    130
#define IDC_SWATCH_GRID    131
#define IDC_BTN_REVEAL     132

#define IDC_FADER_PXSIZE   141
#define IDC_FADER_CONTRAST 143
#define IDC_FADER_SCAN     145
#define IDC_FADER_GLITCH   147
#define IDC_FADER_RGBSHIFT 149
#define IDC_FADER_VIGNETTE 151
#define IDC_BTN_RESET_FX   152

#define IDC_COMBO_STYLE    160
#define IDC_BTN_MONO       161

#define IDC_BTN_TERM_PLAY  170
#define IDC_BTN_TUI        171
#define IDC_BTN_WEBCAM     172
#define IDC_BTN_OVERLAY    173
#define IDC_BTN_CALL       174

/* Call dialog IDs */
#define IDC_CALL_PEER      301
#define IDC_CALL_PORT      302
#define IDC_CALL_USE_SRC   303
#define IDC_CALL_OK        304
#define IDC_CALL_CANCEL    305

#define TIMER_PLAY         1
#define TIMER_DEBOUNCE     2
#define TIMER_AQUARIUM     3

#define SWATCH_SIZE        26
#define SWATCH_GAP         4
#define SWATCH_PAD         5

#define WM_FADER_CHANGE    (WM_APP + 1)

typedef enum {
    PSTYLE_PIXELS = 0,
    PSTYLE_BLOCKS = 1,
    PSTYLE_BRAILLE = 2,
    PSTYLE_ASCII = 3,
    PSTYLE_SHADES = 4,
    PSTYLE_MATRIX = 5,
    PSTYLE_EDGE = 6
} PreviewStyle;

typedef struct {
    int min_v, max_v, val;
    int dragging;
    char label[28];
    char unit[12];
    COLORREF accent;
    HWND hwnd;
    int id;
    int is_speed;
} FaderState;

typedef struct {
    int id;
    const char *text;
    COLORREF cap_base;
    COLORREF accent_col;
    int has_led;
    int is_on;
    int pressed;
    int hover;
    HWND hwnd;
} BtnMeta;

#define MAX_BTNS 24
static BtnMeta g_btns[MAX_BTNS];
static int g_btn_cnt = 0;

static FaderState g_f_scale, g_f_levels, g_f_speed;
static FaderState g_f_pxsize, g_f_contrast, g_f_scan, g_f_glitch, g_f_rgbshift, g_f_vign;

static HWND g_hwnd;
static HWND g_combo_mode, g_combo_preset, g_combo_dither, g_combo_style;
static HWND g_edit_hex, g_swatch_grid;

static HFONT g_font, g_font_bold, g_font_small, g_font_mono, g_font_px;
static HBRUSH g_checker_brush, g_well_brush, g_key_brush, g_edit_brush;
static HCURSOR g_cur_arrow, g_cur_hand, g_cur_cross;
static HBITMAP g_tablet_bmp;
static HDC g_tablet_dc;

/* Aquarium live simulation state */
typedef struct {
    float x, y;
    float vx;
    float bob_phase;
    float bob_amp;
    int size;        /* 0 = small, 1 = medium */
    COLORREF body;
    COLORREF stripe;
    COLORREF fin;
} Fish;

typedef struct {
    float x, y;
    float vy;
    int big;
} Bubble;

typedef struct {
    float x, y;
    int active;
} FoodPellet;

#define NUM_FISH 5
#define NUM_BUBBLES 14
#define MAX_FOOD 6
static Fish g_fish[NUM_FISH];
static Bubble g_bubbles[NUM_BUBBLES];
static FoodPellet g_food[MAX_FOOD];
static int g_aq_tick = 0;
static HDC g_aq_dc;
static HBITMAP g_aq_bmp;
static unsigned char *g_aq_bits;

static int g_hover_min = 0, g_hover_cls = 0;

static Animation g_src, g_cur;
static int g_have_src = 0, g_have_out = 0;
static int g_preview_frame = 0;
static int g_playing = 1;
static int g_dirty = 0;
static int g_tick = 0;

static PixelerPalette g_palette;
static int g_use_palette = 0;
static int g_preset_sel = -1;
static PixelerDither g_dither_mode = PIXELER_DITHER_NONE;
static int g_duotone = 0;
static int g_nearest = 1;
static PreviewStyle g_preview_style = PSTYLE_PIXELS;
static int g_mono = 0;
static int g_picking = 0;
static COLORREF g_custom_colors[16];
static int g_swatch_hover = -1;
static int g_swatch_scroll = 0;
static int g_prev_dx = 0, g_prev_dy = 0, g_prev_dw = 0, g_prev_dh = 0;

static char g_input_path[1024];
static char g_output_path[1024];
static char g_exe_dir[1024];
static char g_output_dir[1024];
static char g_last_dir[1024];
static char g_initial_file[1024];
static char g_status[512] = "READY — CLICK AQUARIUM TO FEED FISH, DRAG TOP BAR TO MOVE";

static HDC g_back_dc;
static HBITMAP g_back_bmp;
static int g_back_w, g_back_h;
static HDC g_img_dc;
static HBITMAP g_img_bmp;
static unsigned char *g_img_bits;
static int g_img_w, g_img_h;

static char g_call_peer[128] = "";
static char g_call_port[16] = "5555";
static int g_call_use_src = 0;
static int g_call_accepted = 0;

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */

static COLORREF mix_col(COLORREF a, COLORREF b, int t256) {
    int r = (GetRValue(a) * (256 - t256) + GetRValue(b) * t256) >> 8;
    int g = (GetGValue(a) * (256 - t256) + GetGValue(b) * t256) >> 8;
    int bl = (GetBValue(a) * (256 - t256) + GetBValue(b) * t256) >> 8;
    return RGB(r, g, bl);
}

static unsigned int px_hash(unsigned int x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16; return x;
}

static int rgb_luma(int r, int g, int b) {
    return (r * 77 + g * 150 + b * 29) >> 8;
}

static void fill_rect_rgb(HDC dc, int x, int y, int w, int h, COLORREF col) {
    RECT r = {x, y, x + w, y + h};
    HBRUSH br = CreateSolidBrush(col);
    FillRect(dc, &r, br);
    DeleteObject(br);
}

/* Chunky stepped pixel-art box with hard outline and 2px crisp bevel */
static void draw_px_box(HDC dc, int x, int y, int w, int h,
                        COLORREF fill, COLORREF border, COLORREF hi, COLORREF lo) {
    fill_rect_rgb(dc, x, y, w, h, border);
    fill_rect_rgb(dc, x + 2, y + 2, w - 4, h - 4, fill);
    if (hi != fill) {
        fill_rect_rgb(dc, x + 2, y + 2, w - 4, 2, hi);
        fill_rect_rgb(dc, x + 2, y + 2, 2, h - 4, hi);
    }
    if (lo != fill) {
        fill_rect_rgb(dc, x + 2, y + h - 4, w - 4, 2, lo);
        fill_rect_rgb(dc, x + w - 4, y + 2, 2, h - 4, lo);
    }
}

static void draw_px_panel(HDC dc, int x, int y, int w, int h, const char *title) {
    /* hard pixel drop shadow */
    fill_rect_rgb(dc, x + 3, y + 3, w, h, COL_OUTLINE);
    draw_px_box(dc, x, y, w, h, COL_PANEL, COL_OUTLINE, COL_PANEL_EDGE, RGB(14, 17, 22));
    if (title && title[0]) {
        /* Crisp acid-lime pixel bullet + label (DT_NOPREFIX so '&' shows!) */
        fill_rect_rgb(dc, x + 10, y + 9, 4, 4, COL_ACID);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, COL_ACID);
        SelectObject(dc, g_font_small);
        RECT tr = {x + 19, y + 3, x + w - 10, y + 18};
        DrawTextA(dc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        /* Dashed pixel divider */
        for (int xx = x + 10; xx < x + w - 10; xx += 4) {
            fill_rect_rgb(dc, xx, y + 20, 2, 1, COL_PANEL_EDGE);
        }
    }
}

/* ------------------------------------------------------------------ */
/* custom pixel-art cursors (32x32 ARGB)                              */
/* ------------------------------------------------------------------ */

static HCURSOR make_pixel_cursor(const char *grid[16], int hot_x, int hot_y,
                                 COLORREF col_a, COLORREF col_b, COLORREF col_o) {
    const int sz = 32;
    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof(bi));
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = sz;
    bi.bV5Height = -sz;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void *bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP hcol = CreateDIBSection(hdc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, hdc);
    if (!hcol || !bits) return LoadCursor(NULL, IDC_ARROW);

    unsigned int *px = (unsigned int *)bits;
    memset(px, 0, (size_t)sz * sz * 4);
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16 && grid[y][x]; x++) {
            char ch = grid[y][x];
            if (ch == '.' || ch == ' ') continue;
            COLORREF c = (ch == '#') ? col_o : (ch == 'X' ? col_a : col_b);
            unsigned int argb = 0xFF000000u |
                                ((unsigned int)GetRValue(c) << 16) |
                                ((unsigned int)GetGValue(c) << 8) |
                                (unsigned int)GetBValue(c);
            /* Scale 16x16 crisp pixel sprite -> 32x32 (2x2 blocks) */
            for (int dy = 0; dy < 2; dy++) {
                for (int dx = 0; dx < 2; dx++) {
                    px[(y * 2 + dy) * sz + (x * 2 + dx)] = argb;
                }
            }
        }
    }
    HBITMAP hmask = CreateBitmap(sz, sz, 1, 1, NULL);
    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    ii.fIcon = FALSE;
    ii.xHotspot = (DWORD)(hot_x * 2);
    ii.yHotspot = (DWORD)(hot_y * 2);
    ii.hbmMask = hmask;
    ii.hbmColor = hcol;
    HCURSOR cur = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(hcol);
    DeleteObject(hmask);
    return cur ? cur : LoadCursor(NULL, IDC_ARROW);
}

static void init_pixel_cursors(void) {
    static const char *ARROW_SPR[16] = {
        "#...............",
        "##..............",
        "#W#.............",
        "#WX#............",
        "#WXX#...........",
        "#WXXX#..........",
        "#WXXXX#.........",
        "#WXXXXX#........",
        "#WXXXXXX#.......",
        "#WXXXX###.......",
        "#WX#XX#.........",
        "#W#.#XX#........",
        "##..#XX#........",
        ".....###........",
        "................",
        "................"
    };
    static const char *HAND_SPR[16] = {
        "....##..........",
        "...#XX#.........",
        "...#WX#.........",
        "...#WX###.......",
        "...#WX#X###.....",
        ".###WXXXX#X#....",
        "#X##WXXXXXX#....",
        "#WX#XXXXXXX#....",
        "#WXXXXXXXXX#....",
        ".#XXXXXXXXX#....",
        "..#XXXXXXXX#....",
        "..#XXXXXXXX#....",
        "...#XXXXXX#.....",
        "...########.....",
        "................",
        "................"
    };
    static const char *CROSS_SPR[16] = {
        "......###.......",
        "......#X#.......",
        "......#X#.......",
        "......#X#.......",
        "......#X#.......",
        "......#.#.......",
        "######...######.",
        "#XXXX#.#.#XXXX#.",
        "######...######.",
        "......#.#.......",
        "......#X#.......",
        "......#X#.......",
        "......#X#.......",
        "......#X#.......",
        "......###.......",
        "................"
    };
    g_cur_arrow = make_pixel_cursor(ARROW_SPR, 0, 0, COL_ACID, RGB(255, 255, 255), COL_OUTLINE);
    g_cur_hand  = make_pixel_cursor(HAND_SPR,  4, 0, COL_ACID, RGB(255, 255, 255), COL_OUTLINE);
    g_cur_cross = make_pixel_cursor(CROSS_SPR, 7, 7, COL_CYAN, RGB(255, 255, 255), COL_OUTLINE);
}

/* ------------------------------------------------------------------ */
/* live animated pixel-art fish aquarium!                             */
/* ------------------------------------------------------------------ */

static void aq_init(void) {
    g_fish[0] = (Fish){18.0f,  9.0f,  0.42f, 0.0f, 1.4f, 1, RGB(58, 198, 255), RGB(26, 126, 204), RGB(130, 232, 255)};
    g_fish[1] = (Fish){54.0f, 15.0f, -0.34f, 1.4f, 1.1f, 0, RGB(255, 168, 48), RGB(214, 96, 28),  RGB(255, 224, 112)};
    g_fish[2] = (Fish){88.0f,  8.0f, -0.50f, 2.8f, 1.6f, 1, RGB(255, 92, 166), RGB(255, 192, 222),RGB(255, 148, 200)};
    g_fish[3] = (Fish){34.0f, 18.0f,  0.29f, 4.1f, 1.0f, 0, RGB(164, 112, 255),RGB(216, 186, 255),RGB(120, 82, 214)};
    g_fish[4] = (Fish){104.0f,13.0f,  0.38f, 5.2f, 1.3f, 0, RGB(255, 122, 68), RGB(255, 214, 116),RGB(255, 86, 52)};

    for (int i = 0; i < NUM_BUBBLES; i++) {
        g_bubbles[i].x = (float)(6 + (px_hash((unsigned int)(i * 73 + 9)) % (unsigned int)(AQ_W - 12)));
        g_bubbles[i].y = (float)(3 + (px_hash((unsigned int)(i * 197 + 3)) % (unsigned int)(AQ_H - 5)));
        g_bubbles[i].vy = 0.14f + (float)(i % 3) * 0.07f;
        g_bubbles[i].big = (i % 4 == 0);
    }
    memset(g_food, 0, sizeof(g_food));

    HDC sc = GetDC(NULL);
    g_aq_dc = CreateCompatibleDC(sc);
    ReleaseDC(NULL, sc);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = AQ_W;
    bi.bmiHeader.biHeight = -AQ_H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g_aq_bmp = CreateDIBSection(g_aq_dc, &bi, DIB_RGB_COLORS, (void **)&g_aq_bits, NULL, 0);
    if (g_aq_bmp) SelectObject(g_aq_dc, g_aq_bmp);
}

static void aq_px(int x, int y, COLORREF c) {
    if (!g_aq_bits || x < 0 || y < 0 || x >= AQ_W || y >= AQ_H) return;
    unsigned char *p = g_aq_bits + ((size_t)y * AQ_W + x) * 4;
    p[0] = GetBValue(c);
    p[1] = GetGValue(c);
    p[2] = GetRValue(c);
    p[3] = 255;
}

static void aq_blend_px(int x, int y, COLORREF c, int alpha256) {
    if (!g_aq_bits || x < 0 || y < 0 || x >= AQ_W || y >= AQ_H) return;
    unsigned char *p = g_aq_bits + ((size_t)y * AQ_W + x) * 4;
    p[0] = (unsigned char)((p[0] * (256 - alpha256) + GetBValue(c) * alpha256) >> 8);
    p[1] = (unsigned char)((p[1] * (256 - alpha256) + GetGValue(c) * alpha256) >> 8);
    p[2] = (unsigned char)((p[2] * (256 - alpha256) + GetRValue(c) * alpha256) >> 8);
    p[3] = 255;
}

static void aq_drop_food(int local_x) {
    int lx = local_x / TANK_PX;
    if (lx < 4) lx = 4;
    if (lx > AQ_W - 5) lx = AQ_W - 5;
    for (int i = 0; i < MAX_FOOD; i++) {
        if (!g_food[i].active) {
            g_food[i].x = (float)lx;
            g_food[i].y = 2.0f;
            g_food[i].active = 1;
            break;
        }
    }
    /* spawn tiny splash bubbles */
    for (int i = 0; i < 3; i++) {
        int bi = (g_aq_tick + i) % NUM_BUBBLES;
        g_bubbles[bi].x = (float)(lx + i - 1);
        g_bubbles[bi].y = (float)(6 + i * 2);
    }
}

static void aq_step_and_render(void) {
    if (!g_aq_bits) return;
    g_aq_tick++;

    /* 1. Glowing underwater gradient + shimmering caustic rays */
    for (int y = 0; y < AQ_H; y++) {
        int t = (y * 256) / AQ_H;
        COLORREF base = mix_col(RGB(42, 168, 214), RGB(10, 44, 72), t);
        for (int x = 0; x < AQ_W; x++) {
            aq_px(x, y, base);
            /* diagonal sunbeams */
            int beam1 = (x + y * 2 + (g_aq_tick / 5)) % 46;
            if (beam1 >= 0 && beam1 < 7 && y < AQ_H - 3) {
                int strength = (70 - y * 2);
                if (strength > 10) aq_blend_px(x, y, RGB(196, 250, 255), strength);
            }
        }
    }

    /* Animated water surface ripples */
    for (int x = 0; x < AQ_W; x++) {
        int wave = ((x + g_aq_tick / 4) % 14 < 7) ? 0 : 1;
        aq_px(x, wave, RGB(180, 248, 255));
        if (wave == 0) aq_blend_px(x, 1, RGB(110, 224, 248), 140);
    }

    /* 2. Sandy/coral seabed + cute pixel starfish */
    for (int x = 0; x < AQ_W; x++) {
        int bump = (int)(px_hash((unsigned int)(x * 37)) % 2u);
        aq_px(x, AQ_H - 1, RGB(34, 62, 66));
        aq_px(x, AQ_H - 2, bump ? RGB(66, 98, 92) : RGB(48, 82, 80));
        if ((x % 13) == 3) aq_px(x, AQ_H - 3, RGB(88, 128, 108));
    }
    /* tiny coral red starfish */
    int sfx = 22, sfy = AQ_H - 3;
    aq_px(sfx, sfy - 1, RGB(232, 82, 74));
    aq_px(sfx - 1, sfy, RGB(214, 64, 58));
    aq_px(sfx, sfy, RGB(255, 118, 98));
    aq_px(sfx + 1, sfy, RGB(214, 64, 58));

    /* 3. Swaying pixel seaweed stalks */
    static const int SW_X[6] = {10, 32, 58, 78, 96, 114};
    static const int SW_H[6] = {11, 8, 13, 9, 12, 7};
    for (int i = 0; i < 6; i++) {
        int bx = SW_X[i], h = SW_H[i];
        for (int s = 0; s < h; s++) {
            int sway = (int)llround(sinf((float)g_aq_tick * 0.08f + (float)i * 1.3f + (float)s * 0.45f) * (s > 3 ? 1.1f : 0.4f));
            COLORREF wc = (s > h - 3) ? RGB(74, 212, 132) : ((s & 1) ? RGB(36, 146, 102) : RGB(24, 112, 84));
            aq_px(bx + sway, AQ_H - 3 - s, wc);
            if (s > 2 && (s % 3 == 0)) aq_px(bx + sway + ((i & 1) ? 1 : -1), AQ_H - 3 - s, RGB(58, 184, 120));
        }
    }

    /* 4. Falling food pellets */
    for (int i = 0; i < MAX_FOOD; i++) {
        if (!g_food[i].active) continue;
        g_food[i].y += 0.16f;
        if (g_food[i].y >= AQ_H - 3) { g_food[i].active = 0; continue; }
        aq_px((int)g_food[i].x, (int)g_food[i].y, COL_AMBER);
    }

    /* 5. Swimming living pixel fish! */
    for (int i = 0; i < NUM_FISH; i++) {
        Fish *f = &g_fish[i];
        /* Gently steer toward nearest active food pellet */
        for (int k = 0; k < MAX_FOOD; k++) {
            if (!g_food[k].active) continue;
            float dx = g_food[k].x - f->x;
            float dy = g_food[k].y - f->y;
            if (fabsf(dx) < 3.0f && fabsf(dy) < 2.5f) {
                g_food[k].active = 0;
            } else if (fabsf(dx) < 42.0f) {
                float spd = fabsf(f->vx);
                if (spd < 0.25f) spd = 0.35f;
                f->vx = (dx >= 0.0f) ? spd : -spd;
                f->y += dy * 0.04f;
                break;
            }
        }
        f->x += f->vx;
        if (f->x < 6.0f) { f->x = 6.0f; f->vx = fabsf(f->vx); }
        if (f->x > (float)(AQ_W - 7)) { f->x = (float)(AQ_W - 7); f->vx = -fabsf(f->vx); }
        if (f->y < 4.5f) f->y = 4.5f;
        if (f->y > (float)(AQ_H - 6)) f->y = (float)(AQ_H - 6);

        int fx = (int)f->x;
        int fy = (int)(f->y + sinf((float)g_aq_tick * 0.11f + f->bob_phase) * f->bob_amp);
        int dir = (f->vx >= 0.0f) ? 1 : -1;
        int wag = ((g_aq_tick / 5 + i) & 1) ? 1 : 0;

        if (f->size == 1) {
            /* Medium plump retro fish (7x4 px) */
            for (int bx = -2; bx <= 2; bx++) aq_px(fx + bx * dir, fy, f->body);
            for (int bx = -1; bx <= 1; bx++) aq_px(fx + bx * dir, fy - 1, bx == 0 ? f->stripe : f->body);
            for (int bx = -1; bx <= 1; bx++) aq_px(fx + bx * dir, fy + 1, bx == 0 ? f->stripe : f->body);
            /* Dorsal fin */
            aq_px(fx - 1 * dir, fy - 2, f->fin);
            /* Wagging tail */
            aq_px(fx - 3 * dir, fy - wag, f->fin);
            aq_px(fx - 3 * dir, fy + (1 - wag), f->fin);
            aq_px(fx - 4 * dir, fy - 1, f->fin);
            aq_px(fx - 4 * dir, fy + 1, f->fin);
            /* Cute pixel eye */
            aq_px(fx + 2 * dir, fy - 1, RGB(255, 255, 255));
            aq_px(fx + 2 * dir, fy, COL_OUTLINE);
        } else {
            /* Small cute retro fish (5x3 px) */
            aq_px(fx - dir, fy, f->body);
            aq_px(fx, fy, f->stripe);
            aq_px(fx + dir, fy, f->body);
            aq_px(fx, fy - 1, f->fin);
            aq_px(fx - 2 * dir, fy - wag, f->fin);
            aq_px(fx - 2 * dir, fy + (1 - wag), f->fin);
            aq_px(fx + dir, fy, RGB(255, 255, 255));
            aq_px(fx + 2 * dir, fy, f->body);
        }
    }

    /* 6. Rising translucent bubbles */
    for (int i = 0; i < NUM_BUBBLES; i++) {
        Bubble *b = &g_bubbles[i];
        b->y -= b->vy;
        if (b->y < 1.5f) {
            b->y = (float)(AQ_H - 4);
            b->x = (float)(6 + (px_hash((unsigned int)(g_aq_tick + i * 113)) % (unsigned int)(AQ_W - 12)));
        }
        int bx = (int)(b->x + sinf(b->y * 0.45f + (float)i) * 0.6f);
        int by = (int)b->y;
        aq_blend_px(bx, by, RGB(230, 252, 255), 185);
        if (b->big) aq_blend_px(bx + 1, by, RGB(170, 240, 255), 120);
    }

    /* Subtle top glass highlight */
    for (int x = 2; x < AQ_W - 2; x++) {
        aq_blend_px(x, 0, RGB(255, 255, 255), 60);
    }
}

static void paint_aquarium(HDC dc) {
    /* Chunky pixel tank bezel */
    draw_px_box(dc, TANK_X - 4, TANK_Y - 4, TANK_W + 8, TANK_H + 8,
                COL_WELL, COL_OUTLINE, RGB(88, 128, 152), RGB(18, 32, 42));
    if (g_aq_dc && g_aq_bmp) {
        GdiFlush();
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchBlt(dc, TANK_X, TANK_Y, TANK_W, TANK_H, g_aq_dc, 0, 0, AQ_W, AQ_H, SRCCOPY);
    }
}

/* ------------------------------------------------------------------ */
/* custom-shaped rounded tablet chassis background                    */
/* ------------------------------------------------------------------ */

static void draw_circle_btn(HDC dc, int cx, int cy, int r, COLORREF fill, COLORREF sym_col, int is_close, int hover) {
    COLORREF bg = hover ? mix_col(fill, RGB(255, 255, 255), 36) : fill;
    /* Hard pixel shadow */
    HPEN pnone = CreatePen(PS_NULL, 0, 0);
    HPEN op = (HPEN)SelectObject(dc, pnone);
    HBRUSH ob = (HBRUSH)SelectObject(dc, CreateSolidBrush(COL_OUTLINE));
    Ellipse(dc, cx - r - 3, cy - r - 3, cx + r + 3, cy + r + 3);
    DeleteObject(SelectObject(dc, CreateSolidBrush(bg)));
    Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
    /* Crisp top inner highlight glint */
    HBRUSH hi = CreateSolidBrush(mix_col(bg, RGB(255, 255, 255), 72));
    DeleteObject(SelectObject(dc, hi));
    Ellipse(dc, cx - r / 2, cy - r + 4, cx + r / 6, cy - r + 8);
    DeleteObject(SelectObject(dc, ob));
    SelectObject(dc, op);
    DeleteObject(pnone);

    /* Chunky pixel glyph */
    if (is_close) {
        for (int i = -6; i <= 6; i++) {
            fill_rect_rgb(dc, cx + i - 1, cy + i - 1, 3, 3, sym_col);
            fill_rect_rgb(dc, cx + i - 1, cy - i - 1, 3, 3, sym_col);
        }
    } else {
        fill_rect_rgb(dc, cx - 7, cy - 1, 14, 4, sym_col);
    }
}

static void draw_mascot_badge(HDC dc, int x, int y, int w, int h) {
    /* Chunky pixel frame overlapping the top handlebar */
    fill_rect_rgb(dc, x + 2, y + 3, w, h, COL_OUTLINE);
    draw_px_box(dc, x, y, w, h, RGB(0, 0, 0), COL_OUTLINE, COL_ACID, RGB(126, 154, 18));
    /* Crisp 48x48 Concept #5 Bayer cat/bat sprite centered inside */
    int ox = x + (w - MASCOT_W) / 2;
    int oy = y + (h - MASCOT_H) / 2;
    for (int row = 0; row < MASCOT_H; row++) {
        for (int col = 0; col < MASCOT_W; col++) {
            unsigned char b = MASCOT_BITS[row][col >> 3];
            if (b & (1u << (7 - (col & 7)))) {
                SetPixelV(dc, ox + col, oy + row, COL_ACID);
            }
        }
    }
}

static void build_tablet_bg(HDC ref_dc) {
    if (g_tablet_bmp) return;
    g_tablet_dc = CreateCompatibleDC(ref_dc);
    g_tablet_bmp = CreateCompatibleBitmap(ref_dc, CLIENT_W, CLIENT_H);
    SelectObject(g_tablet_dc, g_tablet_bmp);
    HDC dc = g_tablet_dc;

    /* Fill entire canvas with transparent chroma-key color */
    fill_rect_rgb(dc, 0, 0, CLIENT_W, CLIENT_H, COL_KEY);

    /* Thick black rounded pixel tablet outer outline */
    HPEN pnone = CreatePen(PS_NULL, 0, 0);
    HPEN op = (HPEN)SelectObject(dc, pnone);
    DeleteObject(SelectObject(dc, CreateSolidBrush(COL_OUTLINE)));
    RoundRect(dc, TAB_X - 4, TAB_Y - 4, TAB_X + TAB_W + 4, TAB_Y + TAB_H + 4, TAB_RAD * 2, TAB_RAD * 2);

    /* Tablet main shell */
    DeleteObject(SelectObject(dc, CreateSolidBrush(COL_SHELL)));
    RoundRect(dc, TAB_X, TAB_Y, TAB_X + TAB_W, TAB_Y + TAB_H, TAB_RAD * 2 - 4, TAB_RAD * 2 - 4);

    /* Crisp top/inner bevel rim */
    HPEN rim = CreatePen(PS_SOLID, 2, COL_SHELL_HI);
    SelectObject(dc, rim);
    DeleteObject(SelectObject(dc, GetStockObject(NULL_BRUSH)));
    RoundRect(dc, TAB_X + 3, TAB_Y + 3, TAB_X + TAB_W - 3, TAB_Y + TAB_H - 3, TAB_RAD * 2 - 10, TAB_RAD * 2 - 10);
    SelectObject(dc, op); DeleteObject(rim); DeleteObject(pnone);

    /* Subtle pixel grip dots on left handlebar (drag handle hint) */
    for (int gy = 0; gy < 3; gy++) {
        for (int gx = 0; gx < 3; gx++) {
            fill_rect_rgb(dc, 54 + gx * 8, 42 + gy * 8, 4, 4, COL_SHELL_HI);
        }
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, COL_TEXT);
    SelectObject(dc, g_font_px);
    RECT title_r = {88, 30, 500, 74};
    DrawTextA(dc, "PIXELER  TABLET  OS", -1, &title_r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Tiny decorative pixel LEDs near title */
    fill_rect_rgb(dc, 344, 48, 8, 8, COL_ACID);
    fill_rect_rgb(dc, 358, 48, 8, 8, COL_CYAN);
    fill_rect_rgb(dc, 372, 48, 8, 8, COL_CORAL);

    /* Inner app screen ("the app") recessed container */
    draw_px_box(dc, APP_X, APP_Y, APP_W, APP_H, COL_APP_BG, COL_OUTLINE, RGB(46, 56, 72), COL_SHELL_HI);

    /* Crisp pixel section panels inside the app */
    draw_px_panel(dc, 48, 106, 212, 198, "DECK / FILE");
    draw_px_panel(dc, 48, 312, 212, 326, "COLOR BANK");
    draw_px_panel(dc, 270, 106, 210, 292, "FX & SHADERS");
    draw_px_panel(dc, 270, 406, 210, 232, "LIVE & INFO");

    /* Recessed main monitor canvas frame */
    draw_px_box(dc, SCR_X - 4, SCR_Y - 4, SCR_W + 8, SCR_H + 8,
                COL_WELL, COL_OUTLINE, RGB(34, 42, 54), COL_PANEL_EDGE);

    /* Bottom status bar frame inside tablet app */
    draw_px_box(dc, 48, 644, APP_W - 24, 24, COL_WELL, COL_OUTLINE, RGB(24, 30, 38), COL_PANEL_EDGE);

    /* Centered Logo #5 Mascot badge on the top handlebar */
    draw_mascot_badge(dc, LOGO_X, LOGO_Y, LOGO_W, LOGO_H);
}

/* ------------------------------------------------------------------ */
/* pixel-art buttons & sliders                                        */
/* ------------------------------------------------------------------ */

static BtnMeta *find_btn(int id) {
    for (int i = 0; i < g_btn_cnt; i++) if (g_btns[i].id == id) return &g_btns[i];
    return NULL;
}

static void set_btn_on(int id, int on) {
    BtnMeta *b = find_btn(id);
    if (!b) return;
    b->is_on = on ? 1 : 0;
    if (b->hwnd) InvalidateRect(b->hwnd, NULL, FALSE);
}

static LRESULT CALLBACK BtnProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    BtnMeta *b = (BtnMeta *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_PAINT: {
        if (!b) break;
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        int w = rc.right, h = rc.bottom;
        int down = b->pressed;

        fill_rect_rgb(dc, 0, 0, w, h, COL_PANEL);
        /* Crisp pixel drop shadow */
        if (!down) fill_rect_rgb(dc, 2, 2, w - 2, h - 2, COL_OUTLINE);

        int ox = down ? 2 : 0, oy = down ? 2 : 0;
        int bw = w - 2, bh = h - 2;
        COLORREF base = b->cap_base;
        if (b->has_led && b->is_on) base = mix_col(base, b->accent_col, 48);
        if (b->hover && !down) base = mix_col(base, RGB(255, 255, 255), 32);

        draw_px_box(dc, ox, oy, bw, bh, base, COL_OUTLINE,
                    mix_col(base, RGB(255, 255, 255), 76),
                    mix_col(base, RGB(0, 0, 0), 96));

        int tx_l = ox + 4;
        if (b->has_led) {
            COLORREF lc = b->is_on ? b->accent_col : RGB(24, 28, 34);
            fill_rect_rgb(dc, ox + 7, oy + bh / 2 - 3, 6, 6, COL_OUTLINE);
            fill_rect_rgb(dc, ox + 8, oy + bh / 2 - 2, 4, 4, lc);
            tx_l = ox + 17;
        }
        int lum = rgb_luma(GetRValue(base), GetGValue(base), GetBValue(base));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, lum > 150 ? COL_OUTLINE : COL_TEXT);
        SelectObject(dc, g_font_bold);
        RECT tr = {tx_l, oy, ox + bw - 4, oy + bh};
        DrawTextA(dc, b->text, -1, &tr, (b->has_led ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(g_cur_hand ? g_cur_hand : LoadCursor(NULL, IDC_HAND));
        return TRUE;
    case WM_MOUSEMOVE:
        if (b && !b->hover) {
            b->hover = 1; InvalidateRect(hwnd, NULL, FALSE);
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (b && (b->hover || b->pressed)) {
            b->hover = 0; b->pressed = 0; InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (b && IsWindowEnabled(hwnd)) {
            b->pressed = 1; SetCapture(hwnd); InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (b && b->pressed) {
            b->pressed = 0; ReleaseCapture(); InvalidateRect(hwnd, NULL, FALSE);
            RECT rc; GetClientRect(hwnd, &rc);
            POINT pt = {(short)LOWORD(lParam), (short)HIWORD(lParam)};
            if (PtInRect(&rc, pt))
                SendMessageA(GetParent(hwnd), WM_COMMAND, MAKEWPARAM(b->id, BN_CLICKED), (LPARAM)hwnd);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static HWND add_btn(HWND parent, int id, const char *text, int x, int y, int w, int h,
                    COLORREF cap_base, int has_led, COLORREF accent_col, int init_on) {
    if (g_btn_cnt >= MAX_BTNS) return NULL;
    BtnMeta *b = &g_btns[g_btn_cnt++];
    b->id = id; b->text = text; b->cap_base = cap_base;
    b->has_led = has_led; b->accent_col = accent_col; b->is_on = init_on;
    b->pressed = 0; b->hover = 0;
    b->hwnd = CreateWindowExA(0, "PixelerPxBtn", text, WS_CHILD | WS_VISIBLE,
                              x, y, w, h, parent, (HMENU)(INT_PTR)id,
                              (HINSTANCE)GetWindowLongPtrA(parent, GWLP_HINSTANCE), NULL);
    SetWindowLongPtrA(b->hwnd, GWLP_USERDATA, (LONG_PTR)b);
    return b->hwnd;
}

static void fader_set_from_x(FaderState *fs, int mx) {
    RECT rc; GetClientRect(fs->hwnd, &rc);
    int x0 = 6, x1 = rc.right - 6;
    if (x1 <= x0) return;
    int nv = fs->min_v + ((mx - x0) * (fs->max_v - fs->min_v)) / (x1 - x0);
    if (nv < fs->min_v) nv = fs->min_v;
    if (nv > fs->max_v) nv = fs->max_v;
    if (nv != fs->val) {
        fs->val = nv;
        InvalidateRect(fs->hwnd, NULL, FALSE);
        SendMessageA(GetParent(fs->hwnd), WM_FADER_CHANGE, (WPARAM)fs->id, (LPARAM)fs);
    }
}

static LRESULT CALLBACK FaderProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    FaderState *fs = (FaderState *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_PAINT: {
        if (!fs) break;
        PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        int w = rc.right, en = IsWindowEnabled(hwnd);

        fill_rect_rgb(dc, 0, 0, w, rc.bottom, COL_PANEL);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, g_font_small);
        SetTextColor(dc, en ? COL_TEXT_DIM : RGB(78, 86, 98));
        RECT lr = {0, 0, w - 56, 13};
        DrawTextA(dc, fs->label, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        char vbuf[32];
        if (fs->is_speed) snprintf(vbuf, sizeof(vbuf), "%.2fx", fs->val / 100.0);
        else snprintf(vbuf, sizeof(vbuf), "%d%s", fs->val, fs->unit);
        SelectObject(dc, g_font_mono);
        SetTextColor(dc, en ? fs->accent : RGB(80, 86, 96));
        RECT vr = {w - 58, 0, w, 13};
        DrawTextA(dc, vbuf, -1, &vr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        /* Chunky segmented pixel track */
        int ty = 15, th = 12, x0 = 2, tw = w - 4;
        fill_rect_rgb(dc, x0, ty, tw, th, COL_OUTLINE);
        fill_rect_rgb(dc, x0 + 2, ty + 2, tw - 4, th - 4, COL_WELL);

        int span = fs->max_v - fs->min_v; if (span <= 0) span = 1;
        int fill_w = ((fs->val - fs->min_v) * (tw - 6)) / span;
        int kx = x0 + 3 + fill_w;
        if (en && fill_w > 0) {
            for (int bx = 0; bx < fill_w; bx += 6) {
                int bw = (fill_w - bx < 4) ? (fill_w - bx) : 4;
                fill_rect_rgb(dc, x0 + 3 + bx, ty + 3, bw, th - 6, fs->accent);
            }
        }
        /* Chunky pixel handle thumb */
        int hx = kx - 4;
        if (hx < 0) hx = 0;
        if (hx > w - 8) hx = w - 8;
        draw_px_box(dc, hx, ty - 2, 8, th + 4,
                    en ? RGB(236, 242, 248) : RGB(88, 96, 108),
                    COL_OUTLINE, RGB(255, 255, 255), RGB(126, 136, 152));
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(g_cur_hand ? g_cur_hand : LoadCursor(NULL, IDC_SIZEWE));
        return TRUE;
    case WM_LBUTTONDOWN:
        if (fs && IsWindowEnabled(hwnd)) {
            fs->dragging = 1; SetCapture(hwnd);
            fader_set_from_x(fs, (short)LOWORD(lParam));
        }
        return 0;
    case WM_MOUSEMOVE:
        if (fs && fs->dragging) fader_set_from_x(fs, (short)LOWORD(lParam));
        return 0;
    case WM_LBUTTONUP:
        if (fs && fs->dragging) { fs->dragging = 0; ReleaseCapture(); }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void add_fader(HWND parent, FaderState *fs, int id, const char *label, const char *unit,
                      int x, int y, int w, int lo, int hi, int val, COLORREF accent, int is_speed) {
    memset(fs, 0, sizeof(*fs));
    fs->min_v = lo; fs->max_v = hi; fs->val = val;
    fs->accent = accent; fs->id = id; fs->is_speed = is_speed;
    strncpy(fs->label, label, sizeof(fs->label) - 1);
    strncpy(fs->unit, unit, sizeof(fs->unit) - 1);
    fs->hwnd = CreateWindowExA(0, "PixelerPxFader", label, WS_CHILD | WS_VISIBLE,
                               x, y, w, 30, parent, (HMENU)(INT_PTR)id,
                               (HINSTANCE)GetWindowLongPtrA(parent, GWLP_HINSTANCE), NULL);
    SetWindowLongPtrA(fs->hwnd, GWLP_USERDATA, (LONG_PTR)fs);
}

/* ------------------------------------------------------------------ */
/* media IO & preview rendering                                       */
/* ------------------------------------------------------------------ */

static void set_status(const char *s) {
    strncpy(g_status, s ? s : "", sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
    if (g_hwnd) {
        RECT fr = {50, 646, APP_X + APP_W - 14, 666};
        InvalidateRect(g_hwnd, &fr, FALSE);
    }
}

static HFONT make_font(const char *face, int pt, int bold) {
    HDC dc = GetDC(NULL);
    int h = -MulDiv(pt, GetDeviceCaps(dc, LOGPIXELSY), 72);
    ReleaseDC(NULL, dc);
    return CreateFontA(h, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE,
                       FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, face);
}

static void set_font(HWND c, HFONT f) { SendMessageA(c, WM_SETFONT, (WPARAM)f, TRUE); }

static const char *base_name_of(const char *path) {
    const char *a = strrchr(path, '/'), *b = strrchr(path, '\\'), *base = path;
    if (a && a + 1 > base) base = a + 1;
    if (b && b + 1 > base) base = b + 1;
    return base;
}

static int path_ext_is(const char *path, const char *ext) {
    const char *base = base_name_of(path), *dot = strrchr(base, '.');
    if (!dot) return 0;
    for (size_t i = 0; dot[i] || ext[i]; i++) {
        char a = dot[i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static int is_video_path(const char *path) {
    return path_ext_is(path, ".mp4") || path_ext_is(path, ".mov") ||
           path_ext_is(path, ".mkv") || path_ext_is(path, ".webm") ||
           path_ext_is(path, ".avi") || path_ext_is(path, ".m4v");
}

static void stem_of(const char *path, char *out, size_t cap) {
    const char *base = base_name_of(path), *dot = strrchr(base, '.');
    size_t len = dot ? (size_t)(dot - base) : strlen(base);
    if (len >= cap) len = cap - 1;
    memcpy(out, base, len); out[len] = '\0';
    if (len == 0) strncpy(out, "image", cap - 1);
}

static void dir_of(const char *path, char *out, size_t cap) {
    const char *a = strrchr(path, '/'), *b = strrchr(path, '\\'), *sep = a > b ? a : b;
    if (!sep) { out[0] = '\0'; return; }
    size_t len = (size_t)(sep - path);
    if (len >= cap) len = cap - 1;
    memcpy(out, path, len); out[len] = '\0';
}

static void build_default_output(const char *input) {
    char stem[260]; stem_of(input, stem, sizeof(stem));
    const char *ext = (path_ext_is(input, ".gif") || is_video_path(input)) ? ".gif" : ".png";
    snprintf(g_output_path, sizeof(g_output_path), "%.180s\\%.64s_retro%s", g_output_dir, stem, ext);
    pixeler_ensure_parent_dirs(g_output_path);
}

static const char *style_cli_name(PreviewStyle s) {
    switch (s) {
    case PSTYLE_BRAILLE: return "braille";
    case PSTYLE_ASCII:   return "ascii";
    case PSTYLE_SHADES:  return "shades";
    case PSTYLE_MATRIX:  return "matrix";
    case PSTYLE_EDGE:    return "edge";
    default:             return "blocks";
    }
}

static int load_video_ffmpeg(const char *path, Animation *anim) {
    int sw = 320, sh = 180;
    char pcmd[1400];
    snprintf(pcmd, sizeof(pcmd),
             "ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0:s=x \"%s\"", path);
    FILE *pf = _popen(pcmd, "r");
    if (pf) {
        char line[128] = "";
        if (fgets(line, sizeof(line), pf)) {
            int tw = 0, th = 0;
            if (sscanf(line, "%dx%d", &tw, &th) == 2 && tw > 0 && th > 0) { sw = tw; sh = th; }
        }
        _pclose(pf);
    }
    int dw = sw > 360 ? 360 : sw;
    int dh = (int)llround((double)sh * dw / sw);
    if (dh < 2) dh = 2;
    if (dw & 1) dw++;
    if (dh & 1) dh++;
    char cmd[1600];
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -i \"%s\" -vf \"fps=12,scale=%d:%d:flags=area\" -frames:v 90 -f rawvideo -pix_fmt rgb24 -",
             path, dw, dh);
    FILE *fp = _popen(cmd, "rb");
    if (!fp) return 0;
    memset(anim, 0, sizeof(*anim));
    size_t fbytes = (size_t)dw * dh * 3;
    int cap = 16, count = 0;
    Image *frames = (Image *)calloc((size_t)cap, sizeof(Image));
    int *delays = (int *)malloc((size_t)cap * sizeof(int));
    if (!frames || !delays) { free(frames); free(delays); _pclose(fp); return 0; }
    while (count < 90) {
        unsigned char *buf = (unsigned char *)malloc(fbytes);
        if (!buf) break;
        if (fread(buf, 1, fbytes, fp) < fbytes) { free(buf); break; }
        if (count >= cap) {
            int ncap = cap * 2;
            Image *nf = (Image *)realloc(frames, (size_t)ncap * sizeof(Image));
            int *nd = (int *)realloc(delays, (size_t)ncap * sizeof(int));
            if (!nf || !nd) { free(buf); break; }
            frames = nf; delays = nd; cap = ncap;
        }
        frames[count].w = dw; frames[count].h = dh; frames[count].n = 3; frames[count].px = buf;
        delays[count] = 83; count++;
    }
    _pclose(fp);
    if (count <= 0) { free(frames); free(delays); return 0; }
    anim->frames = frames; anim->delays = delays; anim->count = count; anim->w = dw; anim->h = dh;
    return 1;
}

static HBRUSH make_checker_brush(void) {
    HDC screen = GetDC(NULL), mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, 16, 16);
    SelectObject(mem, bmp);
    HBRUSH d = CreateSolidBrush(RGB(20, 24, 30)), l = CreateSolidBrush(RGB(30, 36, 44));
    RECT r = {0, 0, 16, 16}; FillRect(mem, &r, d);
    SetRect(&r, 0, 0, 8, 8); FillRect(mem, &r, l);
    SetRect(&r, 8, 8, 16, 16); FillRect(mem, &r, l);
    HBRUSH pat = CreatePatternBrush(bmp);
    DeleteObject(d); DeleteObject(l); DeleteObject(bmp); DeleteDC(mem); ReleaseDC(NULL, screen);
    return pat;
}

static int ensure_back_buffer(int w, int h) {
    if (g_back_dc && g_back_w == w && g_back_h == h) return 1;
    HDC screen = GetDC(NULL);
    if (g_back_dc) DeleteDC(g_back_dc);
    if (g_back_bmp) DeleteObject(g_back_bmp);
    g_back_dc = CreateCompatibleDC(screen);
    g_back_bmp = CreateCompatibleBitmap(screen, w, h);
    SelectObject(g_back_dc, g_back_bmp);
    ReleaseDC(NULL, screen);
    g_back_w = w; g_back_h = h;
    return g_back_dc && g_back_bmp;
}

static int ensure_img_dib(int w, int h) {
    if (g_img_dc && g_img_w == w && g_img_h == h && g_img_bits) return 1;
    HDC screen = GetDC(NULL);
    if (g_img_dc) DeleteDC(g_img_dc);
    if (g_img_bmp) DeleteObject(g_img_bmp);
    g_img_dc = CreateCompatibleDC(screen); ReleaseDC(NULL, screen);
    BITMAPINFO bi; memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    g_img_bits = NULL;
    g_img_bmp = CreateDIBSection(g_img_dc, &bi, DIB_RGB_COLORS, (void **)&g_img_bits, NULL, 0);
    if (!g_img_bmp || !g_img_bits) return 0;
    SelectObject(g_img_dc, g_img_bmp);
    g_img_w = w; g_img_h = h;
    return 1;
}

static void sample_im_rgb(const Image *im, int x, int y, int *has_px, unsigned char rgb[3]) {
    if (x < 0 || y < 0 || x >= im->w || y >= im->h) { *has_px = 0; rgb[0] = rgb[1] = rgb[2] = 0; return; }
    const unsigned char *p = im->px + ((size_t)y * im->w + x) * im->n;
    if (im->n == 4 && p[3] < 24) { *has_px = 0; rgb[0] = rgb[1] = rgb[2] = 0; return; }
    *has_px = 1;
    rgb[0] = p[0]; rgb[1] = im->n > 1 ? p[1] : p[0]; rgb[2] = im->n > 2 ? p[2] : p[0];
}

static int sample_gray_clamp(const Image *im, int x, int y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= im->w) x = im->w - 1;
    if (y >= im->h) y = im->h - 1;
    int hp = 0; unsigned char rgb[3]; sample_im_rgb(im, x, y, &hp, rgb);
    return hp ? rgb_luma(rgb[0], rgb[1], rgb[2]) : 0;
}

static void paint_terminal_style_preview(HDC dc, const Image *im, int pw, int ph) {
    int avail_w = pw - 16, avail_h = ph - 16;
    int cols = avail_w / 7, rows = avail_h / 13;
    if (cols < 12) cols = 12;
    if (rows < 8) rows = 8;
    if (cols > 100) cols = 100;
    if (rows > 48) rows = 48;
    double img_aspect = (double)im->w / (double)(im->h ? im->h : 1);
    double cell_aspect = (double)cols / (double)(rows * 2);
    if (cell_aspect > img_aspect) cols = (int)(rows * 2 * img_aspect + 0.5);
    else rows = (int)((cols / img_aspect) * 0.5 + 0.5);
    if (cols < 8) cols = 8;
    if (rows < 4) rows = 4;
    int cw = avail_w / cols, ch = avail_h / rows;
    if (ch > cw * 2 + 2) ch = cw * 2;
    if (cw > ch / 2 + 1) cw = ch / 2;
    if (cw < 4) cw = 4;
    if (ch < 8) ch = 8;
    int tw = cols * cw, th = rows * ch, ox = (pw - tw) / 2, oy = (ph - th) / 2;
    g_prev_dx = SCR_X + ox; g_prev_dy = SCR_Y + oy; g_prev_dw = tw; g_prev_dh = th;

    int scan = g_f_scan.val;
    if (g_preview_style == PSTYLE_BLOCKS) {
        int hh = ch / 2; if (hh < 1) hh = 1;
        for (int r = 0; r < rows; r++) {
            int sy0 = (r * 2 * im->h) / (rows * 2), sy1 = ((r * 2 + 1) * im->h) / (rows * 2);
            for (int c = 0; c < cols; c++) {
                int sx = (c * im->w) / cols, ht = 0, hb = 0;
                unsigned char t[3], b[3];
                sample_im_rgb(im, sx, sy0, &ht, t); sample_im_rgb(im, sx, sy1, &hb, b);
                if (g_mono) { int lt = rgb_luma(t[0], t[1], t[2]), lb = rgb_luma(b[0], b[1], b[2]);
                              t[0] = t[1] = t[2] = (unsigned char)lt; b[0] = b[1] = b[2] = (unsigned char)lb; }
                if (scan > 0 && hb) { int keep = 100 - (scan * 45) / 100;
                                      b[0] = (unsigned char)(b[0] * keep / 100); b[1] = (unsigned char)(b[1] * keep / 100); b[2] = (unsigned char)(b[2] * keep / 100); }
                if (ht) fill_rect_rgb(dc, ox + c * cw, oy + r * ch, cw, hh, RGB(t[0], t[1], t[2]));
                if (hb) fill_rect_rgb(dc, ox + c * cw, oy + r * ch + hh, cw, ch - hh, RGB(b[0], b[1], b[2]));
            }
        }
        return;
    }

    HFONT mf = CreateFontA(-ch, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                           FIXED_PITCH | FF_MODERN, "Consolas");
    HFONT oldf = (HFONT)SelectObject(dc, mf);
    SetBkMode(dc, TRANSPARENT);

    if (g_preview_style == PSTYLE_BRAILLE) {
        static const int dbit[4][2] = {{0x01, 0x08}, {0x02, 0x10}, {0x04, 0x20}, {0x40, 0x80}};
        unsigned long long lsum = 0, lcnt = 0;
        for (int y = 0; y < im->h; y += 2) for (int x = 0; x < im->w; x += 2) {
            int hp = 0; unsigned char rgb[3]; sample_im_rgb(im, x, y, &hp, rgb);
            if (hp) { lsum += (unsigned long long)rgb_luma(rgb[0], rgb[1], rgb[2]); lcnt++; }
        }
        int thr = lcnt ? (int)(lsum / lcnt) : 128;
        for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) {
            unsigned int mask = 0; int rs = 0, gs = 0, bs = 0, on = 0;
            for (int dy = 0; dy < 4; dy++) for (int dx = 0; dx < 2; dx++) {
                int sx = ((c * 2 + dx) * im->w) / (cols * 2), sy = ((r * 4 + dy) * im->h) / (rows * 4);
                int hp = 0; unsigned char rgb[3]; sample_im_rgb(im, sx, sy, &hp, rgb);
                if (hp && rgb_luma(rgb[0], rgb[1], rgb[2]) >= thr) {
                    mask |= (unsigned int)dbit[dy][dx]; rs += rgb[0]; gs += rgb[1]; bs += rgb[2]; on++;
                }
            }
            if (!mask || !on) continue;
            int cr = g_mono ? 216 : rs / on, cg = g_mono ? 255 : gs / on, cb = g_mono ? 42 : bs / on;
            WCHAR wc = (WCHAR)(0x2800u + mask);
            SetTextColor(dc, RGB(cr, cg, cb)); TextOutW(dc, ox + c * cw, oy + r * ch, &wc, 1);
        }
    } else if (g_preview_style == PSTYLE_ASCII || g_preview_style == PSTYLE_SHADES) {
        static const char *ARAMP = " .:-=+*#%@";
        static const WCHAR SRAMP[5] = {L' ', 0x2591, 0x2592, 0x2593, 0x2588};
        int use_sh = (g_preview_style == PSTYLE_SHADES);
        for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) {
            int sx = (c * im->w) / cols, sy = (r * im->h) / rows, hp = 0;
            unsigned char rgb[3]; sample_im_rgb(im, sx, sy, &hp, rgb); if (!hp) continue;
            int lum = rgb_luma(rgb[0], rgb[1], rgb[2]), cr = rgb[0], cg = rgb[1], cb = rgb[2];
            WCHAR wc;
            if (use_sh) { int i = (lum * 4 + 127) / 255; if (i <= 0) continue; if (g_mono) cr = cg = cb = 90 + i * 40; wc = SRAMP[i]; }
            else { int i = (lum * 9 + 127) / 255; if (i <= 0) continue; if (g_mono) { cr = 0; cg = 110 + lum * 145 / 255; cb = 40; } wc = (WCHAR)ARAMP[i]; }
            SetTextColor(dc, RGB(cr, cg, cb)); TextOutW(dc, ox + c * cw, oy + r * ch, &wc, 1);
        }
    } else if (g_preview_style == PSTYLE_MATRIX) {
        static const char *GL = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ$#@%&*+=<>";
        int ng = (int)strlen(GL);
        for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) {
            int sx = (c * im->w) / cols, sy = (r * im->h) / rows, hp = 0;
            unsigned char rgb[3]; sample_im_rgb(im, sx, sy, &hp, rgb); if (!hp) continue;
            int lum = rgb_luma(rgb[0], rgb[1], rgb[2]);
            unsigned int seed = px_hash((unsigned int)(c * 131 + r * 977 + (g_tick / 2) * 37));
            int col_off = (int)(px_hash((unsigned int)(c * 733 + 17)) % (unsigned int)rows);
            int col_spd = 1 + (int)(px_hash((unsigned int)(c * 293 + 91)) % 2u);
            int dist = (((col_off + g_tick * col_spd) % rows) - r + rows) % rows;
            int is_h = (dist == 0), trail = dist < 10 ? (100 - dist * 8) : 25;
            int inten = (lum * trail) / 100 + (is_h && lum > 24 ? 90 : 0);
            if (inten > 255) inten = 255;
            if (inten < 20) continue;
            int cr = (g_mono || !g_use_palette) ? (is_h && lum > 45 ? 190 : inten / 6) : (is_h && lum > 45 ? (rgb[0] + 255) / 2 : rgb[0] * trail / 100);
            int cg = (g_mono || !g_use_palette) ? (is_h && lum > 45 ? 255 : inten)     : (is_h && lum > 45 ? (rgb[1] + 255) / 2 : rgb[1] * trail / 100);
            int cb = (g_mono || !g_use_palette) ? (is_h && lum > 45 ? 205 : inten / 4) : (is_h && lum > 45 ? (rgb[2] + 255) / 2 : rgb[2] * trail / 100);
            WCHAR wc = (WCHAR)GL[seed % (unsigned int)ng];
            SetTextColor(dc, RGB(cr, cg, cb)); TextOutW(dc, ox + c * cw, oy + r * ch, &wc, 1);
        }
    } else if (g_preview_style == PSTYLE_EDGE) {
        for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) {
            int sx = (c * im->w) / cols, sy = (r * im->h) / rows;
            int gx = -sample_gray_clamp(im, sx - 1, sy - 1) + sample_gray_clamp(im, sx + 1, sy - 1)
                     - 2 * sample_gray_clamp(im, sx - 1, sy) + 2 * sample_gray_clamp(im, sx + 1, sy)
                     - sample_gray_clamp(im, sx - 1, sy + 1) + sample_gray_clamp(im, sx + 1, sy + 1);
            int gy = -sample_gray_clamp(im, sx - 1, sy - 1) - 2 * sample_gray_clamp(im, sx, sy - 1) - sample_gray_clamp(im, sx + 1, sy - 1)
                     + sample_gray_clamp(im, sx - 1, sy + 1) + 2 * sample_gray_clamp(im, sx, sy + 1) + sample_gray_clamp(im, sx + 1, sy + 1);
            int mag = (int)sqrt((double)(gx * gx + gy * gy)) / 2;
            if (mag > 255) mag = 255;
            if (mag < 26) continue;
            WCHAR wc = (mag < 48) ? 0x00B7 : 0x2502;
            if (mag >= 48) {
                double ang = atan2((double)gy, (double)gx) * 57.2957795; if (ang < 0) ang += 180.0;
                wc = (ang < 22.5 || ang >= 157.5) ? 0x2502 : (ang < 67.5 ? L'/' : (ang < 112.5 ? 0x2500 : L'\\'));
            }
            int cr, cg, cb;
            if (g_mono) { cr = mag * 30 / 255; cg = mag * 240 / 255; cb = mag; }
            else {
                int hp = 0; unsigned char rgb[3]; sample_im_rgb(im, sx, sy, &hp, rgb);
                int b = 140 + mag * 115 / 255;
                cr = rgb[0] * b / 200; if (cr > 255) cr = 255;
                cg = rgb[1] * b / 200; if (cg > 255) cg = 255;
                cb = rgb[2] * b / 200; if (cb > 255) cb = 255;
                if (cr + cg + cb < 90) { cr = mag * 60 / 255; cg = mag * 220 / 255; cb = mag; }
            }
            SetTextColor(dc, RGB(cr, cg, cb)); TextOutW(dc, ox + c * cw, oy + r * ch, &wc, 1);
        }
    }
    SelectObject(dc, oldf); DeleteObject(mf);
}

static void paint_monitor(HDC target) {
    if (!ensure_back_buffer(SCR_W, SCR_H)) return;
    HDC dc = g_back_dc;
    fill_rect_rgb(dc, 0, 0, SCR_W, SCR_H, COL_WELL);

    if (!g_have_out || g_cur.count <= 0 || !g_cur.frames) {
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, g_font_mono);
        SetTextColor(dc, COL_ACID);
        RECT tr = {24, 24, SCR_W - 24, SCR_H - 24};
        DrawTextA(dc,
                  "[ PIXELER TABLET READY ]\n\n"
                  "DROP IMAGE, GIF OR MP4 VIDEO HERE\n"
                  "OR CLICK  OPEN  ON THE LEFT\n\n"
                  "CLICK THE AQUARIUM UP TOP TO FEED THE FISH  :)",
                  -1, &tr, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    } else if (g_preview_style != PSTYLE_PIXELS) {
        paint_terminal_style_preview(dc, &g_cur.frames[g_preview_frame], SCR_W, SCR_H);
    } else {
        Image *im = &g_cur.frames[g_preview_frame];
        int aw = SCR_W - 20, ah = SCR_H - 20;
        double s = (double)aw / im->w;
        if ((double)ah / im->h < s) s = (double)ah / im->h;
        if (s > 10.0) s = 10.0;
        int dw = (int)(im->w * s + 0.5);
        int dh = (int)(im->h * s + 0.5);
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        if (dw > aw) dw = aw;
        if (dh > ah) dh = ah;
        int dx = (SCR_W - dw) / 2, dy = (SCR_H - dh) / 2;
        g_prev_dx = SCR_X + dx; g_prev_dy = SCR_Y + dy; g_prev_dw = dw; g_prev_dh = dh;
        RECT ir = {dx, dy, dx + dw, dy + dh};
        FillRect(dc, &ir, g_checker_brush);
        if (ensure_img_dib(im->w, im->h)) {
            size_t np = (size_t)im->w * im->h;
            const unsigned char *s2 = im->px;
            unsigned char *d = g_img_bits;
            if (im->n == 4) for (size_t i = 0; i < np; i++, s2 += 4, d += 4) { d[0] = s2[2]; d[1] = s2[1]; d[2] = s2[0]; d[3] = s2[3]; }
            else if (im->n == 3) for (size_t i = 0; i < np; i++, s2 += 3, d += 4) { d[0] = s2[2]; d[1] = s2[1]; d[2] = s2[0]; d[3] = 255; }
            else memset(d, 0, np * 4);
            GdiFlush();
            SetStretchBltMode(dc, COLORONCOLOR);
            BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            AlphaBlend(dc, dx, dy, dw, dh, g_img_dc, 0, 0, im->w, im->h, bf);
        }
    }
    BitBlt(target, SCR_X, SCR_Y, SCR_W, SCR_H, dc, 0, 0, SRCCOPY);
}

/* ------------------------------------------------------------------ */
/* state / processing                                                 */
/* ------------------------------------------------------------------ */

static void get_options(PixelerOptions *opt) {
    int mode = (int)SendMessageA(g_combo_mode, CB_GETCURSEL, 0, 0);
    pixeler_options_default(opt);
    opt->mode = (mode == 1) ? PIXELER_MODE_DOWNSCALE : (mode == 2 ? PIXELER_MODE_COLORS : PIXELER_MODE_RETRO);
    opt->scale = g_f_scale.val / 100.0;
    opt->levels = g_f_levels.val;
    opt->nearest = g_nearest;
    opt->jpg_quality = 90;
    opt->use_palette = g_use_palette;
    opt->palette = &g_palette;
    opt->dither_mode = g_dither_mode;
    opt->dither = (g_dither_mode == PIXELER_DITHER_FLOYD);
    opt->fx.pixel_size = g_f_pxsize.val;
    opt->fx.contrast = g_f_contrast.val;
    opt->fx.scanlines = g_f_scan.val;
    opt->fx.glitch = g_f_glitch.val;
    opt->fx.rgb_shift = g_f_rgbshift.val;
    opt->fx.vignette = g_f_vign.val;
    opt->fx.duotone_lum = g_duotone;
}

static void update_swatch_scrollbar(void) {
    if (!g_swatch_grid) return;
    RECT rc; GetClientRect(g_swatch_grid, &rc);
    int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    int step = SWATCH_SIZE + SWATCH_GAP;
    int cols = (cw - SWATCH_PAD * 2 + SWATCH_GAP) / step; if (cols < 1) cols = 1;
    int rows = (g_palette.count + cols - 1) / cols;
    int total_h = SWATCH_PAD * 2 + rows * step - (rows > 0 ? SWATCH_GAP : 0);
    if (total_h < ch) total_h = ch;
    int max_s = total_h - ch;
    if (g_swatch_scroll > max_s) g_swatch_scroll = max_s;
    if (g_swatch_scroll < 0) g_swatch_scroll = 0;
    SCROLLINFO si = {sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, total_h > 0 ? total_h - 1 : 0, (UINT)(ch > 0 ? ch : 1), g_swatch_scroll, 0};
    SetScrollInfo(g_swatch_grid, SB_VERT, &si, TRUE);
}

static void refresh_swatch_grid(void) { update_swatch_scrollbar(); if (g_swatch_grid) InvalidateRect(g_swatch_grid, NULL, TRUE); }

static void update_enabled(void) {
    int mode = (int)SendMessageA(g_combo_mode, CB_GETCURSEL, 0, 0);
    int col_m = (mode != 1);
    int pal_m = col_m && g_use_palette;
    EnableWindow(g_f_scale.hwnd, mode != 2);
    EnableWindow(g_f_levels.hwnd, col_m && !g_use_palette);
    EnableWindow(g_combo_preset, col_m);
    EnableWindow(g_edit_hex, pal_m);
    EnableWindow(g_combo_dither, pal_m);
    EnableWindow(g_swatch_grid, pal_m);
    set_btn_on(IDC_BTN_USE_PAL, g_use_palette);
    set_btn_on(IDC_BTN_NEAREST, g_nearest);
    set_btn_on(IDC_BTN_ANIM, g_playing);
    set_btn_on(IDC_BTN_DUOTONE, g_duotone);
    set_btn_on(IDC_BTN_MONO, g_mono);
    set_btn_on(IDC_BTN_PICK, g_picking);
    refresh_swatch_grid();
}

static void update_info(void) {
    RECT ir = {280, 560, 470, 632};
    InvalidateRect(g_hwnd, &ir, FALSE);
}

static void schedule_play_timer(void) {
    if (!g_hwnd) return;
    KillTimer(g_hwnd, TIMER_PLAY);
    int anim_mat = (g_have_out && g_preview_style == PSTYLE_MATRIX && g_playing);
    if ((g_have_out && g_cur.count > 1 && g_playing) || anim_mat) {
        int d = (g_cur.count > 1 && g_cur.delays) ? g_cur.delays[g_preview_frame] : 100;
        int spd = g_f_speed.val < 25 ? 25 : g_f_speed.val;
        d = (d * 100) / spd;
        if (d < 20) d = 20;
        if (d > 2000) d = 2000;
        SetTimer(g_hwnd, TIMER_PLAY, (UINT)d, NULL);
    }
}

static void process_now(void) {
    g_dirty = 0;
    if (g_hwnd) KillTimer(g_hwnd, TIMER_DEBOUNCE);
    if (!g_have_src) return;
    PixelerOptions opt; get_options(&opt);
    Animation out; memset(&out, 0, sizeof(out));
    if (!pixeler_process_animation(&g_src, &out, &opt)) { set_status("ERROR: PROCESSING FAILED"); return; }
    pixeler_animation_free(&g_cur);
    g_cur = out; g_have_out = 1;
    if (g_preview_frame >= g_cur.count) g_preview_frame = 0;
    update_info(); schedule_play_timer();
    char st[160];
    snprintf(st, sizeof(st), "%dx%d  |  %d FRAME%s  |  %s",
             g_cur.w, g_cur.h, g_cur.count, g_cur.count == 1 ? "" : "S",
             g_use_palette ? (g_preset_sel >= 0 ? pixeler_preset_get(g_preset_sel)->name : "CUSTOM") : "UNIFORM RGB");
    set_status(st);
    RECT sr = {SCR_X, SCR_Y, SCR_X + SCR_W, SCR_Y + SCR_H};
    InvalidateRect(g_hwnd, &sr, FALSE);
}

static void request_process(void) {
    g_dirty = 1; KillTimer(g_hwnd, TIMER_DEBOUNCE); SetTimer(g_hwnd, TIMER_DEBOUNCE, 55, NULL);
}

static void open_file(const char *path) {
    Animation src; memset(&src, 0, sizeof(src));
    int ok = is_video_path(path) ? load_video_ffmpeg(path, &src) : pixeler_load_animation(path, &src);
    if (!ok) {
        MessageBoxA(g_hwnd, "Could not load file.\nSupported: PNG, JPG, BMP, TGA, GIF, MP4, MOV, MKV, WEBM, AVI.", "Pixeler", MB_ICONERROR);
        return;
    }
    pixeler_animation_free(&g_src); g_src = src; g_have_src = 1;
    strncpy(g_input_path, path, sizeof(g_input_path) - 1);
    dir_of(path, g_last_dir, sizeof(g_last_dir));
    g_preview_frame = 0;
    build_default_output(path);
    process_now();
}

static void save_output(void) {
    if (!g_have_src) { set_status("LOAD MEDIA FIRST"); return; }
    if (g_dirty || !g_have_out) process_now();
    PixelerOptions opt; get_options(&opt);
    char file[MAX_PATH], init_dir[MAX_PATH] = "";
    strncpy(file, g_output_path, sizeof(file) - 1); file[sizeof(file) - 1] = '\0';
    dir_of(g_output_path, init_dir, sizeof(init_dir));
    OPENFILENAMEA ofn; memset(&ofn, 0, sizeof(ofn));
    char filter[] = "Animated GIF (*.gif)\0*.gif\0PNG Image (*.png)\0*.png\0BMP (*.bmp)\0*.bmp\0JPEG (*.jpg)\0*.jpg\0All (*.*)\0*.*\0";
    ofn.lStructSize = sizeof(ofn); ofn.hwndOwner = g_hwnd; ofn.lpstrFilter = filter;
    ofn.lpstrFile = file; ofn.nMaxFile = sizeof(file); ofn.lpstrInitialDir = init_dir[0] ? init_dir : NULL;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_HIDEREADONLY;
    if (!GetSaveFileNameA(&ofn)) return;
    strncpy(g_output_path, file, sizeof(g_output_path) - 1);
    const PixelerPalette *sp = (opt.use_palette && g_palette.count > 0) ? &g_palette : NULL;
    int ok = path_ext_is(file, ".gif")
             ? pixeler_save_animation_ex(file, &g_cur, opt.levels, sp, opt.jpg_quality)
             : pixeler_save_frame_ex(file, &g_cur.frames[g_preview_frame], opt.levels, sp, opt.jpg_quality);
    set_status(ok ? "SAVED OUTPUT!" : "ERROR: SAVE FAILED");
    update_info();
}

static void export_html_dialog(void) {
    if (!g_have_src) { set_status("LOAD MEDIA FIRST"); return; }
    if (g_dirty || !g_have_out) process_now();
    PixelerOptions opt; get_options(&opt);
    char stem[260]; stem_of(g_input_path, stem, sizeof(stem));
    char file[MAX_PATH]; snprintf(file, sizeof(file), "%.180s\\%.64s_crt.html", g_output_dir, stem);
    OPENFILENAMEA ofn; memset(&ofn, 0, sizeof(ofn));
    char filter[] = "HTML5 CRT Player (*.html)\0*.html\0All (*.*)\0*.*\0";
    ofn.lStructSize = sizeof(ofn); ofn.hwndOwner = g_hwnd; ofn.lpstrFilter = filter;
    ofn.lpstrFile = file; ofn.nMaxFile = sizeof(file); ofn.lpstrInitialDir = g_output_dir;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_HIDEREADONLY;
    if (!GetSaveFileNameA(&ofn)) return;
    const char *pname = g_use_palette ? (g_preset_sel >= 0 ? pixeler_preset_get(g_preset_sel)->name : "custom") : "uniform";
    if (pixeler_export_html(file, &g_cur, base_name_of(g_input_path), &opt.fx, pname)) {
        strncpy(g_output_path, file, sizeof(g_output_path) - 1);
        set_status("EXPORTED HTML5 CRT PLAYER!");
        if (MessageBoxA(g_hwnd, "Exported offline HTML5 CRT player!\nOpen in browser?", "Pixeler", MB_YESNO | MB_ICONQUESTION) == IDYES)
            ShellExecuteA(g_hwnd, "open", file, NULL, NULL, SW_SHOWNORMAL);
    }
}

static void open_dialog(void) {
    char file[MAX_PATH] = "";
    OPENFILENAMEA ofn; memset(&ofn, 0, sizeof(ofn));
    char filter[] = "Media (Images/GIF/Video)\0*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif;*.mp4;*.mov;*.mkv;*.webm;*.avi\0All (*.*)\0*.*\0";
    ofn.lStructSize = sizeof(ofn); ofn.hwndOwner = g_hwnd; ofn.lpstrFilter = filter;
    ofn.lpstrFile = file; ofn.nMaxFile = sizeof(file); ofn.lpstrInitialDir = g_last_dir[0] ? g_last_dir : NULL;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_HIDEREADONLY;
    if (GetOpenFileNameA(&ofn)) open_file(file);
}

/* ------------------------------------------------------------------ */
/* launchers & call dialog                                            */
/* ------------------------------------------------------------------ */

static void append_cli_args(char *buf, size_t cap, int inc_style, int inc_scale) {
    PixelerOptions opt; get_options(&opt);
    size_t l = strlen(buf);
    if (inc_scale) { snprintf(buf + l, cap - l, " --scale %.2f", opt.scale); l = strlen(buf); }
    if (g_use_palette && g_palette.count > 0) {
        if (g_preset_sel >= 0) snprintf(buf + l, cap - l, " --preset %s", pixeler_preset_get(g_preset_sel)->id);
        else {
            snprintf(buf + l, cap - l, " --palette \""); l = strlen(buf);
            int mc = g_palette.count < 40 ? g_palette.count : 40;
            for (int i = 0; i < mc; i++) {
                unsigned char *c = g_palette.colors[i].rgb;
                snprintf(buf + l, cap - l, "%s#%02X%02X%02X", i ? "," : "", c[0], c[1], c[2]); l = strlen(buf);
            }
            snprintf(buf + l, cap - l, "\"");
        }
        l = strlen(buf);
        if (g_dither_mode != PIXELER_DITHER_NONE) { snprintf(buf + l, cap - l, " --dither-mode %s", pixeler_dither_mode_name(g_dither_mode)); l = strlen(buf); }
        if (g_duotone) { snprintf(buf + l, cap - l, " --duotone"); l = strlen(buf); }
    } else { snprintf(buf + l, cap - l, " -c %d", opt.levels); l = strlen(buf); }
    if (opt.fx.pixel_size > 1) { snprintf(buf + l, cap - l, " --pixel-size %d", opt.fx.pixel_size); l = strlen(buf); }
    if (opt.fx.contrast) { snprintf(buf + l, cap - l, " --contrast %d", opt.fx.contrast); l = strlen(buf); }
    if (opt.fx.scanlines) { snprintf(buf + l, cap - l, " --scanlines %d", opt.fx.scanlines); l = strlen(buf); }
    if (opt.fx.glitch) { snprintf(buf + l, cap - l, " --glitch %d", opt.fx.glitch); l = strlen(buf); }
    if (opt.fx.rgb_shift) { snprintf(buf + l, cap - l, " --rgb-shift %d", opt.fx.rgb_shift); l = strlen(buf); }
    if (opt.fx.vignette) { snprintf(buf + l, cap - l, " --vignette %d", opt.fx.vignette); l = strlen(buf); }
    if (inc_style) snprintf(buf + l, cap - l, " --style %s%s", style_cli_name(g_preview_style), g_mono ? " --mono" : "");
}

static void launch_cli(const char *args, const char *msg) {
    char exe[1200]; snprintf(exe, sizeof(exe), "%.1000s\\pixeler.exe", g_exe_dir);
    ShellExecuteA(g_hwnd, "open", exe, args, g_exe_dir, SW_SHOWNORMAL);
    set_status(msg);
}

static LRESULT CALLBACK CallDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    static HWND e_peer, e_port, c_src;
    switch (msg) {
    case WM_CREATE:
        CreateWindowExA(0, "STATIC", "Friend IP / Tailscale name:port (blank = listen):", WS_CHILD | WS_VISIBLE, 16, 14, 300, 18, hwnd, NULL, NULL, NULL);
        e_peer = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_call_peer, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 16, 36, 300, 24, hwnd, (HMENU)IDC_CALL_PEER, NULL, NULL);
        CreateWindowExA(0, "STATIC", "Local UDP Port:", WS_CHILD | WS_VISIBLE, 16, 70, 140, 18, hwnd, NULL, NULL, NULL);
        e_port = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_call_port, WS_CHILD | WS_VISIBLE, 16, 92, 96, 24, hwnd, (HMENU)IDC_CALL_PORT, NULL, NULL);
        c_src = CreateWindowExA(0, "BUTTON", "Stream loaded file instead of webcam (test)", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 16, 128, 300, 22, hwnd, (HMENU)IDC_CALL_USE_SRC, NULL, NULL);
        EnableWindow(c_src, g_have_src);
        CreateWindowExA(0, "STATIC", "Privacy: ONLY pixelated video is transmitted.", WS_CHILD | WS_VISIBLE, 16, 158, 300, 18, hwnd, NULL, NULL, NULL);
        CreateWindowExA(0, "BUTTON", "Start Call", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 136, 188, 86, 28, hwnd, (HMENU)IDC_CALL_OK, NULL, NULL);
        CreateWindowExA(0, "BUTTON", "Cancel", WS_CHILD | WS_VISIBLE, 230, 188, 86, 28, hwnd, (HMENU)IDC_CALL_CANCEL, NULL, NULL);
        for (HWND ch = GetWindow(hwnd, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT)) set_font(ch, g_font);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_CALL_OK) {
            GetWindowTextA(e_peer, g_call_peer, sizeof(g_call_peer));
            GetWindowTextA(e_port, g_call_port, sizeof(g_call_port));
            g_call_use_src = SendMessageA(c_src, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_call_accepted = 1; DestroyWindow(hwnd); return 0;
        }
        if (LOWORD(wParam) == IDC_CALL_CANCEL) { DestroyWindow(hwnd); return 0; }
        break;
    case WM_CTLCOLORSTATIC: SetBkMode((HDC)wParam, TRANSPARENT); return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void open_call_dialog(void) {
    g_call_accepted = 0;
    WNDCLASSEXA dc; memset(&dc, 0, sizeof(dc));
    dc.cbSize = sizeof(dc); dc.lpfnWndProc = CallDlgProc;
    dc.hInstance = (HINSTANCE)GetWindowLongPtrA(g_hwnd, GWLP_HINSTANCE);
    dc.hCursor = LoadCursor(NULL, IDC_ARROW); dc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    dc.lpszClassName = "PixelerCallDlg"; RegisterClassExA(&dc);
    RECT pr = {0, 0, 336, 228}; DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRectEx(&pr, st, FALSE, 0);
    HWND dlg = CreateWindowExA(WS_EX_DLGMODALFRAME, dc.lpszClassName, "Start Retro Video Call", st,
                               CW_USEDEFAULT, CW_USEDEFAULT, pr.right - pr.left, pr.bottom - pr.top,
                               g_hwnd, NULL, dc.hInstance, NULL);
    EnableWindow(g_hwnd, FALSE); ShowWindow(dlg, SW_SHOW);
    MSG m;
    while (IsWindow(dlg) && GetMessageA(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageA(&m); }
    EnableWindow(g_hwnd, TRUE); SetForegroundWindow(g_hwnd);
    if (g_call_accepted) {
        char args[2400]; snprintf(args, sizeof(args), "call --port %s", g_call_port[0] ? g_call_port : "5555");
        if (g_call_peer[0]) { size_t l = strlen(args); snprintf(args + l, sizeof(args) - l, " --peer \"%s\"", g_call_peer); }
        if (g_call_use_src && g_have_src) { size_t l = strlen(args); snprintf(args + l, sizeof(args) - l, " --source \"%s\"", g_input_path); }
        append_cli_args(args, sizeof(args), 1, 0);
        launch_cli(args, "LAUNCHED RETRO VIDEO CALL (PIXELATED-ONLY)");
    }
}

/* ------------------------------------------------------------------ */
/* swatch matrix grid                                                 */
/* ------------------------------------------------------------------ */

static int pick_color_dialog(unsigned char rgb[3]) {
    CHOOSECOLORA cc; memset(&cc, 0, sizeof(cc));
    cc.lStructSize = sizeof(cc); cc.hwndOwner = g_hwnd; cc.lpCustColors = g_custom_colors;
    cc.rgbResult = RGB(rgb[0], rgb[1], rgb[2]); cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorA(&cc)) return 0;
    rgb[0] = GetRValue(cc.rgbResult); rgb[1] = GetGValue(cc.rgbResult); rgb[2] = GetBValue(cc.rgbResult);
    return 1;
}

static void add_pal_color(unsigned char r, unsigned char g, unsigned char b) {
    if (!g_use_palette) g_use_palette = 1;
    if (SendMessageA(g_combo_mode, CB_GETCURSEL, 0, 0) == 1) SendMessageA(g_combo_mode, CB_SETCURSEL, 0, 0);
    if (pixeler_palette_contains(&g_palette, r, g, b) >= 0) { set_status("COLOR ALREADY IN BANK"); return; }
    if (!pixeler_palette_add(&g_palette, r, g, b)) return;
    g_preset_sel = -1; SendMessageA(g_combo_preset, CB_SETCURSEL, 0, 0);
    update_enabled(); request_process(); update_info();
    char msg[96]; snprintf(msg, sizeof(msg), "ADDED #%02X%02X%02X  (%d COL)", r, g, b, g_palette.count);
    set_status(msg);
}

static void add_hex_color(void) {
    char txt[64] = ""; unsigned char rgb[3];
    GetWindowTextA(g_edit_hex, txt, sizeof(txt));
    if (!pixeler_parse_hex_color(txt, rgb)) { set_status("INVALID HEX — USE #RRGGBB OR #RGB"); return; }
    add_pal_color(rgb[0], rgb[1], rgb[2]);
    SetWindowTextA(g_edit_hex, "");
}

static int swatch_hit(HWND hwnd, int mx, int my) {
    RECT rc; GetClientRect(hwnd, &rc);
    int step = SWATCH_SIZE + SWATCH_GAP;
    int cols = (rc.right - SWATCH_PAD * 2 + SWATCH_GAP) / step; if (cols < 1) cols = 1;
    int lx = mx - SWATCH_PAD, ly = my + g_swatch_scroll - SWATCH_PAD;
    if (lx < 0 || ly < 0) return -1;
    int col = lx / step, row = ly / step;
    if (col >= cols || (lx % step) >= SWATCH_SIZE || (ly % step) >= SWATCH_SIZE) return -1;
    int idx = row * cols + col;
    return (idx >= 0 && idx < g_palette.count) ? idx : -1;
}

static LRESULT CALLBACK SwatchProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        int en = IsWindowEnabled(hwnd);
        draw_px_box(dc, 0, 0, rc.right, rc.bottom, COL_WELL, COL_OUTLINE, RGB(24, 30, 38), COL_PANEL_EDGE);
        if (g_palette.count == 0) {
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(104, 114, 130));
            SelectObject(dc, g_font_small);
            RECT tr = {8, 8, rc.right - 8, rc.bottom - 8};
            DrawTextA(dc, "EMPTY BANK\n+ADD / #HEX / PRESET", -1, &tr, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        } else {
            int step = SWATCH_SIZE + SWATCH_GAP;
            int cols = (rc.right - SWATCH_PAD * 2 + SWATCH_GAP) / step; if (cols < 1) cols = 1;
            for (int i = 0; i < g_palette.count; i++) {
                int r0 = i / cols, c0 = i % cols;
                int x = SWATCH_PAD + c0 * step, y = SWATCH_PAD + r0 * step - g_swatch_scroll;
                if (y + SWATCH_SIZE < 0 || y > rc.bottom) continue;
                unsigned char *p = g_palette.colors[i].rgb;
                COLORREF col = en ? RGB(p[0], p[1], p[2]) : mix_col(RGB(p[0], p[1], p[2]), COL_WELL, 150);
                draw_px_box(dc, x, y, SWATCH_SIZE, SWATCH_SIZE, col,
                            (en && i == g_swatch_hover) ? COL_ACID : COL_OUTLINE,
                            mix_col(col, RGB(255, 255, 255), 50),
                            mix_col(col, RGB(0, 0, 0), 80));
            }
        }
        EndPaint(hwnd, &ps); return 0;
    }
    case WM_SETCURSOR:
        SetCursor(g_cur_hand ? g_cur_hand : LoadCursor(NULL, IDC_HAND));
        return TRUE;
    case WM_VSCROLL: {
        SCROLLINFO si; memset(&si, 0, sizeof(si)); si.cbSize = sizeof(si); si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);
        int pos = si.nPos;
        switch (LOWORD(wParam)) {
        case SB_LINEUP: pos -= 16; break;
        case SB_LINEDOWN: pos += 16; break;
        case SB_PAGEUP: pos -= (int)si.nPage; break;
        case SB_PAGEDOWN: pos += (int)si.nPage; break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        }
        g_swatch_scroll = pos; update_swatch_scrollbar(); InvalidateRect(hwnd, NULL, FALSE); return 0;
    }
    case WM_MOUSEWHEEL:
        g_swatch_scroll -= (GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA) * 30;
        update_swatch_scrollbar(); InvalidateRect(hwnd, NULL, FALSE); return 0;
    case WM_MOUSEMOVE:
        if (IsWindowEnabled(hwnd)) {
            int idx = swatch_hit(hwnd, (short)LOWORD(lParam), (short)HIWORD(lParam));
            if (idx != g_swatch_hover) {
                g_swatch_hover = idx; InvalidateRect(hwnd, NULL, FALSE);
                if (idx >= 0) {
                    unsigned char *c = g_palette.colors[idx].rgb;
                    char msg[96]; snprintf(msg, sizeof(msg), "SWATCH #%d  #%02X%02X%02X  (CLICK EDIT / RIGHT-CLICK DEL)", idx + 1, c[0], c[1], c[2]);
                    set_status(msg);
                }
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0}; TrackMouseEvent(&tme);
            }
        }
        return 0;
    case WM_MOUSELEAVE:
        if (g_swatch_hover != -1) { g_swatch_hover = -1; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    case WM_LBUTTONDOWN:
        if (IsWindowEnabled(hwnd)) {
            int idx = swatch_hit(hwnd, (short)LOWORD(lParam), (short)HIWORD(lParam));
            if (idx >= 0) {
                unsigned char rgb[3] = {g_palette.colors[idx].rgb[0], g_palette.colors[idx].rgb[1], g_palette.colors[idx].rgb[2]};
                if (pick_color_dialog(rgb)) {
                    pixeler_palette_set(&g_palette, idx, rgb[0], rgb[1], rgb[2]);
                    g_preset_sel = -1; SendMessageA(g_combo_preset, CB_SETCURSEL, 0, 0);
                    refresh_swatch_grid(); request_process();
                }
            }
        }
        return 0;
    case WM_RBUTTONDOWN:
        if (IsWindowEnabled(hwnd)) {
            int idx = swatch_hit(hwnd, (short)LOWORD(lParam), (short)HIWORD(lParam));
            if (idx >= 0) {
                pixeler_palette_remove(&g_palette, idx); g_swatch_hover = -1; g_preset_sel = -1;
                SendMessageA(g_combo_preset, CB_SETCURSEL, 0, 0);
                refresh_swatch_grid(); request_process(); update_info();
            }
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static int sample_src_px(int mx, int my, unsigned char rgb[3]) {
    if (!g_have_src || g_prev_dw <= 0 || g_prev_dh <= 0) return 0;
    if (mx < g_prev_dx || mx >= g_prev_dx + g_prev_dw || my < g_prev_dy || my >= g_prev_dy + g_prev_dh) return 0;
    int fi = g_preview_frame < g_src.count ? g_preview_frame : 0;
    const Image *im = &g_src.frames[fi];
    int sx = (int)((long long)(mx - g_prev_dx) * im->w / g_prev_dw);
    int sy = (int)((long long)(my - g_prev_dy) * im->h / g_prev_dh);
    if (sx < 0) sx = 0;
    if (sx >= im->w) sx = im->w - 1;
    if (sy < 0) sy = 0;
    if (sy >= im->h) sy = im->h - 1;
    const unsigned char *p = im->px + ((size_t)sy * im->w + sx) * im->n;
    rgb[0] = p[0]; rgb[1] = im->n > 1 ? p[1] : p[0]; rgb[2] = im->n > 2 ? p[2] : p[0];
    return 1;
}

static HWND add_combo(HWND parent, int id, int x, int y, int w, int drop_h) {
    HWND c = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                             x, y, w, drop_h, parent, (HMENU)(INT_PTR)id,
                             (HINSTANCE)GetWindowLongPtrA(parent, GWLP_HINSTANCE), NULL);
    set_font(c, g_font);
    return c;
}

static void create_controls(HWND hwnd) {
    /* ===== DECK / FILE (x=48, y=106, w=212, h=198) ===== */
    add_btn(hwnd, IDC_BTN_OPEN, "OPEN", 58, 132, 62, 26, RGB(58, 68, 84), 0, 0, 0);
    add_btn(hwnd, IDC_BTN_SAVE, "SAVE", 123, 132, 62, 26, COL_ORANGE, 0, 0, 0);
    add_btn(hwnd, IDC_BTN_HTML, "HTML", 188, 132, 62, 26, RGB(44, 102, 126), 0, 0, 0);

    g_combo_mode = add_combo(hwnd, IDC_COMBO_MODE, 58, 165, 192, 140);
    SendMessageA(g_combo_mode, CB_ADDSTRING, 0, (LPARAM)"Retro (resize + colors)");
    SendMessageA(g_combo_mode, CB_ADDSTRING, 0, (LPARAM)"Downscale only");
    SendMessageA(g_combo_mode, CB_ADDSTRING, 0, (LPARAM)"Colors only (full size)");
    SendMessageA(g_combo_mode, CB_SETCURSEL, 0, 0);

    add_fader(hwnd, &g_f_scale,  IDC_FADER_SCALE,  "SCALE",  "%",   58, 194, 192, 5, 100, 50, COL_ACID, 0);
    add_fader(hwnd, &g_f_levels, IDC_FADER_LEVELS, "LEVELS", "/ch", 58, 229, 192, 2, 8, 4, COL_AMBER, 0);

    add_btn(hwnd, IDC_BTN_NEAREST, "NEAREST", 58,  268, 76, 26, RGB(46, 54, 66), 1, COL_AMBER, 1);
    add_btn(hwnd, IDC_BTN_ANIM,    "PLAY",    137, 268, 56, 26, RGB(46, 54, 66), 1, COL_ACID, 1);
    add_btn(hwnd, IDC_BTN_PREV,    "<",       196, 268, 25, 26, RGB(52, 62, 76), 0, 0, 0);
    add_btn(hwnd, IDC_BTN_NEXT,    ">",       225, 268, 25, 26, RGB(52, 62, 76), 0, 0, 0);

    /* ===== COLOR BANK (x=48, y=312, w=212, h=326) ===== */
    add_btn(hwnd, IDC_BTN_USE_PAL,   "PALETTE", 58,  338, 94, 24, RGB(46, 54, 66), 1, COL_ACID, 0);
    add_btn(hwnd, IDC_BTN_DUOTONE,   "DUOTONE", 156, 338, 94, 24, RGB(46, 54, 66), 1, COL_AMBER, 0);

    add_btn(hwnd, IDC_BTN_ADD_COLOR, "+ADD", 58,  367, 62, 24, RGB(54, 64, 78), 0, 0, 0);
    add_btn(hwnd, IDC_BTN_PICK,      "PICK", 123, 367, 62, 24, RGB(46, 54, 66), 1, COL_CYAN, 0);
    add_btn(hwnd, IDC_BTN_CLEAR_PAL, "CLR",  188, 367, 62, 24, RGB(94, 46, 58), 0, 0, 0);

    g_edit_hex = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                                 58, 397, 134, 22, hwnd, (HMENU)IDC_EDIT_HEX,
                                 (HINSTANCE)GetWindowLongPtrA(hwnd, GWLP_HINSTANCE), NULL);
    set_font(g_edit_hex, g_font_mono);
    SendMessageA(g_edit_hex, EM_SETCUEBANNER, FALSE, (LPARAM)L"#D8FF2A");
    add_btn(hwnd, IDC_BTN_HEX_ADD, "SET", 196, 396, 54, 24, RGB(58, 68, 82), 0, 0, 0);

    g_combo_preset = add_combo(hwnd, IDC_COMBO_PRESET, 58, 425, 192, 260);
    SendMessageA(g_combo_preset, CB_ADDSTRING, 0, (LPARAM)"Load preset palette...");
    for (int i = 0; i < pixeler_preset_count(); i++)
        SendMessageA(g_combo_preset, CB_ADDSTRING, 0, (LPARAM)pixeler_preset_get(i)->name);
    SendMessageA(g_combo_preset, CB_SETCURSEL, 0, 0);

    g_combo_dither = add_combo(hwnd, IDC_COMBO_DITHER, 58, 453, 192, 180);
    SendMessageA(g_combo_dither, CB_ADDSTRING, 0, (LPARAM)"Dither: None");
    SendMessageA(g_combo_dither, CB_ADDSTRING, 0, (LPARAM)"Dither: Floyd-Steinberg");
    SendMessageA(g_combo_dither, CB_ADDSTRING, 0, (LPARAM)"Dither: Bayer 2x2");
    SendMessageA(g_combo_dither, CB_ADDSTRING, 0, (LPARAM)"Dither: Bayer 4x4 (Cross)");
    SendMessageA(g_combo_dither, CB_ADDSTRING, 0, (LPARAM)"Dither: Bayer 8x8");
    SendMessageA(g_combo_dither, CB_ADDSTRING, 0, (LPARAM)"Dither: Atkinson (Mac)");
    SendMessageA(g_combo_dither, CB_SETCURSEL, 0, 0);

    g_swatch_grid = CreateWindowExA(0, "PixelerSwatchGrid", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL,
                                    58, 482, 192, 118, hwnd, (HMENU)IDC_SWATCH_GRID,
                                    (HINSTANCE)GetWindowLongPtrA(hwnd, GWLP_HINSTANCE), NULL);

    add_btn(hwnd, IDC_BTN_REVEAL, "REVEAL OUTPUT", 58, 606, 192, 24, RGB(46, 54, 68), 0, 0, 0);

    /* ===== FX & SHADERS (x=270, y=106, w=210, h=292) ===== */
    add_fader(hwnd, &g_f_pxsize,   IDC_FADER_PXSIZE,   "PIXEL SIZE", "x",  280, 132, 190, 1, 10, 1, COL_CYAN, 0);
    add_fader(hwnd, &g_f_contrast, IDC_FADER_CONTRAST, "CONTRAST",   "",   280, 165, 190, -100, 100, 0, COL_AMBER, 0);
    add_fader(hwnd, &g_f_scan,     IDC_FADER_SCAN,     "CRT SCAN",   "%",  280, 198, 190, 0, 100, 0, COL_GREEN, 0);
    add_fader(hwnd, &g_f_glitch,   IDC_FADER_GLITCH,   "VHS GLITCH", "%",  280, 231, 190, 0, 100, 0, COL_CORAL, 0);
    add_fader(hwnd, &g_f_rgbshift, IDC_FADER_RGBSHIFT, "RGB SHIFT",  "px", 280, 264, 190, 0, 12, 0, COL_VIOLET, 0);
    add_fader(hwnd, &g_f_vign,     IDC_FADER_VIGNETTE, "VIGNETTE",   "%",  280, 297, 190, 0, 100, 0, RGB(194, 206, 224), 0);
    add_fader(hwnd, &g_f_speed,    IDC_FADER_SPEED,    "SPEED",      "",   280, 330, 190, 25, 300, 100, COL_ACID, 1);
    add_btn(hwnd, IDC_BTN_RESET_FX, "RESET FX", 280, 366, 190, 24, RGB(88, 44, 56), 0, 0, 0);

    /* ===== LIVE & INFO (x=270, y=406, w=210, h=232) ===== */
    g_combo_style = add_combo(hwnd, IDC_COMBO_STYLE, 280, 432, 124, 200);
    SendMessageA(g_combo_style, CB_ADDSTRING, 0, (LPARAM)"Pixels");
    SendMessageA(g_combo_style, CB_ADDSTRING, 0, (LPARAM)"Blocks");
    SendMessageA(g_combo_style, CB_ADDSTRING, 0, (LPARAM)"Braille 2x4");
    SendMessageA(g_combo_style, CB_ADDSTRING, 0, (LPARAM)"ASCII");
    SendMessageA(g_combo_style, CB_ADDSTRING, 0, (LPARAM)"Shades");
    SendMessageA(g_combo_style, CB_ADDSTRING, 0, (LPARAM)"Matrix Rain");
    SendMessageA(g_combo_style, CB_ADDSTRING, 0, (LPARAM)"Neon Edge");
    SendMessageA(g_combo_style, CB_SETCURSEL, 0, 0);
    add_btn(hwnd, IDC_BTN_MONO, "MONO", 408, 431, 62, 24, RGB(46, 54, 66), 1, COL_CYAN, 0);

    add_btn(hwnd, IDC_BTN_TUI,       "TUI EDIT", 280, 462, 92, 26, RGB(44, 56, 48), 1, COL_ACID, 1);
    add_btn(hwnd, IDC_BTN_TERM_PLAY, "PLAY CLI", 378, 462, 92, 26, RGB(42, 56, 54), 1, COL_GREEN, 1);
    add_btn(hwnd, IDC_BTN_WEBCAM,    "WEBCAM",   280, 493, 92, 26, RGB(40, 54, 66), 1, COL_CYAN, 1);
    add_btn(hwnd, IDC_BTN_OVERLAY,   "OVERLAY",  378, 493, 92, 26, RGB(60, 52, 42), 1, COL_AMBER, 1);
    add_btn(hwnd, IDC_BTN_CALL,      "RETRO VIDEO CALL...", 280, 524, 190, 28, RGB(82, 42, 58), 1, COL_CORAL, 1);

    update_enabled();
}

static int pt_in_circle(int mx, int my, int cx, int cy, int r) {
    int dx = mx - cx, dy = my - cy;
    return (dx * dx + dy * dy) <= (r * r);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        g_hwnd = hwnd;
        DragAcceptFiles(hwnd, TRUE);
        aq_init();
        create_controls(hwnd);
        SetTimer(hwnd, TIMER_AQUARIUM, 65, NULL);
        if (g_initial_file[0]) SetTimer(hwnd, 100, 50, NULL);
        return 0;

    case WM_TIMER:
        if (wParam == 100) { KillTimer(hwnd, 100); if (g_initial_file[0]) open_file(g_initial_file); return 0; }
        if (wParam == TIMER_DEBOUNCE) { KillTimer(hwnd, TIMER_DEBOUNCE); process_now(); return 0; }
        if (wParam == TIMER_AQUARIUM) {
            aq_step_and_render();
            RECT tr = {TANK_X - 4, TANK_Y - 4, TANK_X + TANK_W + 4, TANK_Y + TANK_H + 4};
            InvalidateRect(hwnd, &tr, FALSE);
            return 0;
        }
        if (wParam == TIMER_PLAY) {
            if (g_have_out && g_playing) {
                g_tick++;
                if (g_cur.count > 1) g_preview_frame = (g_preview_frame + 1) % g_cur.count;
                schedule_play_timer();
                RECT sr = {SCR_X, SCR_Y, SCR_X + SCR_W, SCR_Y + SCR_H};
                InvalidateRect(hwnd, &sr, FALSE);
                update_info();
            } else KillTimer(hwnd, TIMER_PLAY);
            return 0;
        }
        break;

    case WM_FADER_CHANGE:
        if ((int)wParam == IDC_FADER_SPEED) schedule_play_timer();
        else request_process();
        return 0;

    case WM_SETCURSOR:
        if ((HWND)wParam == hwnd) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
            if (g_picking && pt.x >= SCR_X && pt.x < SCR_X + SCR_W && pt.y >= SCR_Y && pt.y < SCR_Y + SCR_H) {
                SetCursor(g_cur_cross); return TRUE;
            }
            if (pt_in_circle(pt.x, pt.y, MIN_CX, MIN_CY, MIN_R + 3) ||
                pt_in_circle(pt.x, pt.y, CLS_CX, CLS_CY, CLS_R + 3) ||
                (pt.x >= TANK_X && pt.x < TANK_X + TANK_W && pt.y >= TANK_Y && pt.y < TANK_Y + TANK_H)) {
                SetCursor(g_cur_hand); return TRUE;
            }
            SetCursor(g_cur_arrow);
            return TRUE;
        }
        break;

    case WM_MOUSEMOVE: {
        int mx = (short)LOWORD(lParam), my = (short)HIWORD(lParam);
        int hm = pt_in_circle(mx, my, MIN_CX, MIN_CY, MIN_R + 2);
        int hc = pt_in_circle(mx, my, CLS_CX, CLS_CY, CLS_R + 2);
        if (hm != g_hover_min || hc != g_hover_cls) {
            g_hover_min = hm; g_hover_cls = hc;
            RECT br = {MIN_CX - MIN_R - 8, MIN_CY - MIN_R - 8, CLS_CX + CLS_R + 8, CLS_CY + CLS_R + 8};
            InvalidateRect(hwnd, &br, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        int mx = (short)LOWORD(lParam), my = (short)HIWORD(lParam);
        /* 1. Round Minimize (-) button */
        if (pt_in_circle(mx, my, MIN_CX, MIN_CY, MIN_R + 2)) {
            ShowWindow(hwnd, SW_MINIMIZE);
            return 0;
        }
        /* 2. Round Close (x) button */
        if (pt_in_circle(mx, my, CLS_CX, CLS_CY, CLS_R + 2)) {
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        /* 3. Click interactive fish aquarium to drop food + bubbles! */
        if (mx >= TANK_X && mx < TANK_X + TANK_W && my >= TANK_Y && my < TANK_Y + TANK_H) {
            aq_drop_food(mx - TANK_X);
            set_status("BLOOP! DROPPED FISH FOOD PELLET");
            return 0;
        }
        /* 4. Pixel picker inside canvas */
        if (g_picking) {
            unsigned char rgb[3];
            if (sample_src_px(mx, my, rgb)) add_pal_color(rgb[0], rgb[1], rgb[2]);
            return 0;
        }
        /* 5. Drag the tablet window via the top handlebar & mascot logo! */
        if (my >= TAB_Y - 12 && my < APP_Y && mx >= TAB_X && mx < TAB_X + TAB_W) {
            ReleaseCapture();
            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        return 0;
    }

    case WM_RBUTTONDOWN:
        if (g_picking) { g_picking = 0; set_btn_on(IDC_BTN_PICK, 0); set_status("PICKER OFF"); }
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wParam), code = HIWORD(wParam);
        if (id == IDC_BTN_OPEN && code == BN_CLICKED) { g_picking = 0; set_btn_on(IDC_BTN_PICK, 0); open_dialog(); }
        else if (id == IDC_BTN_SAVE && code == BN_CLICKED) save_output();
        else if (id == IDC_BTN_HTML && code == BN_CLICKED) export_html_dialog();
        else if (id == IDC_BTN_REVEAL && code == BN_CLICKED) {
            if (g_output_path[0] && GetFileAttributesA(g_output_path) != INVALID_FILE_ATTRIBUTES) {
                char pr[1200]; snprintf(pr, sizeof(pr), "/select,\"%s\"", g_output_path);
                ShellExecuteA(hwnd, "open", "explorer.exe", pr, NULL, SW_SHOWNORMAL);
            } else ShellExecuteA(hwnd, "open", g_output_dir, NULL, NULL, SW_SHOWNORMAL);
        }
        else if (id == IDC_COMBO_MODE && code == CBN_SELCHANGE) { update_enabled(); request_process(); }
        else if (id == IDC_BTN_NEAREST && code == BN_CLICKED) { g_nearest = !g_nearest; update_enabled(); request_process(); }
        else if (id == IDC_BTN_ANIM && code == BN_CLICKED) { g_playing = !g_playing; update_enabled(); schedule_play_timer(); }
        else if (id == IDC_BTN_PREV && code == BN_CLICKED && g_have_out && g_cur.count > 1) {
            g_preview_frame = (g_preview_frame - 1 + g_cur.count) % g_cur.count;
            RECT sr = {SCR_X, SCR_Y, SCR_X + SCR_W, SCR_Y + SCR_H}; InvalidateRect(hwnd, &sr, FALSE); update_info();
        }
        else if (id == IDC_BTN_NEXT && code == BN_CLICKED && g_have_out && g_cur.count > 1) {
            g_preview_frame = (g_preview_frame + 1) % g_cur.count;
            RECT sr = {SCR_X, SCR_Y, SCR_X + SCR_W, SCR_Y + SCR_H}; InvalidateRect(hwnd, &sr, FALSE); update_info();
        }
        else if (id == IDC_BTN_USE_PAL && code == BN_CLICKED) { g_use_palette = !g_use_palette; if (!g_use_palette) g_picking = 0; update_enabled(); request_process(); }
        else if (id == IDC_BTN_DUOTONE && code == BN_CLICKED) { g_duotone = !g_duotone; update_enabled(); request_process(); }
        else if (id == IDC_BTN_ADD_COLOR && code == BN_CLICKED) { unsigned char rgb[3] = {216, 255, 42}; if (pick_color_dialog(rgb)) add_pal_color(rgb[0], rgb[1], rgb[2]); }
        else if (id == IDC_BTN_PICK && code == BN_CLICKED) {
            if (!g_have_src) set_status("LOAD MEDIA FIRST TO PICK PIXELS");
            else { g_picking = !g_picking; if (g_picking) g_use_palette = 1; update_enabled(); set_status(g_picking ? "PICKER ON — CLICK PREVIEW TO SAMPLE" : "PICKER OFF"); }
        }
        else if (id == IDC_BTN_CLEAR_PAL && code == BN_CLICKED) {
            pixeler_palette_clear(&g_palette); g_preset_sel = -1; g_swatch_hover = -1; g_swatch_scroll = 0;
            SendMessageA(g_combo_preset, CB_SETCURSEL, 0, 0); refresh_swatch_grid(); request_process(); update_info();
        }
        else if (id == IDC_BTN_HEX_ADD && code == BN_CLICKED) add_hex_color();
        else if (id == IDC_COMBO_PRESET && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageA(g_combo_preset, CB_GETCURSEL, 0, 0);
            if (sel >= 1 && pixeler_palette_load_preset(&g_palette, sel - 1)) {
                g_preset_sel = sel - 1; g_use_palette = 1; g_swatch_hover = -1; g_swatch_scroll = 0;
                if (SendMessageA(g_combo_mode, CB_GETCURSEL, 0, 0) == 1) SendMessageA(g_combo_mode, CB_SETCURSEL, 0, 0);
                update_enabled(); request_process(); update_info();
            }
        }
        else if (id == IDC_COMBO_DITHER && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageA(g_combo_dither, CB_GETCURSEL, 0, 0);
            g_dither_mode = (sel >= 0 && sel <= 5) ? (PixelerDither)sel : PIXELER_DITHER_NONE;
            request_process();
        }
        else if (id == IDC_BTN_RESET_FX && code == BN_CLICKED) {
            g_f_pxsize.val = 1; g_f_contrast.val = 0; g_f_scan.val = 0;
            g_f_glitch.val = 0; g_f_rgbshift.val = 0; g_f_vign.val = 0;
            InvalidateRect(g_f_pxsize.hwnd, NULL, FALSE); InvalidateRect(g_f_contrast.hwnd, NULL, FALSE);
            InvalidateRect(g_f_scan.hwnd, NULL, FALSE); InvalidateRect(g_f_glitch.hwnd, NULL, FALSE);
            InvalidateRect(g_f_rgbshift.hwnd, NULL, FALSE); InvalidateRect(g_f_vign.hwnd, NULL, FALSE);
            request_process(); set_status("FX RESET");
        }
        else if (id == IDC_COMBO_STYLE && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageA(g_combo_style, CB_GETCURSEL, 0, 0);
            g_preview_style = (sel >= 0 && sel <= 6) ? (PreviewStyle)sel : PSTYLE_PIXELS;
            schedule_play_timer();
            RECT sr = {SCR_X, SCR_Y, SCR_X + SCR_W, SCR_Y + SCR_H}; InvalidateRect(hwnd, &sr, FALSE);
        }
        else if (id == IDC_BTN_MONO && code == BN_CLICKED) {
            g_mono = !g_mono; update_enabled();
            RECT sr = {SCR_X, SCR_Y, SCR_X + SCR_W, SCR_Y + SCR_H}; InvalidateRect(hwnd, &sr, FALSE);
        }
        else if (id == IDC_BTN_TUI && code == BN_CLICKED) {
            if (!g_have_src) set_status("LOAD MEDIA FIRST");
            else { char args[2400]; snprintf(args, sizeof(args), "tui \"%s\"", g_input_path); append_cli_args(args, sizeof(args), 1, 1); launch_cli(args, "LAUNCHED INTERACTIVE TUI EDITOR"); }
        }
        else if (id == IDC_BTN_TERM_PLAY && code == BN_CLICKED) {
            if (!g_have_src) set_status("LOAD MEDIA FIRST");
            else { char args[2400]; snprintf(args, sizeof(args), "play \"%s\" --fit", g_input_path); append_cli_args(args, sizeof(args), 1, 1); launch_cli(args, "LAUNCHED TERMINAL PLAYER"); }
        }
        else if (id == IDC_BTN_WEBCAM && code == BN_CLICKED) {
            char args[2400]; strcpy(args, "webcam"); append_cli_args(args, sizeof(args), 1, 0); launch_cli(args, "LAUNCHED WEBCAM MIRROR");
        }
        else if (id == IDC_BTN_OVERLAY && code == BN_CLICKED) {
            char args[2400]; strcpy(args, "overlay"); append_cli_args(args, sizeof(args), 0, 0);
            if (g_f_pxsize.val <= 1) strcat(args, " --pixel-size 3");
            launch_cli(args, "LIVE DISPLAY FILTER (CTRL+ALT+Q TO QUIT)");
        }
        else if (id == IDC_BTN_CALL && code == BN_CLICKED) open_call_dialog();
        return 0;
    }

    case WM_DROPFILES: {
        HDROP drop = (HDROP)wParam; char file[MAX_PATH] = "";
        DragQueryFileA(drop, 0, file, sizeof(file)); DragFinish(drop);
        if (file[0]) open_file(file);
        return 0;
    }

    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wParam;
        SetTextColor(dc, COL_ACID);
        SetBkColor(dc, COL_WELL);
        return (LRESULT)g_edit_brush;
    }

    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wParam;
        if ((HWND)lParam == g_edit_hex) {
            SetTextColor(dc, RGB(88, 98, 114));
            SetBkColor(dc, COL_WELL);
            return (LRESULT)g_edit_brush;
        }
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)g_well_brush;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps);
        if (!g_tablet_bmp) build_tablet_bg(dc);
        BitBlt(dc, 0, 0, CLIENT_W, CLIENT_H, g_tablet_dc, 0, 0, SRCCOPY);

        /* Live animated pixel fish aquarium */
        paint_aquarium(dc);

        /* Protruding circular pixel Minimize (-) and Close (x) buttons */
        draw_circle_btn(dc, MIN_CX, MIN_CY, MIN_R, COL_AMBER, COL_OUTLINE, 0, g_hover_min);
        draw_circle_btn(dc, CLS_CX, CLS_CY, CLS_R, COL_CORAL, RGB(255, 255, 255), 1, g_hover_cls);

        /* Recessed pixel info box inside LIVE & INFO module */
        draw_px_box(dc, 280, 560, 190, 70, COL_WELL, COL_OUTLINE, RGB(24, 30, 38), COL_PANEL_EDGE);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, COL_ACID);
        SelectObject(dc, g_font_mono);
        char ibuf[220];
        if (!g_have_src) {
            snprintf(ibuf, sizeof(ibuf), "SRC: --\nPAL: %d COL\nDIT: %s\nFRM: 0/0",
                     g_palette.count, pixeler_dither_mode_name(g_dither_mode));
        } else {
            snprintf(ibuf, sizeof(ibuf), "%.16s\n%dx%d -> %dx%d\n%.10s / %s\nFRM %d/%d",
                     base_name_of(g_input_path), g_src.w, g_src.h,
                     g_have_out ? g_cur.w : 0, g_have_out ? g_cur.h : 0,
                     g_use_palette ? (g_preset_sel >= 0 ? pixeler_preset_get(g_preset_sel)->id : "custom") : "uniform",
                     pixeler_dither_mode_name(g_dither_mode),
                     g_have_out ? g_preview_frame + 1 : 0, g_have_out ? g_cur.count : 0);
        }
        RECT itr = {286, 566, 464, 626};
        DrawTextA(dc, ibuf, -1, &itr, DT_LEFT | DT_TOP | DT_NOPREFIX);

        /* Status bar inside tablet app frame */
        fill_rect_rgb(dc, 50, 646, APP_W - 28, 20, COL_WELL);
        SetTextColor(dc, COL_ACID);
        SelectObject(dc, g_font_mono);
        RECT fl = {58, 646, APP_X + APP_W - 230, 666};
        DrawTextA(dc, g_status, -1, &fl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (g_have_out) {
            char right_s[96];
            snprintf(right_s, sizeof(right_s), "%dx%d  F%d/%d", g_cur.w, g_cur.h, g_preview_frame + 1, g_cur.count);
            RECT frt = {APP_X + APP_W - 220, 646, APP_X + APP_W - 20, 666};
            SetTextColor(dc, COL_CYAN);
            DrawTextA(dc, right_s, -1, &frt, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }

        paint_monitor(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_PLAY); KillTimer(hwnd, TIMER_DEBOUNCE);
        KillTimer(hwnd, TIMER_AQUARIUM); KillTimer(hwnd, 100);
        pixeler_animation_free(&g_src); pixeler_animation_free(&g_cur); pixeler_palette_free(&g_palette);
        if (g_tablet_dc) DeleteDC(g_tablet_dc);
        if (g_tablet_bmp) DeleteObject(g_tablet_bmp);
        if (g_aq_dc) DeleteDC(g_aq_dc);
        if (g_aq_bmp) DeleteObject(g_aq_bmp);
        if (g_back_dc) DeleteDC(g_back_dc);
        if (g_back_bmp) DeleteObject(g_back_bmp);
        if (g_img_dc) DeleteDC(g_img_dc);
        if (g_img_bmp) DeleteObject(g_img_bmp);
        if (g_checker_brush) DeleteObject(g_checker_brush);
        if (g_well_brush) DeleteObject(g_well_brush);
        if (g_key_brush) DeleteObject(g_key_brush);
        if (g_edit_brush) DeleteObject(g_edit_brush);
        if (g_font) DeleteObject(g_font);
        if (g_font_bold) DeleteObject(g_font_bold);
        if (g_font_small) DeleteObject(g_font_small);
        if (g_font_mono) DeleteObject(g_font_mono);
        if (g_font_px) DeleteObject(g_font_px);
        if (g_cur_arrow) DestroyCursor(g_cur_arrow);
        if (g_cur_hand) DestroyCursor(g_cur_hand);
        if (g_cur_cross) DestroyCursor(g_cur_cross);
        PostQuitMessage(0);
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nShow) {
    (void)hPrev; (void)nShow;
    SetProcessDPIAware();
    pixeler_palette_init(&g_palette);

    char exe_path[MAX_PATH] = ""; GetModuleFileNameA(NULL, exe_path, sizeof(exe_path));
    dir_of(exe_path, g_exe_dir, sizeof(g_exe_dir));
    snprintf(g_output_dir, sizeof(g_output_dir), "%.900s\\output", g_exe_dir);
    pixeler_ensure_parent_dirs(g_output_dir);
    snprintf(g_last_dir, sizeof(g_last_dir), "%.900s", g_exe_dir);

    if (lpCmdLine && lpCmdLine[0]) {
        const char *p = lpCmdLine;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '"') {
            p++; size_t i = 0;
            while (*p && *p != '"' && i < sizeof(g_initial_file) - 1) g_initial_file[i++] = *p++;
            g_initial_file[i] = '\0';
        } else strncpy(g_initial_file, p, sizeof(g_initial_file) - 1);
    }

    g_font       = make_font("Segoe UI", 9, 0);
    g_font_bold  = make_font("Consolas", 8, 1);
    g_font_small = make_font("Consolas", 7, 1);
    g_font_mono  = make_font("Consolas", 8, 0);
    g_font_px    = make_font("Consolas", 13, 1);
    g_checker_brush = make_checker_brush();
    g_well_brush    = CreateSolidBrush(COL_WELL);
    g_key_brush     = CreateSolidBrush(COL_KEY);
    g_edit_brush    = CreateSolidBrush(COL_WELL);
    init_pixel_cursors();

    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    WNDCLASSEXA bc; memset(&bc, 0, sizeof(bc));
    bc.cbSize = sizeof(bc); bc.lpfnWndProc = BtnProc; bc.hInstance = hInst;
    bc.hCursor = g_cur_hand; bc.lpszClassName = "PixelerPxBtn";
    RegisterClassExA(&bc);

    WNDCLASSEXA fc; memset(&fc, 0, sizeof(fc));
    fc.cbSize = sizeof(fc); fc.lpfnWndProc = FaderProc; fc.hInstance = hInst;
    fc.hCursor = g_cur_hand; fc.lpszClassName = "PixelerPxFader";
    RegisterClassExA(&fc);

    WNDCLASSEXA sc; memset(&sc, 0, sizeof(sc));
    sc.cbSize = sizeof(sc); sc.lpfnWndProc = SwatchProc; sc.hInstance = hInst;
    sc.hCursor = g_cur_hand; sc.lpszClassName = "PixelerSwatchGrid";
    RegisterClassExA(&sc);

    /* Load embedded Concept #5 Bayer Mascot icon! */
    HICON h_ico = LoadIconA(hInst, "IDI_APP_ICON");
    if (!h_ico) h_ico = LoadIcon(NULL, IDI_APPLICATION);

    WNDCLASSEXA wc; memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc); wc.style = CS_HREDRAW | CS_VREDRAW; wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst; wc.hCursor = g_cur_arrow;
    wc.hbrBackground = NULL; wc.lpszClassName = "PixelerTabletClass";
    wc.hIcon = h_ico; wc.hIconSm = h_ico;
    if (!RegisterClassExA(&wc)) return 1;

    /* Center the frameless custom-shaped tablet cleanly on screen */
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int wx = (sw - CLIENT_W) / 2;
    int wy = (sh - CLIENT_H) / 2;
    if (wx < 0) wx = 0;
    if (wy < 0) wy = 0;

    HWND hwnd = CreateWindowExA(WS_EX_LAYERED, wc.lpszClassName,
                                "Pixeler Studio",
                                WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                                wx, wy, CLIENT_W, CLIENT_H,
                                NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    SetLayeredWindowAttributes(hwnd, COL_KEY, 0, LWA_COLORKEY);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN && m.hwnd == g_edit_hex) { add_hex_color(); continue; }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
            if (g_picking) { g_picking = 0; set_btn_on(IDC_BTN_PICK, 0); set_status("PICKER OFF"); continue; }
            PostMessageA(hwnd, WM_CLOSE, 0, 0); continue;
        }
        TranslateMessage(&m); DispatchMessageA(&m);
    }
    return (int)m.wParam;
}
