/* pixeler.c - downscale images and prune color bandwidth for a retro style.
 * Supports static images and animated GIFs (input and output).
 *
 * Build (gcc/mingw):
 *   gcc -O2 pixeler.c pixeler_core.c -o pixeler.exe -lm
 *
 * Build (MSVC):
 *   cl /O2 pixeler.c pixeler_core.c
 *
 * Dependencies: stb_image.h and stb_image_write.h (single-header, no install).
 *   https://raw.githubusercontent.com/nothings/stb/master/stb_image.h
 *   https://raw.githubusercontent.com/nothings/stb/master/stb_image_write.h
 */

#include "pixeler_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <signal.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <io.h>
#include <conio.h>
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#else
#include <unistd.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#endif

static volatile sig_atomic_t g_stop_play = 0;

#ifdef _WIN32
static BOOL WINAPI console_ctrl_handler(DWORD ctrl) {
    if (ctrl == CTRL_C_EVENT || ctrl == CTRL_BREAK_EVENT || ctrl == CTRL_CLOSE_EVENT) {
        g_stop_play = 1;
        return TRUE;
    }
    return FALSE;
}
#else
static void sigint_handler(int sig) {
    (void)sig;
    g_stop_play = 1;
}
#endif

static void px_sleep_ms(int ms) {
    if (ms <= 0) return;
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000u);
#endif
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

static int sb_reserve(StrBuf *sb, size_t extra) {
    if (sb->len + extra + 1 <= sb->cap) return 1;
    size_t ncap = sb->cap ? sb->cap * 2 : 4096;
    while (ncap < sb->len + extra + 1) ncap *= 2;
    char *nd = (char *)realloc(sb->data, ncap);
    if (!nd) return 0;
    sb->data = nd;
    sb->cap = ncap;
    return 1;
}

static int sb_append_mem(StrBuf *sb, const char *s, size_t n) {
    if (!sb_reserve(sb, n)) return 0;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return 1;
}

static int sb_append_str(StrBuf *sb, const char *s) {
    return sb_append_mem(sb, s, strlen(s));
}

static int sb_append_int(StrBuf *sb, int v) {
    char tmp[16];
    int n = snprintf(tmp, sizeof(tmp), "%d", v);
    if (n <= 0) return 0;
    return sb_append_mem(sb, tmp, (size_t)n);
}

static int sb_append_utf8(StrBuf *sb, unsigned int cp) {
    char u[4];
    int n = 0;
    if (cp < 0x80u) {
        u[n++] = (char)cp;
    } else if (cp < 0x800u) {
        u[n++] = (char)(0xC0u | (cp >> 6));
        u[n++] = (char)(0x80u | (cp & 0x3Fu));
    } else {
        u[n++] = (char)(0xE0u | (cp >> 12));
        u[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        u[n++] = (char)(0x80u | (cp & 0x3Fu));
    }
    return sb_append_mem(sb, u, (size_t)n);
}

static int sb_append_fg(StrBuf *sb, int r, int g, int b, int *last_fg) {
    int key = (r << 16) | (g << 8) | b;
    if (key == *last_fg) return 1;
    *last_fg = key;
    return sb_append_str(sb, "\x1b[38;2;") &&
           sb_append_int(sb, r) && sb_append_mem(sb, ";", 1) &&
           sb_append_int(sb, g) && sb_append_mem(sb, ";", 1) &&
           sb_append_int(sb, b) && sb_append_mem(sb, "m", 1);
}

static int sb_append_bg(StrBuf *sb, int r, int g, int b, int *last_bg) {
    int key = (r << 16) | (g << 8) | b;
    if (key == *last_bg) return 1;
    *last_bg = key;
    return sb_append_str(sb, "\x1b[48;2;") &&
           sb_append_int(sb, r) && sb_append_mem(sb, ";", 1) &&
           sb_append_int(sb, g) && sb_append_mem(sb, ";", 1) &&
           sb_append_int(sb, b) && sb_append_mem(sb, "m", 1);
}

typedef enum {
    TERM_STYLE_BLOCKS = 0,
    TERM_STYLE_BRAILLE = 1,
    TERM_STYLE_ASCII = 2,
    TERM_STYLE_SHADES = 3,
    TERM_STYLE_MATRIX = 4,
    TERM_STYLE_EDGE = 5,
    TERM_STYLE_COUNT = 6
} TermStyle;

static const char *term_style_name(TermStyle st) {
    switch (st) {
    case TERM_STYLE_BLOCKS:  return "blocks";
    case TERM_STYLE_BRAILLE: return "braille";
    case TERM_STYLE_ASCII:   return "ascii";
    case TERM_STYLE_SHADES:  return "shades";
    case TERM_STYLE_MATRIX:  return "matrix";
    case TERM_STYLE_EDGE:    return "edge";
    default:                 return "blocks";
    }
}

static int parse_term_style(const char *s, TermStyle *out) {
    if (!s || !out) return 0;
    if (strcmp(s, "blocks") == 0 || strcmp(s, "block") == 0 || strcmp(s, "half") == 0)
        { *out = TERM_STYLE_BLOCKS; return 1; }
    if (strcmp(s, "braille") == 0 || strcmp(s, "dots") == 0)
        { *out = TERM_STYLE_BRAILLE; return 1; }
    if (strcmp(s, "ascii") == 0 || strcmp(s, "text") == 0)
        { *out = TERM_STYLE_ASCII; return 1; }
    if (strcmp(s, "shades") == 0 || strcmp(s, "shade") == 0 || strcmp(s, "bbs") == 0)
        { *out = TERM_STYLE_SHADES; return 1; }
    if (strcmp(s, "matrix") == 0 || strcmp(s, "rain") == 0)
        { *out = TERM_STYLE_MATRIX; return 1; }
    if (strcmp(s, "edge") == 0 || strcmp(s, "edges") == 0 || strcmp(s, "neon") == 0 || strcmp(s, "wire") == 0)
        { *out = TERM_STYLE_EDGE; return 1; }
    return 0;
}

static int rgb_luma(const unsigned char rgb[3]) {
    return (rgb[0] * 77 + rgb[1] * 150 + rgb[2] * 29) >> 8;
}

static unsigned int px_hash(unsigned int x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static int read_key_nonblock(void) {
#ifdef _WIN32
    if (!_kbhit()) return 0;
    int ch = _getch();
    if (ch == 0 || ch == 224) {
        if (_kbhit()) (void)_getch();
        return 0;
    }
    return ch;
#else
    fd_set fds;
    struct timeval tv;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0) {
        unsigned char c = 0;
        if (read(STDIN_FILENO, &c, 1) == 1) return (int)c;
    }
    return 0;
#endif
}

typedef struct {
    TermStyle style;
    int scanlines;
    int mono;
    int show_info;
    int paused;
    double speed;
    int tick;
    int preset_idx;    /* -1 = full color/custom, 0..N-1 = built-in preset */
    int using_custom;  /* 1 = started with --palette */
    int dither;
    PixelerDither dither_mode;
    PixelerFx fx;
    const char *record_out;
    char toast[128];
    int toast_ticks;
    const char *label;
    const char *pal_label;
} PlayState;

static int is_stdout_tty(void) {
#ifdef _WIN32
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

static int get_term_size(int *cols, int *rows) {
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (h != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(h, &info)) {
        *cols = info.srWindow.Right - info.srWindow.Left + 1;
        *rows = info.srWindow.Bottom - info.srWindow.Top + 1;
        return (*cols > 0 && *rows > 0);
    }
    return 0;
#else
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        *cols = ws.ws_col;
        *rows = ws.ws_row;
        return 1;
    }
    return 0;
#endif
}

static void sample_pixel_rgb(const Image *im, int x, int y,
                             const unsigned char bg[3], int *has_px,
                             unsigned char out[3]) {
    if (y >= im->h || x >= im->w) {
        *has_px = 0;
        out[0] = bg[0]; out[1] = bg[1]; out[2] = bg[2];
        return;
    }
    const unsigned char *p = im->px + ((size_t)y * im->w + x) * im->n;
    *has_px = 1;
    if (im->n == 4) {
        unsigned int a = p[3];
        if (a == 0) {
            *has_px = 0;
            out[0] = bg[0]; out[1] = bg[1]; out[2] = bg[2];
        } else if (a == 255) {
            out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
        } else {
            unsigned int inv = 255u - a;
            out[0] = (unsigned char)((p[0] * a + bg[0] * inv + 127u) / 255u);
            out[1] = (unsigned char)((p[1] * a + bg[1] * inv + 127u) / 255u);
            out[2] = (unsigned char)((p[2] * a + bg[2] * inv + 127u) / 255u);
        }
    } else if (im->n >= 3) {
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
    } else {
        out[0] = out[1] = out[2] = p[0];
    }
}

static int render_blocks(const Image *im, StrBuf *sb, const PlayState *ps) {
    static const unsigned char default_bg[3] = {0, 0, 0};
    for (int y = 0; y < im->h; y += 2) {
        int last_fg = -1, last_bg = -1;
        for (int x = 0; x < im->w; x++) {
            int has_top = 0, has_bot = 0;
            unsigned char top[3], bot[3];
            sample_pixel_rgb(im, x, y, default_bg, &has_top, top);
            sample_pixel_rgb(im, x, y + 1, default_bg, &has_bot, bot);

            if (ps->mono) {
                if (has_top) { int l = rgb_luma(top); top[0] = top[1] = top[2] = (unsigned char)l; }
                if (has_bot) { int l = rgb_luma(bot); bot[0] = bot[1] = bot[2] = (unsigned char)l; }
            }
            if (ps->scanlines && has_bot) {
                bot[0] = (unsigned char)((bot[0] * 60) / 100);
                bot[1] = (unsigned char)((bot[1] * 60) / 100);
                bot[2] = (unsigned char)((bot[2] * 60) / 100);
            }

            if (!has_top && !has_bot) {
                if (last_bg != -2) {
                    if (!sb_append_str(sb, "\x1b[49m")) return 0;
                    last_bg = -2;
                }
                if (!sb_append_mem(sb, " ", 1)) return 0;
                continue;
            }
            if (has_top) {
                if (!sb_append_fg(sb, top[0], top[1], top[2], &last_fg)) return 0;
            } else if (last_fg != -2) {
                if (!sb_append_str(sb, "\x1b[39m")) return 0;
                last_fg = -2;
            }
            if (has_bot) {
                if (!sb_append_bg(sb, bot[0], bot[1], bot[2], &last_bg)) return 0;
            } else if (last_bg != -2) {
                if (!sb_append_str(sb, "\x1b[49m")) return 0;
                last_bg = -2;
            }
            if (!sb_append_mem(sb, "\xE2\x96\x80", 3)) return 0;
        }
        if (!sb_append_str(sb, "\x1b[0m\x1b[K\n")) return 0;
    }
    return 1;
}

static int render_braille(const Image *im, StrBuf *sb, const PlayState *ps) {
    static const unsigned char default_bg[3] = {0, 0, 0};
    static const int dbit[4][2] = {
        {0x01, 0x08},
        {0x02, 0x10},
        {0x04, 0x20},
        {0x40, 0x80}
    };
    /* Compute frame mean luminance for crisp adaptive dot thresholding. */
    unsigned long long lsum = 0, lcnt = 0;
    int lmin = 255, lmax = 0;
    for (int y = 0; y < im->h; y += 2) {
        for (int x = 0; x < im->w; x += 2) {
            int hp = 0;
            unsigned char rgb[3];
            sample_pixel_rgb(im, x, y, default_bg, &hp, rgb);
            if (!hp) continue;
            int l = rgb_luma(rgb);
            lsum += (unsigned long long)l;
            lcnt++;
            if (l < lmin) lmin = l;
            if (l > lmax) lmax = l;
        }
    }
    int thr = lcnt ? (int)(lsum / lcnt) : 128;
    if (lmax - lmin < 24) thr = lmin + 12;

    for (int y = 0; y < im->h; y += 4) {
        int last_fg = -1;
        int dim_row = ps->scanlines && (((y / 4) & 1) != 0);
        for (int x = 0; x < im->w; x += 2) {
            unsigned int mask = 0;
            int rsum = 0, gsum = 0, bsum = 0, on_cnt = 0;
            for (int dy = 0; dy < 4; dy++) {
                for (int dx = 0; dx < 2; dx++) {
                    int hp = 0;
                    unsigned char rgb[3];
                    sample_pixel_rgb(im, x + dx, y + dy, default_bg, &hp, rgb);
                    if (!hp) continue;
                    int l = rgb_luma(rgb);
                    if (l >= thr) {
                        mask |= (unsigned int)dbit[dy][dx];
                        rsum += rgb[0];
                        gsum += rgb[1];
                        bsum += rgb[2];
                        on_cnt++;
                    }
                }
            }
            if (mask == 0 || on_cnt == 0) {
                if (!sb_append_mem(sb, " ", 1)) return 0;
                continue;
            }
            int r = rsum / on_cnt, g = gsum / on_cnt, b = bsum / on_cnt;
            if (ps->mono) {
                r = 215; g = 235; b = 255;
            }
            if (dim_row) { r = (r * 70) / 100; g = (g * 70) / 100; b = (b * 70) / 100; }
            if (!sb_append_fg(sb, r, g, b, &last_fg)) return 0;
            if (!sb_append_utf8(sb, 0x2800u + mask)) return 0;
        }
        if (!sb_append_str(sb, "\x1b[0m\x1b[K\n")) return 0;
    }
    return 1;
}

static int render_ascii_or_shades(const Image *im, StrBuf *sb, const PlayState *ps, int shades) {
    static const unsigned char default_bg[3] = {0, 0, 0};
    static const char *ASCII_RAMP = " .:-=+*#%@";
    static const unsigned int SHADE_RAMP[5] = {0x0020u, 0x2591u, 0x2592u, 0x2593u, 0x2588u};
    const int n_ascii = 10;

    for (int y = 0; y < im->h; y += 2) {
        int last_fg = -1;
        int dim_row = ps->scanlines && (((y / 2) & 1) != 0);
        for (int x = 0; x < im->w; x++) {
            int ht = 0, hb = 0;
            unsigned char top[3], bot[3];
            sample_pixel_rgb(im, x, y, default_bg, &ht, top);
            sample_pixel_rgb(im, x, y + 1, default_bg, &hb, bot);
            if (!ht && !hb) {
                if (!sb_append_mem(sb, " ", 1)) return 0;
                continue;
            }
            int cnt = (ht ? 1 : 0) + (hb ? 1 : 0);
            int r = ((ht ? top[0] : 0) + (hb ? bot[0] : 0)) / cnt;
            int g = ((ht ? top[1] : 0) + (hb ? bot[1] : 0)) / cnt;
            int b = ((ht ? top[2] : 0) + (hb ? bot[2] : 0)) / cnt;
            int lum = (r * 77 + g * 150 + b * 29) >> 8;

            if (shades) {
                int idx = (lum * 4 + 127) / 255;
                if (idx < 0) idx = 0;
                if (idx > 4) idx = 4;
                if (idx == 0) {
                    if (!sb_append_mem(sb, " ", 1)) return 0;
                    continue;
                }
                if (ps->mono) { r = g = b = 90 + idx * 40; }
                if (dim_row) { r = (r * 65) / 100; g = (g * 65) / 100; b = (b * 65) / 100; }
                if (!sb_append_fg(sb, r, g, b, &last_fg)) return 0;
                if (!sb_append_utf8(sb, SHADE_RAMP[idx])) return 0;
            } else {
                int idx = (lum * (n_ascii - 1) + 127) / 255;
                if (idx < 0) idx = 0;
                if (idx >= n_ascii) idx = n_ascii - 1;
                char ch = ASCII_RAMP[idx];
                if (ch == ' ') {
                    if (!sb_append_mem(sb, " ", 1)) return 0;
                    continue;
                }
                if (ps->mono) { r = 0; g = 110 + (lum * 145) / 255; b = 40; }
                if (dim_row) { r = (r * 65) / 100; g = (g * 65) / 100; b = (b * 65) / 100; }
                if (!sb_append_fg(sb, r, g, b, &last_fg)) return 0;
                if (!sb_append_mem(sb, &ch, 1)) return 0;
            }
        }
        if (!sb_append_str(sb, "\x1b[0m\x1b[K\n")) return 0;
    }
    return 1;
}

static int render_matrix(const Image *im, StrBuf *sb, const PlayState *ps) {
    static const unsigned char default_bg[3] = {0, 0, 0};
    static const char *GLYPHS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ$#@%&*+=<>/?";
    const unsigned int ng = (unsigned int)strlen(GLYPHS);
    int rows = (im->h + 1) / 2;
    if (rows < 1) rows = 1;

    for (int row = 0; row < rows; row++) {
        int y = row * 2;
        int last_fg = -1;
        int dim_row = ps->scanlines && ((row & 1) != 0);
        for (int x = 0; x < im->w; x++) {
            int ht = 0, hb = 0;
            unsigned char top[3], bot[3];
            sample_pixel_rgb(im, x, y, default_bg, &ht, top);
            sample_pixel_rgb(im, x, y + 1, default_bg, &hb, bot);
            if (!ht && !hb) {
                if (!sb_append_mem(sb, " ", 1)) return 0;
                continue;
            }
            int cnt = (ht ? 1 : 0) + (hb ? 1 : 0);
            int pr = ((ht ? top[0] : 0) + (hb ? bot[0] : 0)) / cnt;
            int pg = ((ht ? top[1] : 0) + (hb ? bot[1] : 0)) / cnt;
            int pb = ((ht ? top[2] : 0) + (hb ? bot[2] : 0)) / cnt;
            int lum = (pr * 77 + pg * 150 + pb * 29) >> 8;

            unsigned int ch_seed = px_hash((unsigned int)(x * 131 + row * 977 + (ps->tick / 2) * 37));
            int col_off = (int)(px_hash((unsigned int)(x * 733 + 17)) % (unsigned int)rows);
            int col_spd = 1 + (int)(px_hash((unsigned int)(x * 293 + 91)) % 2u);
            int head = (col_off + ps->tick * col_spd) % rows;
            int dist = (head - row + rows) % rows;
            int is_head = (dist == 0);
            int trail = dist < 10 ? (100 - dist * 8) : 25;

            int intensity = (lum * trail) / 100;
            if (is_head && lum > 24) intensity = intensity + 90;
            if (intensity > 255) intensity = 255;
            if (intensity < 18) {
                if (!sb_append_mem(sb, " ", 1)) return 0;
                continue;
            }

            int r, g, b;
            if (ps->mono || ps->preset_idx == -1) {
                /* Classic emerald Matrix green with bright white-green drop heads */
                if (is_head && lum > 45) {
                    r = 190; g = 255; b = 205;
                } else {
                    r = intensity / 6;
                    g = intensity;
                    b = intensity / 4;
                }
            } else {
                /* Tinted by active preset palette (Cyberpunk / Vaporwave / GBA Matrix!) */
                if (is_head && lum > 45) {
                    r = (pr + 255) / 2;
                    g = (pg + 255) / 2;
                    b = (pb + 255) / 2;
                } else {
                    r = (pr * trail) / 100;
                    g = (pg * trail) / 100;
                    b = (pb * trail) / 100;
                }
            }
            if (dim_row) { r = (r * 65) / 100; g = (g * 65) / 100; b = (b * 65) / 100; }

            char ch = GLYPHS[ch_seed % ng];
            if (!sb_append_fg(sb, r, g, b, &last_fg)) return 0;
            if (!sb_append_mem(sb, &ch, 1)) return 0;
        }
        if (!sb_append_str(sb, "\x1b[0m\x1b[K\n")) return 0;
    }
    return 1;
}

static int sample_gray_clamped(const Image *im, int x, int y) {
    static const unsigned char bg[3] = {0, 0, 0};
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= im->w) x = im->w - 1;
    if (y >= im->h) y = im->h - 1;
    int hp = 0;
    unsigned char rgb[3];
    sample_pixel_rgb(im, x, y, bg, &hp, rgb);
    return hp ? rgb_luma(rgb) : 0;
}

static int render_edge(const Image *im, StrBuf *sb, const PlayState *ps) {
    static const unsigned char default_bg[3] = {0, 0, 0};
    for (int y = 0; y < im->h; y += 2) {
        int last_fg = -1;
        int dim_row = ps->scanlines && (((y / 2) & 1) != 0);
        for (int x = 0; x < im->w; x++) {
            int p00 = sample_gray_clamped(im, x - 1, y - 1);
            int p10 = sample_gray_clamped(im, x,     y - 1);
            int p20 = sample_gray_clamped(im, x + 1, y - 1);
            int p01 = sample_gray_clamped(im, x - 1, y);
            int p21 = sample_gray_clamped(im, x + 1, y);
            int p02 = sample_gray_clamped(im, x - 1, y + 1);
            int p12 = sample_gray_clamped(im, x,     y + 1);
            int p22 = sample_gray_clamped(im, x + 1, y + 1);

            int gx = -p00 + p20 - 2 * p01 + 2 * p21 - p02 + p22;
            int gy = -p00 - 2 * p10 - p20 + p02 + 2 * p12 + p22;
            int mag = (int)sqrt((double)(gx * gx + gy * gy)) / 2;
            if (mag > 255) mag = 255;

            if (mag < 26) {
                if (!sb_append_mem(sb, " ", 1)) return 0;
                continue;
            }

            unsigned int cp;
            if (mag < 48) {
                cp = 0x00B7u; /* middle dot */
            } else {
                double ang = atan2((double)gy, (double)gx) * 57.2957795; /* deg */
                if (ang < 0) ang += 180.0;
                if (ang < 22.5 || ang >= 157.5) cp = 0x2502u;      /* │ */
                else if (ang < 67.5)            cp = '/';
                else if (ang < 112.5)           cp = 0x2500u;      /* ─ */
                else                            cp = '\\';
            }

            int r, g, b;
            if (ps->mono) {
                /* Glowing cyan wireframe */
                r = (mag * 30) / 255;
                g = (mag * 240) / 255;
                b = mag;
            } else {
                int hp = 0;
                unsigned char rgb[3];
                sample_pixel_rgb(im, x, y, default_bg, &hp, rgb);
                int boost = 140 + (mag * 115) / 255;
                r = (rgb[0] * boost) / 200;
                g = (rgb[1] * boost) / 200;
                b = (rgb[2] * boost) / 200;
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                if (r + g + b < 90) { r = (mag * 60) / 255; g = (mag * 220) / 255; b = mag; }
            }
            if (dim_row) { r = (r * 65) / 100; g = (g * 65) / 100; b = (b * 65) / 100; }
            if (!sb_append_fg(sb, r, g, b, &last_fg)) return 0;
            if (!sb_append_utf8(sb, cp)) return 0;
        }
        if (!sb_append_str(sb, "\x1b[0m\x1b[K\n")) return 0;
    }
    return 1;
}

static int render_frame_ansi(const Image *im, StrBuf *sb, int frame_idx, int frame_count,
                             const PlayState *ps, int move_home) {
    int ok = 1;
    sb->len = 0;
    if (move_home) {
        if (!sb_append_str(sb, "\x1b[H")) return 0;
    }

    switch (ps->style) {
    case TERM_STYLE_BRAILLE: ok = render_braille(im, sb, ps); break;
    case TERM_STYLE_ASCII:   ok = render_ascii_or_shades(im, sb, ps, 0); break;
    case TERM_STYLE_SHADES:  ok = render_ascii_or_shades(im, sb, ps, 1); break;
    case TERM_STYLE_MATRIX:  ok = render_matrix(im, sb, ps); break;
    case TERM_STYLE_EDGE:    ok = render_edge(im, sb, ps); break;
    default:                 ok = render_blocks(im, sb, ps); break;
    }
    if (!ok) return 0;

    if (ps->show_info) {
        char info[420];
        PixelerDither dm = ps->dither_mode;
        if (dm == PIXELER_DITHER_NONE && ps->dither) dm = PIXELER_DITHER_FLOYD;
        int n;
        if (ps->toast_ticks > 0 && ps->toast[0]) {
            n = snprintf(info, sizeof(info),
                         "\x1b[0m\x1b[38;2;216;255;42m%s\x1b[0m\x1b[K\n", ps->toast);
        } else {
            n = snprintf(
                info, sizeof(info),
                "\x1b[0m%s  %dx%d  [%s]  %s%s%s%s%s  f%d/%d  %.2gx%s  | [1-6/m] mode [p] pal [d] dith [s] crt [n] mono [r] rec [spc] [+/-] [q]\x1b[K\n",
                ps->label ? ps->label : "", im->w, im->h,
                term_style_name(ps->style),
                ps->pal_label ? ps->pal_label : "full",
                dm != PIXELER_DITHER_NONE ? "+" : "",
                dm != PIXELER_DITHER_NONE ? pixeler_dither_mode_name(dm) : "",
                ps->scanlines ? "+crt" : "",
                ps->mono ? "+mono" : "",
                frame_idx + 1, frame_count,
                ps->speed,
                ps->paused ? " PAUSED" : "");
        }
        if (n > 0 && !sb_append_mem(sb, info, (size_t)n)) return 0;
    }
    return 1;
}

static int build_display_anim(const Animation *base_anim, Animation *disp_anim,
                              const PlayState *ps, const PixelerPalette *custom_pal,
                              int levels, int force_levels) {
    pixeler_animation_free(disp_anim);
    PixelerOptions o;
    pixeler_options_default(&o);
    o.dither_mode = ps->dither_mode;
    if (o.dither_mode == PIXELER_DITHER_NONE && ps->dither)
        o.dither_mode = PIXELER_DITHER_FLOYD;
    o.fx = ps->fx;
    /* Avoid double-dimming scanlines since terminal renderer draws live scanlines. */
    o.fx.scanlines = 0;

    if (ps->preset_idx >= 0) {
        PixelerPalette tmp;
        pixeler_palette_init(&tmp);
        if (!pixeler_palette_load_preset(&tmp, ps->preset_idx)) {
            pixeler_palette_free(&tmp);
            return 0;
        }
        o.mode = PIXELER_MODE_COLORS;
        o.use_palette = 1;
        o.palette = &tmp;
        int ok = pixeler_process_animation(base_anim, disp_anim, &o);
        pixeler_palette_free(&tmp);
        return ok;
    }
    if (ps->using_custom && custom_pal && custom_pal->count > 0) {
        o.mode = PIXELER_MODE_COLORS;
        o.use_palette = 1;
        o.palette = custom_pal;
        return pixeler_process_animation(base_anim, disp_anim, &o);
    }
    if (force_levels) {
        o.mode = PIXELER_MODE_COLORS;
        o.levels = levels;
        return pixeler_process_animation(base_anim, disp_anim, &o);
    }
    if (o.fx.contrast || o.fx.glitch || o.fx.rgb_shift || o.fx.vignette || o.fx.pixel_size > 1) {
        o.mode = PIXELER_MODE_DOWNSCALE;
        o.width = base_anim->w;
        o.height = base_anim->h;
        return pixeler_process_animation(base_anim, disp_anim, &o);
    }
    return 1;
}

static int play_animation_terminal(const Animation *base_anim, const char *input_path,
                                   int max_loops, int once, PlayState *ps,
                                   const PixelerPalette *custom_pal,
                                   int levels, int force_levels) {
    StrBuf sb;
    Animation disp_anim;
    int tty = is_stdout_tty();
    const char *base = input_path;
    for (const char *p = input_path; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    ps->label = base;
    if (ps->preset_idx >= 0) {
        const PixelerPreset *pr = pixeler_preset_get(ps->preset_idx);
        ps->pal_label = pr ? pr->id : "preset";
    } else if (ps->using_custom) {
        ps->pal_label = "custom";
    } else if (force_levels) {
        ps->pal_label = "levels";
    } else {
        ps->pal_label = "full";
    }

    memset(&disp_anim, 0, sizeof(disp_anim));
    int has_fx = (ps->fx.contrast || ps->fx.glitch || ps->fx.rgb_shift ||
                  ps->fx.vignette || ps->fx.pixel_size > 1);
    int has_disp = (ps->preset_idx >= 0 || ps->using_custom || force_levels || has_fx);
    if (has_disp) {
        if (!build_display_anim(base_anim, &disp_anim, ps, custom_pal, levels, force_levels)) {
            return 1;
        }
    }

#ifdef _WIN32
    UINT old_cp = GetConsoleOutputCP();
    DWORD old_mode = 0;
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    int had_mode = 0;
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        SetConsoleOutputCP(CP_UTF8);
        if (GetConsoleMode(h_out, &old_mode)) {
            had_mode = 1;
            SetConsoleMode(h_out, old_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#else
    struct termios old_tio;
    int had_tio = 0;
    if (tty && isatty(STDIN_FILENO)) {
        if (tcgetattr(STDIN_FILENO, &old_tio) == 0) {
            struct termios raw = old_tio;
            raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            tcsetattr(STDIN_FILENO, TCSANOW, &raw);
            had_tio = 1;
        }
    }
    signal(SIGINT, sigint_handler);
#endif

    memset(&sb, 0, sizeof(sb));
    g_stop_play = 0;

    if (tty && base_anim->count > 1 && !once) {
        fputs("\x1b[2J\x1b[?25l", stdout);
        fflush(stdout);
    }

    int loops_done = 0;
    int limit = once ? 1 : (base_anim->count == 1 ? 1 : max_loops);
    int move_home = (tty && base_anim->count > 1 && !once);
    int fi = 0;

    while (!g_stop_play) {
        const Animation *cur = has_disp ? &disp_anim : base_anim;
        if (!render_frame_ansi(&cur->frames[fi], &sb, fi, cur->count, ps, move_home)) {
            break;
        }
        fwrite(sb.data, 1, sb.len, stdout);
        fflush(stdout);
        if (once || base_anim->count == 1) break;

        int delay = (base_anim->delays && base_anim->delays[fi] > 0) ? base_anim->delays[fi] : 100;
        delay = (int)((double)delay / (ps->speed > 0.05 ? ps->speed : 1.0));
        if (delay < 16) delay = 16;
        if (delay > 2000) delay = 2000;

        int waited = 0;
        int need_redraw = 0;
        while ((ps->paused || waited < delay) && !g_stop_play && !need_redraw) {
            if (tty) {
                int k = read_key_nonblock();
                if (k == 'q' || k == 'Q' || k == 27) { g_stop_play = 1; break; }
                else if (k == 'm' || k == 'M' || k == '\t') {
                    ps->style = (TermStyle)(((int)ps->style + 1) % TERM_STYLE_COUNT);
                    fputs("\x1b[2J", stdout);
                    need_redraw = 1;
                } else if (k >= '1' && k <= '6') {
                    ps->style = (TermStyle)(k - '1');
                    fputs("\x1b[2J", stdout);
                    need_redraw = 1;
                } else if (k == 's' || k == 'S') {
                    ps->scanlines = !ps->scanlines;
                    need_redraw = 1;
                } else if (k == 'n' || k == 'N') {
                    ps->mono = !ps->mono;
                    need_redraw = 1;
                } else if (k == 'i' || k == 'I') {
                    ps->show_info = !ps->show_info;
                    fputs("\x1b[2J", stdout);
                    need_redraw = 1;
                } else if (k == ' ') {
                    ps->paused = !ps->paused;
                    need_redraw = 1;
                } else if (k == '+' || k == '=') {
                    ps->speed *= 1.25;
                    if (ps->speed > 4.0) ps->speed = 4.0;
                    need_redraw = 1;
                } else if (k == '-' || k == '_') {
                    ps->speed /= 1.25;
                    if (ps->speed < 0.25) ps->speed = 0.25;
                    need_redraw = 1;
                } else if (k == 'p' || k == 'P') {
                    int npre = pixeler_preset_count();
                    ps->using_custom = 0;
                    force_levels = 0;
                    ps->preset_idx++;
                    if (ps->preset_idx >= npre) ps->preset_idx = -1;
                    if (ps->preset_idx >= 0) {
                        const PixelerPreset *pr = pixeler_preset_get(ps->preset_idx);
                        ps->pal_label = pr ? pr->id : "preset";
                        has_disp = build_display_anim(base_anim, &disp_anim, ps, custom_pal, levels, force_levels);
                    } else {
                        ps->pal_label = "full";
                        pixeler_animation_free(&disp_anim);
                        has_disp = 0;
                    }
                    need_redraw = 1;
                } else if (k == 'd' || k == 'D') {
                    ps->dither_mode = (PixelerDither)(((int)ps->dither_mode + 1) % 6);
                    ps->dither = (ps->dither_mode == PIXELER_DITHER_FLOYD);
                    if (ps->preset_idx >= 0 || ps->using_custom || has_fx) {
                        has_disp = build_display_anim(base_anim, &disp_anim, ps, custom_pal, levels, force_levels);
                    }
                    need_redraw = 1;
                } else if (k == 'r' || k == 'R') {
                    const char *rec_path = (ps->record_out && ps->record_out[0])
                                           ? ps->record_out : "output\\recorded.gif";
                    Animation rec_anim;
                    PixelerOptions ro;
                    PixelerPalette rpal;
                    pixeler_options_default(&ro);
                    pixeler_palette_init(&rpal);
                    memset(&rec_anim, 0, sizeof(rec_anim));
                    ro.mode = (ps->preset_idx >= 0 || ps->using_custom) ? PIXELER_MODE_COLORS : PIXELER_MODE_DOWNSCALE;
                    ro.width = base_anim->w;
                    ro.height = base_anim->h;
                    ro.dither_mode = ps->dither_mode;
                    ro.fx = ps->fx;
                    if (ps->scanlines && ro.fx.scanlines <= 0) ro.fx.scanlines = 65;
                    const PixelerPalette *save_pal = NULL;
                    if (ps->preset_idx >= 0 && pixeler_palette_load_preset(&rpal, ps->preset_idx)) {
                        ro.use_palette = 1;
                        ro.palette = &rpal;
                        save_pal = &rpal;
                    } else if (ps->using_custom && custom_pal && custom_pal->count > 0) {
                        ro.use_palette = 1;
                        ro.palette = custom_pal;
                        save_pal = custom_pal;
                    }
                    int ok_rec = pixeler_process_animation(base_anim, &rec_anim, &ro) &&
                                 pixeler_save_animation_ex(rec_path, &rec_anim, 6, save_pal, 90);
                    snprintf(ps->toast, sizeof(ps->toast),
                             ok_rec ? "Saved GIF: %s" : "Failed to save GIF: %s", rec_path);
                    ps->toast_ticks = 22;
                    pixeler_animation_free(&rec_anim);
                    pixeler_palette_free(&rpal);
                    need_redraw = 1;
                }
            }
            if (need_redraw || g_stop_play) break;
            int step = 20;
            if (!ps->paused && delay - waited < step) step = delay - waited;
            if (step < 1) step = 1;
            px_sleep_ms(step);
            if (!ps->paused) waited += step;
        }

        if (!need_redraw && !ps->paused && !g_stop_play) {
            if (ps->toast_ticks > 0) ps->toast_ticks--;
            ps->tick++;
            fi++;
            if (fi >= base_anim->count) {
                fi = 0;
                loops_done++;
                if (limit > 0 && loops_done >= limit) break;
            }
        }
    }

    if (tty && base_anim->count > 1 && !once) {
        fputs("\x1b[0m\x1b[?25h", stdout);
        fflush(stdout);
    } else {
        fputs("\x1b[0m", stdout);
        fflush(stdout);
    }

    free(sb.data);
    pixeler_animation_free(&disp_anim);
#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, FALSE);
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        if (had_mode) SetConsoleMode(h_out, old_mode);
        SetConsoleOutputCP(old_cp);
    }
#else
    if (had_tio) tcsetattr(STDIN_FILENO, TCSANOW, &old_tio);
#endif
    return 0;
}

/* ------------------------------------------------------------------ */
/* video & webcam input via ffmpeg pipe                               */
/* ------------------------------------------------------------------ */

static int has_ext_ci(const char *path, const char *ext) {
    if (!path) return 0;
    const char *base = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    const char *dot = strrchr(base, '.');
    if (!dot) return 0;
    size_t i = 0;
    while (dot[i] && ext[i]) {
        char a = dot[i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
        i++;
    }
    return dot[i] == ext[i];
}

static int is_video_path(const char *path) {
    return has_ext_ci(path, ".mp4") || has_ext_ci(path, ".mov") ||
           has_ext_ci(path, ".mkv") || has_ext_ci(path, ".webm") ||
           has_ext_ci(path, ".avi") || has_ext_ci(path, ".m4v");
}

static int probe_video_size(const char *path, int *w, int *h) {
    char cmd[1400];
    snprintf(cmd, sizeof(cmd),
             "ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0:s=x \"%s\"",
             path);
#ifdef _WIN32
    FILE *fp = _popen(cmd, "r");
#else
    FILE *fp = popen(cmd, "r");
#endif
    if (!fp) return 0;
    char line[128] = "";
    int ok = 0;
    if (fgets(line, sizeof(line), fp)) {
        int tw = 0, th = 0;
        if (sscanf(line, "%dx%d", &tw, &th) == 2 && tw > 0 && th > 0) {
            *w = tw; *h = th; ok = 1;
        }
    }
#ifdef _WIN32
    _pclose(fp);
#else
    pclose(fp);
#endif
    return ok;
}

static int load_video_via_ffmpeg(const char *path, Animation *anim, int target_w, int target_h,
                                 int fps, int max_frames) {
    if (fps < 1) fps = 12;
    if (fps > 60) fps = 60;
    if (max_frames < 1) max_frames = 120;
    if (target_w < 1 || target_h < 1) {
        int sw = 320, sh = 180;
        if (!probe_video_size(path, &sw, &sh)) { sw = 320; sh = 180; }
        target_w = 160;
        target_h = (int)llround((double)sh * target_w / sw);
        if (target_h < 2) target_h = 2;
    }
    /* Ensure even dimensions */
    if (target_w & 1) target_w++;
    if (target_h & 1) target_h++;

    char cmd[1600];
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -i \"%s\" -vf \"fps=%d,scale=%d:%d:flags=area\" -frames:v %d -f rawvideo -pix_fmt rgb24 -",
             path, fps, target_w, target_h, max_frames);
#ifdef _WIN32
    FILE *fp = _popen(cmd, "rb");
#else
    FILE *fp = popen(cmd, "rb");
#endif
    if (!fp) return 0;

    memset(anim, 0, sizeof(*anim));
    size_t fbytes = (size_t)target_w * target_h * 3;
    int cap = 16, count = 0;
    Image *frames = (Image *)calloc((size_t)cap, sizeof(Image));
    int *delays = (int *)malloc((size_t)cap * sizeof(int));
    if (!frames || !delays) {
        free(frames); free(delays);
#ifdef _WIN32
        _pclose(fp);
#else
        pclose(fp);
#endif
        return 0;
    }

    int delay_ms = (int)llround(1000.0 / fps);
    while (count < max_frames) {
        unsigned char *buf = (unsigned char *)malloc(fbytes);
        if (!buf) break;
        size_t got = fread(buf, 1, fbytes, fp);
        if (got < fbytes) { free(buf); break; }
        if (count >= cap) {
            int ncap = cap * 2;
            Image *nf = (Image *)realloc(frames, (size_t)ncap * sizeof(Image));
            int *nd = (int *)realloc(delays, (size_t)ncap * sizeof(int));
            if (!nf || !nd) { free(buf); break; }
            frames = nf; delays = nd; cap = ncap;
        }
        frames[count].w = target_w;
        frames[count].h = target_h;
        frames[count].n = 3;
        frames[count].px = buf;
        delays[count] = delay_ms;
        count++;
    }
#ifdef _WIN32
    _pclose(fp);
#else
    pclose(fp);
#endif
    if (count <= 0) {
        free(frames); free(delays);
        return 0;
    }
    anim->frames = frames;
    anim->delays = delays;
    anim->count = count;
    anim->w = target_w;
    anim->h = target_h;
    anim->loop = 0;
    return 1;
}

static int detect_windows_webcam(char *out_name, size_t cap) {
#ifdef _WIN32
    FILE *fp = _popen("ffmpeg -hide_banner -list_devices true -f dshow -i dummy 2>&1", "r");
    if (!fp) return 0;
    char line[512];
    int found = 0;
    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, "(video)") != NULL) {
            char *q1 = strchr(line, '"');
            if (q1) {
                char *q2 = strchr(q1 + 1, '"');
                if (q2 && q2 > q1 + 1) {
                    size_t len = (size_t)(q2 - (q1 + 1));
                    if (len >= cap) len = cap - 1;
                    memcpy(out_name, q1 + 1, len);
                    out_name[len] = '\0';
                    found = 1;
                    break;
                }
            }
        }
    }
    _pclose(fp);
    return found;
#else
    (void)out_name; (void)cap;
    return 0;
#endif
}

static int run_webcam_terminal(const char *device_arg, int w, int h, int fps,
                               PlayState *ps, const PixelerPalette *custom_pal,
                               int max_seconds) {
    char dev[256] = "";
    if (device_arg && device_arg[0]) {
        strncpy(dev, device_arg, sizeof(dev) - 1);
    } else if (!detect_windows_webcam(dev, sizeof(dev))) {
        fprintf(stderr, "error: no DirectShow webcam found. Try --device \"Your Camera Name\".\n");
        return 1;
    }
    if (w < 16) w = 120;
    if (h < 16) h = 68;
    if (w & 1) w++;
    if (h & 1) h++;
    if (fps < 1) fps = 15;

    char cmd[1024];
#ifdef _WIN32
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -f dshow -i video=\"%s\" -vf \"fps=%d,scale=%d:%d:flags=area,hflip\" -f rawvideo -pix_fmt rgb24 -",
             dev, fps, w, h);
    FILE *fp = _popen(cmd, "rb");
#else
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -i \"%s\" -vf \"fps=%d,scale=%d:%d:flags=area,hflip\" -f rawvideo -pix_fmt rgb24 -",
             dev, fps, w, h);
    FILE *fp = popen(cmd, "rb");
#endif
    if (!fp) {
        fprintf(stderr, "error: could not open ffmpeg webcam stream for '%s'\n", dev);
        return 1;
    }

    int tty = is_stdout_tty();
#ifdef _WIN32
    UINT old_cp = GetConsoleOutputCP();
    DWORD old_mode = 0;
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    int had_mode = 0;
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        SetConsoleOutputCP(CP_UTF8);
        if (GetConsoleMode(h_out, &old_mode)) {
            had_mode = 1;
            SetConsoleMode(h_out, old_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
    DWORD start_ms = GetTickCount();
#else
    signal(SIGINT, sigint_handler);
#endif
    if (tty) fputs("\x1b[2J\x1b[?25l", stdout);

    size_t fbytes = (size_t)w * h * 3;
    unsigned char *raw = (unsigned char *)malloc(fbytes);
    StrBuf sb;
    memset(&sb, 0, sizeof(sb));
    ps->label = dev;
    ps->pal_label = (ps->preset_idx >= 0) ? pixeler_preset_get(ps->preset_idx)->id
                                          : (ps->using_custom ? "custom" : "full");
    PixelerPalette active_pal;
    pixeler_palette_init(&active_pal);
    if (ps->preset_idx >= 0) pixeler_palette_load_preset(&active_pal, ps->preset_idx);
    else if (ps->using_custom && custom_pal) pixeler_palette_copy(&active_pal, custom_pal);

    g_stop_play = 0;
    int frame_no = 0;
    while (!g_stop_play && raw) {
        if (fread(raw, 1, fbytes, fp) < fbytes) break;
        Image im;
        im.w = w; im.h = h; im.n = 3; im.px = raw;
        if (ps->fx.contrast) {
            /* reuse apply_fx by setting contrast through process or inline */
        }
        if (active_pal.count > 0 && (ps->preset_idx >= 0 || ps->using_custom)) {
            PixelerDither dm = ps->dither_mode;
            if (dm == PIXELER_DITHER_NONE && ps->dither) dm = PIXELER_DITHER_FLOYD;
            pixeler_quantize_palette_mode_inplace(&im, &active_pal, dm, ps->fx.duotone_lum);
        }
        PixelerFx fx_no_scan = ps->fx;
        fx_no_scan.scanlines = 0;
        pixeler_apply_fx_inplace(&im, &fx_no_scan, frame_no);

        if (!render_frame_ansi(&im, &sb, frame_no, 1, ps, tty)) break;
        fwrite(sb.data, 1, sb.len, stdout);
        fflush(stdout);
        ps->tick++;
        frame_no++;

        if (tty) {
            int k = read_key_nonblock();
            if (k == 'q' || k == 'Q' || k == 27) break;
            else if (k == 'm' || k == 'M' || k == '\t') { ps->style = (TermStyle)(((int)ps->style + 1) % TERM_STYLE_COUNT); fputs("\x1b[2J", stdout); }
            else if (k >= '1' && k <= '6') { ps->style = (TermStyle)(k - '1'); fputs("\x1b[2J", stdout); }
            else if (k == 's' || k == 'S') ps->scanlines = !ps->scanlines;
            else if (k == 'n' || k == 'N') ps->mono = !ps->mono;
            else if (k == 'd' || k == 'D') ps->dither_mode = (PixelerDither)(((int)ps->dither_mode + 1) % 6);
            else if (k == 'p' || k == 'P') {
                ps->using_custom = 0;
                ps->preset_idx++;
                if (ps->preset_idx >= pixeler_preset_count()) ps->preset_idx = -1;
                pixeler_palette_clear(&active_pal);
                if (ps->preset_idx >= 0) {
                    pixeler_palette_load_preset(&active_pal, ps->preset_idx);
                    ps->pal_label = pixeler_preset_get(ps->preset_idx)->id;
                } else {
                    ps->pal_label = "full";
                }
            }
        }
#ifdef _WIN32
        if (max_seconds > 0 && (int)((GetTickCount() - start_ms) / 1000) >= max_seconds) break;
#else
        (void)max_seconds;
#endif
    }

    if (tty) fputs("\x1b[0m\x1b[?25h", stdout);
    fflush(stdout);
    free(raw);
    free(sb.data);
    pixeler_palette_free(&active_pal);
#ifdef _WIN32
    _pclose(fp);
    SetConsoleCtrlHandler(console_ctrl_handler, FALSE);
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        if (had_mode) SetConsoleMode(h_out, old_mode);
        SetConsoleOutputCP(old_cp);
    }
#else
    pclose(fp);
#endif
    return 0;
}

/* ------------------------------------------------------------------ */
/* live click-through Windows display filter overlay                  */
/* ------------------------------------------------------------------ */

#ifdef _WIN32
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static int run_screen_overlay(int preset_idx, const PixelerPalette *custom_pal,
                              int using_custom, PixelerDither dither_mode,
                              PixelerFx fx, int alpha, int max_seconds) {
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (sw <= 0 || sh <= 0) return 1;
    if (alpha < 20) alpha = 20;
    if (alpha > 255) alpha = 255;
    if (fx.pixel_size < 1) fx.pixel_size = 3;
    if (fx.pixel_size > 12) fx.pixel_size = 12;

    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "PixelerLiveOverlay";
    RegisterClassExA(&wc);

    DWORD ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    HWND hwnd = CreateWindowExA(ex_style, wc.lpszClassName, "Pixeler Live Filter",
                                WS_POPUP, 0, 0, sw, sh, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        fprintf(stderr, "error: could not create overlay window.\n");
        return 1;
    }
    SetLayeredWindowAttributes(hwnd, 0, (BYTE)alpha, LWA_ALPHA);
    /* Exclude overlay from screen capture so BitBlt never creates a feedback loop! */
    SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);

    /* Register global hotkeys so user can tweak filter live from any app. */
    RegisterHotKey(hwnd, 1, MOD_CONTROL | MOD_ALT, 'Q');
    RegisterHotKey(hwnd, 2, MOD_CONTROL | MOD_ALT, VK_ESCAPE);
    RegisterHotKey(hwnd, 3, MOD_CONTROL | MOD_ALT, 'P');
    RegisterHotKey(hwnd, 4, MOD_CONTROL | MOD_ALT, 'D');
    RegisterHotKey(hwnd, 5, MOD_CONTROL | MOD_ALT, 'S');
    RegisterHotKey(hwnd, 6, MOD_CONTROL | MOD_ALT, 'G');
    RegisterHotKey(hwnd, 7, MOD_CONTROL | MOD_ALT, VK_UP);
    RegisterHotKey(hwnd, 8, MOD_CONTROL | MOD_ALT, VK_DOWN);

    printf("Pixeler Live Display Filter active (%dx%d, pixel=%dx, alpha=%d).\n",
           sw, sh, fx.pixel_size, alpha);
    printf("Hotkeys: Ctrl+Alt+P palette | Ctrl+Alt+D dither | Ctrl+Alt+S CRT | Ctrl+Alt+G glitch | Ctrl+Alt+Up/Down pixel size | Ctrl+Alt+Q quit\n");
    fflush(stdout);

    PixelerPalette active_pal;
    pixeler_palette_init(&active_pal);
    if (preset_idx >= 0) pixeler_palette_load_preset(&active_pal, preset_idx);
    else if (using_custom && custom_pal) pixeler_palette_copy(&active_pal, custom_pal);

    HDC scr_dc = GetDC(NULL);
    HDC cap_dc = CreateCompatibleDC(scr_dc);
    HDC win_dc = GetDC(hwnd);
    HBITMAP cap_bmp = NULL;
    unsigned char *cap_bits = NULL;
    int cw = 0, ch = 0;
    unsigned char *rgb_buf = NULL;
    int frame_no = 0;
    int running = 1;
    DWORD start_ms = GetTickCount();

    while (running) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_HOTKEY) {
                if (m.wParam == 1 || m.wParam == 2) running = 0;
                else if (m.wParam == 3) {
                    using_custom = 0;
                    preset_idx++;
                    if (preset_idx >= pixeler_preset_count()) preset_idx = -1;
                    pixeler_palette_clear(&active_pal);
                    if (preset_idx >= 0) pixeler_palette_load_preset(&active_pal, preset_idx);
                } else if (m.wParam == 4) {
                    dither_mode = (PixelerDither)(((int)dither_mode + 1) % 6);
                } else if (m.wParam == 5) {
                    fx.scanlines = fx.scanlines > 0 ? 0 : 65;
                } else if (m.wParam == 6) {
                    if (fx.glitch > 0) { fx.glitch = 0; fx.rgb_shift = 0; }
                    else { fx.glitch = 55; fx.rgb_shift = 2; }
                } else if (m.wParam == 7 && fx.pixel_size < 10) fx.pixel_size++;
                else if (m.wParam == 8 && fx.pixel_size > 1) fx.pixel_size--;
            } else if (m.message == WM_QUIT) {
                running = 0;
            }
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        if (!running) break;

        int nw = sw / fx.pixel_size;
        int nh = sh / fx.pixel_size;
        if (nw < 16) nw = 16;
        if (nh < 16) nh = 16;
        if (nw != cw || nh != ch) {
            cw = nw; ch = nh;
            if (cap_bmp) DeleteObject(cap_bmp);
            BITMAPINFO bi;
            memset(&bi, 0, sizeof(bi));
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = cw;
            bi.bmiHeader.biHeight = -ch;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            cap_bmp = CreateDIBSection(cap_dc, &bi, DIB_RGB_COLORS, (void **)&cap_bits, NULL, 0);
            if (!cap_bmp || !cap_bits) break;
            SelectObject(cap_dc, cap_bmp);
            free(rgb_buf);
            rgb_buf = (unsigned char *)malloc((size_t)cw * ch * 3);
            if (!rgb_buf) break;
        }

        SetStretchBltMode(cap_dc, COLORONCOLOR);
        StretchBlt(cap_dc, 0, 0, cw, ch, scr_dc, 0, 0, sw, sh, SRCCOPY);
        GdiFlush();

        size_t np = (size_t)cw * ch;
        for (size_t i = 0; i < np; i++) {
            rgb_buf[i * 3 + 0] = cap_bits[i * 4 + 2];
            rgb_buf[i * 3 + 1] = cap_bits[i * 4 + 1];
            rgb_buf[i * 3 + 2] = cap_bits[i * 4 + 0];
        }

        Image im;
        im.w = cw; im.h = ch; im.n = 3; im.px = rgb_buf;
        if (fx.contrast != 0) {
            PixelerOptions co; pixeler_options_default(&co);
            co.mode = PIXELER_MODE_COLORS; co.fx.contrast = fx.contrast;
            /* quick inline contrast via LUT */
            double c = (double)fx.contrast * 2.55;
            double f = (259.0 * (c + 255.0)) / (255.0 * (259.0 - c));
            unsigned char lut[256];
            for (int v = 0; v < 256; v++) {
                int q = (int)llround(f * (v - 128) + 128);
                if (q < 0) q = 0;
                if (q > 255) q = 255;
                lut[v] = (unsigned char)q;
            }
            for (size_t i = 0; i < np * 3; i++) rgb_buf[i] = lut[rgb_buf[i]];
        }
        if (active_pal.count > 0) {
            pixeler_quantize_palette_mode_inplace(&im, &active_pal, dither_mode, fx.duotone_lum);
        }
        PixelerFx fx_step = fx;
        fx_step.pixel_size = 1; /* already downscaled */
        pixeler_apply_fx_inplace(&im, &fx_step, frame_no);

        for (size_t i = 0; i < np; i++) {
            cap_bits[i * 4 + 2] = rgb_buf[i * 3 + 0];
            cap_bits[i * 4 + 1] = rgb_buf[i * 3 + 1];
            cap_bits[i * 4 + 0] = rgb_buf[i * 3 + 2];
            cap_bits[i * 4 + 3] = 255;
        }
        SetStretchBltMode(win_dc, COLORONCOLOR);
        StretchBlt(win_dc, 0, 0, sw, sh, cap_dc, 0, 0, cw, ch, SRCCOPY);
        frame_no++;

        if (max_seconds > 0 && (int)((GetTickCount() - start_ms) / 1000) >= max_seconds) break;
        Sleep(25);
    }

    for (int id = 1; id <= 8; id++) UnregisterHotKey(hwnd, id);
    free(rgb_buf);
    if (cap_bmp) DeleteObject(cap_bmp);
    DeleteDC(cap_dc);
    ReleaseDC(hwnd, win_dc);
    ReleaseDC(NULL, scr_dc);
    DestroyWindow(hwnd);
    pixeler_palette_free(&active_pal);
    return 0;
}
#endif

/* ------------------------------------------------------------------ */
/* peer-to-peer retro terminal video call (UDP)                       */
/* ------------------------------------------------------------------ */

#define CALL_MAX_PAYLOAD 1100
#define CALL_HDR_SIZE 16
#define CALL_MAX_CHUNKS 64

static void write_u32_be(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)((v >> 24) & 0xFF);
    p[1] = (unsigned char)((v >> 16) & 0xFF);
    p[2] = (unsigned char)((v >> 8) & 0xFF);
    p[3] = (unsigned char)(v & 0xFF);
}

static unsigned int read_u32_be(const unsigned char *p) {
    return ((unsigned int)p[0] << 24) |
           ((unsigned int)p[1] << 16) |
           ((unsigned int)p[2] << 8) |
           (unsigned int)p[3];
}

static void write_u16_be(unsigned char *p, unsigned short v) {
    p[0] = (unsigned char)((v >> 8) & 0xFF);
    p[1] = (unsigned char)(v & 0xFF);
}

static unsigned short read_u16_be(const unsigned char *p) {
    return (unsigned short)(((unsigned int)p[0] << 8) | (unsigned int)p[1]);
}

static int parse_host_port(const char *s, char *host, size_t hcap, int *port) {
    if (!s || !s[0] || !port) return 0;
    const char *colon = strrchr(s, ':');
    if (!colon || colon == s || !colon[1]) return 0;
    size_t hlen = (size_t)(colon - s);
    if (hlen >= hcap) hlen = hcap - 1;
    memcpy(host, s, hlen);
    host[hlen] = '\0';
    int p = atoi(colon + 1);
    if (p < 1 || p > 65535) return 0;
    *port = p;
    return 1;
}

static unsigned long long px_now_ms(void) {
#ifdef _WIN32
    return (unsigned long long)GetTickCount();
#else
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (unsigned long long)tv.tv_sec * 1000ULL + (unsigned long long)(tv.tv_usec / 1000);
#endif
}

static void call_send_frame(int sock, const struct sockaddr_in *peer, unsigned int frame_id,
                            int w, int h, const unsigned char *rgb) {
    size_t total = (size_t)w * h * 3;
    unsigned short chunk_cnt = (unsigned short)((total + CALL_MAX_PAYLOAD - 1) / CALL_MAX_PAYLOAD);
    if (chunk_cnt == 0 || chunk_cnt > CALL_MAX_CHUNKS) return;
    unsigned char pkt[CALL_HDR_SIZE + CALL_MAX_PAYLOAD];
    for (unsigned short ci = 0; ci < chunk_cnt; ci++) {
        size_t off = (size_t)ci * CALL_MAX_PAYLOAD;
        size_t plen = total - off;
        if (plen > CALL_MAX_PAYLOAD) plen = CALL_MAX_PAYLOAD;
        pkt[0] = 'P'; pkt[1] = 'X'; pkt[2] = 'C'; pkt[3] = '1';
        write_u32_be(pkt + 4, frame_id);
        write_u16_be(pkt + 8, (unsigned short)w);
        write_u16_be(pkt + 10, (unsigned short)h);
        write_u16_be(pkt + 12, ci);
        write_u16_be(pkt + 14, chunk_cnt);
        memcpy(pkt + CALL_HDR_SIZE, rgb + off, plen);
#ifdef _WIN32
        sendto((SOCKET)sock, (const char *)pkt, (int)(CALL_HDR_SIZE + plen), 0,
               (const struct sockaddr *)peer, (int)sizeof(*peer));
#else
        sendto(sock, pkt, CALL_HDR_SIZE + plen, 0,
               (const struct sockaddr *)peer, (socklen_t)sizeof(*peer));
#endif
    }
}

static void composite_pip_rgb(unsigned char *dst, int dw, int dh,
                              const unsigned char *src, int sw, int sh) {
    int pw = dw / 4;
    int ph = dh / 4;
    if (pw < 12 || ph < 8 || pw >= dw - 2 || ph >= dh - 2) return;
    int ox = dw - pw - 2;
    int oy = dh - ph - 2;
    for (int y = -1; y <= ph; y++) {
        for (int x = -1; x <= pw; x++) {
            int dx = ox + x;
            int dy = oy + y;
            if (dx < 0 || dx >= dw || dy < 0 || dy >= dh) continue;
            unsigned char *d = dst + ((size_t)dy * dw + dx) * 3;
            if (x < 0 || x >= pw || y < 0 || y >= ph) {
                /* crisp acid-lime PiP border */
                d[0] = 216; d[1] = 255; d[2] = 42;
            } else {
                int sx = (x * sw) / pw;
                int sy = (y * sh) / ph;
                const unsigned char *s = src + ((size_t)sy * sw + sx) * 3;
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            }
        }
    }
}

static void image_to_rgb24(const Image *im, unsigned char *out_rgb, int tw, int th) {
    for (int y = 0; y < th; y++) {
        int sy = (y * im->h) / th;
        if (sy >= im->h) sy = im->h - 1;
        for (int x = 0; x < tw; x++) {
            int sx = (x * im->w) / tw;
            if (sx >= im->w) sx = im->w - 1;
            const unsigned char *p = im->px + ((size_t)sy * im->w + sx) * im->n;
            unsigned char *d = out_rgb + ((size_t)y * tw + x) * 3;
            d[0] = p[0];
            d[1] = im->n > 1 ? p[1] : p[0];
            d[2] = im->n > 2 ? p[2] : p[0];
        }
    }
}

static int resolve_peer_addr(const char *host, int port, struct sockaddr_in *out) {
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons((unsigned short)port);
    unsigned long ip = inet_addr(host);
    if (ip != INADDR_NONE) {
        out->sin_addr.s_addr = ip;
        return 1;
    }
    struct addrinfo hints, *res = NULL;
    char port_s[16];
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    snprintf(port_s, sizeof(port_s), "%d", port);
    if (getaddrinfo(host, port_s, &hints, &res) != 0 || !res) return 0;
    *out = *(struct sockaddr_in *)res->ai_addr;
    freeaddrinfo(res);
    return 1;
}

static int detect_tailscale_ip(char *out, size_t cap) {
#ifdef _WIN32
    FILE *fp = _popen("tailscale ip -4 2>nul", "r");
#else
    FILE *fp = popen("tailscale ip -4 2>/dev/null", "r");
#endif
    if (!fp) return 0;
    char line[128] = "";
    int ok = 0;
    if (fgets(line, sizeof(line), fp)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' '))
            line[--n] = '\0';
        if (n >= 7 && n < cap && strncmp(line, "100.", 4) == 0) {
            memcpy(out, line, n + 1);
            ok = 1;
        }
    }
#ifdef _WIN32
    _pclose(fp);
#else
    pclose(fp);
#endif
    return ok;
}

static int run_p2p_call(const char *peer_arg, int bind_port, const char *device_arg,
                        const char *source_file, int w, int h, int fps,
                        int levels, PlayState *ps, const PixelerPalette *custom_pal,
                        int max_seconds) {
    if (w < 16) w = 96;
    if (h < 16) h = 54;
    if (w > 160) w = 160;
    if (h > 120) h = 120;
    if (w & 1) w++;
    if (h & 1) h++;
    if (fps < 1) fps = 12;
    if (fps > 30) fps = 30;
    if (levels < 2) levels = 2;
    if (levels > 6) levels = 6; /* always strictly quantized, never raw 24-bit video */
    if (ps->fx.pixel_size < 1) ps->fx.pixel_size = 2;
    if (bind_port < 1 || bind_port > 65535) bind_port = 5555;

#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "error: WSAStartup failed.\n");
        return 1;
    }
#endif

#ifdef _WIN32
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        fprintf(stderr, "error: could not create UDP socket.\n");
        WSACleanup();
        return 1;
    }
    u_long nonblock = 1;
    ioctlsocket(sock, FIONBIO, &nonblock);
#else
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        fprintf(stderr, "error: could not create UDP socket.\n");
        return 1;
    }
    fcntl(sock, F_SETFL, O_NONBLOCK);
#endif

    struct sockaddr_in local_addr;
    memset(&local_addr, 0, sizeof(local_addr));
    local_addr.sin_family = AF_INET;
    local_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    local_addr.sin_port = htons((unsigned short)bind_port);
    if (bind(sock, (struct sockaddr *)&local_addr, (int)sizeof(local_addr)) != 0) {
        fprintf(stderr, "error: could not bind UDP port %d.\n", bind_port);
#ifdef _WIN32
        closesocket(sock);
        WSACleanup();
#else
        close(sock);
#endif
        return 1;
    }

    int have_peer = 0;
    struct sockaddr_in peer_addr;
    char peer_label[96] = "";
    memset(&peer_addr, 0, sizeof(peer_addr));
    if (peer_arg && peer_arg[0]) {
        char host[64];
        int pport = 0;
        if (!parse_host_port(peer_arg, host, sizeof(host), &pport)) {
            fprintf(stderr, "error: invalid --peer '%s' (use IP:PORT, e.g. 192.168.1.42:5555)\n", peer_arg);
#ifdef _WIN32
            closesocket(sock);
            WSACleanup();
#else
            close(sock);
#endif
            return 1;
        }
        if (!resolve_peer_addr(host, pport, &peer_addr)) {
            fprintf(stderr, "error: could not resolve peer '%s' (IPv4 or Tailscale MagicDNS hostname).\n", host);
#ifdef _WIN32
            closesocket(sock);
            WSACleanup();
#else
            close(sock);
#endif
            return 1;
        }
        have_peer = 1;
        snprintf(peer_label, sizeof(peer_label), "%s:%d", host, pport);
    } else {
        snprintf(peer_label, sizeof(peer_label), "listen:%d", bind_port);
    }

    char ts_ip[64] = "";
    if (detect_tailscale_ip(ts_ip, sizeof(ts_ip))) {
        fprintf(stderr, "[pixeler call] Tailscale IP: %s:%d (pixelated-only stream active)\n", ts_ip, bind_port);
    } else {
        fprintf(stderr, "[pixeler call] Listening on UDP :%d (pixelated-only stream active; install Tailscale for encrypted internet calls)\n", bind_port);
    }

    /* Open local video source: either --source file (GIF/PNG/MP4) or live webcam via ffmpeg. */
    Animation src_anim;
    int src_idx = 0;
    int use_file = (source_file && source_file[0]);
    FILE *cam_fp = NULL;
    memset(&src_anim, 0, sizeof(src_anim));
    if (use_file) {
        int ok = is_video_path(source_file)
                 ? load_video_via_ffmpeg(source_file, &src_anim, w, h, fps, 120)
                 : pixeler_load_animation(source_file, &src_anim);
        if (!ok || src_anim.count <= 0) {
            fprintf(stderr, "error: cannot open call --source '%s'\n", source_file);
#ifdef _WIN32
            closesocket(sock);
            WSACleanup();
#else
            close(sock);
#endif
            return 1;
        }
    } else {
        char dev[256] = "";
        if (device_arg && device_arg[0]) strncpy(dev, device_arg, sizeof(dev) - 1);
        else if (!detect_windows_webcam(dev, sizeof(dev))) {
            fprintf(stderr, "error: no webcam found. Pass --device \"Name\" or --source <gif|mp4> to test.\n");
#ifdef _WIN32
            closesocket(sock);
            WSACleanup();
#else
            close(sock);
#endif
            return 1;
        }
        char cmd[1024];
#ifdef _WIN32
        snprintf(cmd, sizeof(cmd),
                 "ffmpeg -v error -f dshow -i video=\"%s\" -vf \"fps=%d,scale=%d:%d:flags=area,hflip\" -f rawvideo -pix_fmt rgb24 -",
                 dev, fps, w, h);
        cam_fp = _popen(cmd, "rb");
#else
        snprintf(cmd, sizeof(cmd),
                 "ffmpeg -v error -i \"%s\" -vf \"fps=%d,scale=%d:%d:flags=area,hflip\" -f rawvideo -pix_fmt rgb24 -",
                 dev, fps, w, h);
        cam_fp = popen(cmd, "rb");
#endif
        if (!cam_fp) {
            fprintf(stderr, "error: failed to start ffmpeg webcam capture.\n");
#ifdef _WIN32
            closesocket(sock);
            WSACleanup();
#else
            close(sock);
#endif
            return 1;
        }
    }

    int tty = is_stdout_tty();
#ifdef _WIN32
    UINT old_cp = GetConsoleOutputCP();
    DWORD old_mode = 0;
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    int had_mode = 0;
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        SetConsoleOutputCP(CP_UTF8);
        if (GetConsoleMode(h_out, &old_mode)) {
            had_mode = 1;
            SetConsoleMode(h_out, old_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#else
    signal(SIGINT, sigint_handler);
#endif
    if (tty) fputs("\x1b[2J\x1b[?25l", stdout);

    size_t local_bytes = (size_t)w * h * 3;
    unsigned char *local_rgb = (unsigned char *)calloc(local_bytes, 1);
    unsigned char *tx_rgb = (unsigned char *)calloc(local_bytes, 1);
    size_t max_frame_bytes = (size_t)160 * 120 * 3;
    unsigned char *asm_buf = (unsigned char *)calloc(max_frame_bytes, 1);
    unsigned char *peer_rgb = (unsigned char *)calloc(max_frame_bytes, 1);
    unsigned char *disp_rgb = (unsigned char *)calloc(max_frame_bytes, 1);
    unsigned char asm_got[CALL_MAX_CHUNKS];
    memset(asm_got, 0, sizeof(asm_got));
    unsigned int asm_fid = 0;
    unsigned short asm_cnt = 0;
    int asm_w = 0, asm_h = 0, asm_have = 0;
    int peer_w = 0, peer_h = 0, have_peer_frame = 0;

    PixelerPalette active_pal;
    pixeler_palette_init(&active_pal);
    if (ps->preset_idx >= 0) pixeler_palette_load_preset(&active_pal, ps->preset_idx);
    else if (ps->using_custom && custom_pal) pixeler_palette_copy(&active_pal, custom_pal);
    ps->pal_label = (ps->preset_idx >= 0) ? pixeler_preset_get(ps->preset_idx)->id
                                          : (ps->using_custom ? "custom" : "full");

    StrBuf sb;
    memset(&sb, 0, sizeof(sb));
    int show_pip = 1;
    unsigned int tx_frames = 0, rx_frames = 0;
    int frame_interval_ms = 1000 / fps;
    if (frame_interval_ms < 25) frame_interval_ms = 25;
    unsigned long long start_ms = px_now_ms();
    unsigned long long next_tx_ms = start_ms;
    g_stop_play = 0;

    while (!g_stop_play && local_rgb && tx_rgb && asm_buf && peer_rgb && disp_rgb) {
        unsigned long long now = px_now_ms();

        /* 1. Receive all pending UDP packets */
        for (int p = 0; p < 128; p++) {
            unsigned char pkt[CALL_HDR_SIZE + CALL_MAX_PAYLOAD];
            struct sockaddr_in from;
#ifdef _WIN32
            int flen = (int)sizeof(from);
            int got = recvfrom(sock, (char *)pkt, (int)sizeof(pkt), 0,
                               (struct sockaddr *)&from, &flen);
#else
            socklen_t flen = (socklen_t)sizeof(from);
            ssize_t got = recvfrom(sock, pkt, sizeof(pkt), 0,
                                   (struct sockaddr *)&from, &flen);
#endif
            if (got < CALL_HDR_SIZE) break;
            if (pkt[0] != 'P' || pkt[1] != 'X' || pkt[2] != 'C' || pkt[3] != '1') continue;

            if (!have_peer) {
                peer_addr = from;
                have_peer = 1;
                snprintf(peer_label, sizeof(peer_label), "%s:%d",
                         inet_ntoa(from.sin_addr), (int)ntohs(from.sin_port));
            }

            unsigned int fid = read_u32_be(pkt + 4);
            int fw = (int)read_u16_be(pkt + 8);
            int fh = (int)read_u16_be(pkt + 10);
            unsigned short ci = read_u16_be(pkt + 12);
            unsigned short cc = read_u16_be(pkt + 14);
            if (fw < 16 || fh < 16 || fw > 160 || fh > 120 || cc == 0 || cc > CALL_MAX_CHUNKS || ci >= cc)
                continue;

            size_t fbytes = (size_t)fw * fh * 3;
            size_t off = (size_t)ci * CALL_MAX_PAYLOAD;
            size_t plen = (size_t)(got - CALL_HDR_SIZE);
            if (off + plen > fbytes || off + plen > max_frame_bytes) continue;

            if (!asm_have || fid != asm_fid || fw != asm_w || fh != asm_h || cc != asm_cnt) {
                asm_fid = fid;
                asm_w = fw;
                asm_h = fh;
                asm_cnt = cc;
                asm_have = 1;
                memset(asm_got, 0, sizeof(asm_got));
            }
            memcpy(asm_buf + off, pkt + CALL_HDR_SIZE, plen);
            asm_got[ci] = 1;

            int complete = 1;
            for (unsigned short k = 0; k < asm_cnt; k++) {
                if (!asm_got[k]) { complete = 0; break; }
            }
            if (complete) {
                memcpy(peer_rgb, asm_buf, fbytes);
                peer_w = asm_w;
                peer_h = asm_h;
                have_peer_frame = 1;
                rx_frames++;
                asm_have = 0;
            }
        }

        /* 2. Capture & transmit local frame at target FPS */
        if (now >= next_tx_ms) {
            next_tx_ms = now + (unsigned long long)frame_interval_ms;
            if (use_file) {
                image_to_rgb24(&src_anim.frames[src_idx], local_rgb, w, h);
                src_idx = (src_idx + 1) % src_anim.count;
            } else if (cam_fp) {
                if (fread(local_rgb, 1, local_bytes, cam_fp) < local_bytes) break;
            }

            /* PRIVACY: NEVER send raw webcam feed over the wire!
             * Always pixelate + quantize (or apply active palette + dithering + FX)
             * BEFORE transmitting any UDP bytes AND for our own PiP preview. */
            memcpy(tx_rgb, local_rgb, local_bytes);
            {
                Image ti = {w, h, 3, tx_rgb};
                if (ps->fx.pixel_size > 1) {
                    pixeler_pixelate_inplace(&ti, ps->fx.pixel_size);
                }
                if (active_pal.count > 0 && (ps->preset_idx >= 0 || ps->using_custom)) {
                    PixelerDither dm = ps->dither_mode;
                    if (dm == PIXELER_DITHER_NONE && ps->dither) dm = PIXELER_DITHER_FLOYD;
                    pixeler_quantize_palette_mode_inplace(&ti, &active_pal, dm, ps->fx.duotone_lum);
                } else {
                    pixeler_quantize_inplace(&ti, levels);
                }
                PixelerFx tx_fx = ps->fx;
                tx_fx.pixel_size = 1;
                tx_fx.scanlines = 0;
                pixeler_apply_fx_inplace(&ti, &tx_fx, (int)tx_frames);
            }
            if (have_peer) {
                call_send_frame((int)sock, &peer_addr, tx_frames + 1, w, h, tx_rgb);
                tx_frames++;
            }

            /* 3. Compose display frame (peer's already-pixelated video or our pixelated self preview) + PiP */
            int dw = have_peer_frame ? peer_w : w;
            int dh = have_peer_frame ? peer_h : h;
            memcpy(disp_rgb, have_peer_frame ? peer_rgb : tx_rgb, (size_t)dw * dh * 3);

            Image im = {dw, dh, 3, disp_rgb};
            if (have_peer_frame && show_pip) {
                composite_pip_rgb(disp_rgb, dw, dh, tx_rgb, w, h);
            }

            char lbl[160];
            snprintf(lbl, sizeof(lbl), "CALL %s%s  tx:%u rx:%u",
                     peer_label, have_peer_frame ? "" : " (waiting)", tx_frames, rx_frames);
            ps->label = lbl;

            if (tty) {
                if (render_frame_ansi(&im, &sb, (int)(rx_frames ? rx_frames - 1 : 0),
                                      (int)(rx_frames ? rx_frames : 1), ps, 1)) {
                    fwrite(sb.data, 1, sb.len, stdout);
                    fflush(stdout);
                }
            }
            ps->tick++;
        }

        /* 4. Non-blocking live hotkeys */
        if (tty) {
            int k = read_key_nonblock();
            if (k == 'q' || k == 'Q' || k == 27) break;
            else if (k == 'm' || k == 'M' || k == '\t') { ps->style = (TermStyle)(((int)ps->style + 1) % TERM_STYLE_COUNT); fputs("\x1b[2J", stdout); }
            else if (k >= '1' && k <= '6') { ps->style = (TermStyle)(k - '1'); fputs("\x1b[2J", stdout); }
            else if (k == 's' || k == 'S') ps->scanlines = !ps->scanlines;
            else if (k == 'n' || k == 'N') ps->mono = !ps->mono;
            else if (k == 'v' || k == 'V') show_pip = !show_pip;
            else if (k == 'd' || k == 'D') ps->dither_mode = (PixelerDither)(((int)ps->dither_mode + 1) % 6);
            else if (k == 'p' || k == 'P') {
                ps->using_custom = 0;
                ps->preset_idx++;
                if (ps->preset_idx >= pixeler_preset_count()) ps->preset_idx = -1;
                pixeler_palette_clear(&active_pal);
                if (ps->preset_idx >= 0) {
                    pixeler_palette_load_preset(&active_pal, ps->preset_idx);
                    ps->pal_label = pixeler_preset_get(ps->preset_idx)->id;
                } else {
                    ps->pal_label = "full";
                }
            }
        }

        if (max_seconds > 0 && (int)((now - start_ms) / 1000ULL) >= max_seconds) break;
        px_sleep_ms(5);
    }

    if (tty) fputs("\x1b[0m\x1b[?25h", stdout);
    fflush(stdout);
    printf("Call ended (%s) — tx=%u frames, rx=%u frames.\n", peer_label, tx_frames, rx_frames);

    free(local_rgb); free(tx_rgb); free(asm_buf); free(peer_rgb); free(disp_rgb);
    free(sb.data);
    pixeler_palette_free(&active_pal);
    pixeler_animation_free(&src_anim);
#ifdef _WIN32
    if (cam_fp) _pclose(cam_fp);
    closesocket(sock);
    WSACleanup();
    SetConsoleCtrlHandler(console_ctrl_handler, FALSE);
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        if (had_mode) SetConsoleMode(h_out, old_mode);
        SetConsoleOutputCP(old_cp);
    }
#else
    if (cam_fp) pclose(cam_fp);
    close(sock);
#endif
    return 0;
}

/* ------------------------------------------------------------------ */
/* interactive terminal image editor (pixeler tui)                    */
/* ------------------------------------------------------------------ */

typedef enum {
    TUI_TOOL_VIEW = 0,
    TUI_TOOL_BRUSH = 1,
    TUI_TOOL_ERASE = 2,
    TUI_TOOL_EYEDROP = 3,
    TUI_TOOL_COUNT = 4
} TuiTool;

static const char *tui_tool_name(TuiTool t) {
    switch (t) {
    case TUI_TOOL_BRUSH:   return "BRUSH";
    case TUI_TOOL_ERASE:   return "ERASE";
    case TUI_TOOL_EYEDROP: return "EYEDROP";
    default:               return "VIEW";
    }
}

static int tui_draw_bar(StrBuf *sb, int val, int vmin, int vmax, int width,
                        int r, int g, int b) {
    if (vmax <= vmin) vmax = vmin + 1;
    int fill = ((val - vmin) * width) / (vmax - vmin);
    if (fill < 0) fill = 0;
    if (fill > width) fill = width;
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "\x1b[38;2;%d;%d;%dm", r, g, b);
    if (!sb_append_str(sb, tmp)) return 0;
    for (int i = 0; i < fill; i++) {
        if (!sb_append_mem(sb, "\xE2\x96\x88", 3)) return 0; /* █ */
    }
    if (!sb_append_str(sb, "\x1b[38;2;70;74;84m")) return 0;
    for (int i = fill; i < width; i++) {
        if (!sb_append_mem(sb, "\xE2\x96\x91", 3)) return 0; /* ░ */
    }
    return sb_append_str(sb, "\x1b[0m");
}

static int tui_goto(StrBuf *sb, int row1, int col1) {
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "\x1b[%d;%dH", row1, col1);
    return n > 0 && sb_append_mem(sb, tmp, (size_t)n);
}

#define TUI_MAX_UNDO 12

typedef struct {
    unsigned char *px;
    size_t bytes;
} TuiUndo;

static void tui_undo_free(TuiUndo *u) {
    free(u->px);
    u->px = NULL;
    u->bytes = 0;
}

static void tui_undo_push(TuiUndo stack[TUI_MAX_UNDO], int *count, int *pos,
                          const Image *im) {
    if (!im || !im->px) return;
    size_t bytes = (size_t)im->w * im->h * im->n;
    /* Drop redo entries beyond *pos */
    for (int i = *pos + 1; i < *count; i++) tui_undo_free(&stack[i]);
    if (*pos + 1 >= TUI_MAX_UNDO) {
        tui_undo_free(&stack[0]);
        for (int i = 1; i < TUI_MAX_UNDO; i++) stack[i - 1] = stack[i];
        stack[TUI_MAX_UNDO - 1].px = NULL;
        *pos = TUI_MAX_UNDO - 2;
        *count = TUI_MAX_UNDO - 1;
    }
    unsigned char *cp = (unsigned char *)malloc(bytes);
    if (!cp) return;
    memcpy(cp, im->px, bytes);
    (*pos)++;
    stack[*pos].px = cp;
    stack[*pos].bytes = bytes;
    *count = *pos + 1;
}

static int tui_read_key_ext(void) {
#ifdef _WIN32
    if (!_kbhit()) return 0;
    int ch = _getch();
    if (ch == 0 || ch == 224) {
        if (!_kbhit()) return 0;
        int ex = _getch();
        if (ex == 72) return 1001; /* Up */
        if (ex == 80) return 1002; /* Down */
        if (ex == 75) return 1003; /* Left */
        if (ex == 77) return 1004; /* Right */
        return 0;
    }
    return ch;
#else
    return read_key_nonblock();
#endif
}

static int run_tui_editor(Animation *src_anim, const char *input_path, const char *out_path,
                          PlayState *ps, PixelerPalette *pal, PixelerOptions *opt,
                          int once) {
    int cols = 110, rows = 34;
    if (!get_term_size(&cols, &rows) || cols < 60 || rows < 18) {
        cols = 110; rows = 34;
    }
    const int side_w = 29;
    int canvas_cols = cols - side_w - 2;
    if (canvas_cols < 20) canvas_cols = 20;
    int canvas_rows = rows - 3;
    if (canvas_rows < 10) canvas_rows = 10;

    int tty = is_stdout_tty();
#ifdef _WIN32
    UINT old_cp = GetConsoleOutputCP();
    DWORD old_mode = 0;
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    int had_mode = 0;
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        SetConsoleOutputCP(CP_UTF8);
        if (GetConsoleMode(h_out, &old_mode)) {
            had_mode = 1;
            SetConsoleMode(h_out, old_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#else
    signal(SIGINT, sigint_handler);
#endif

    if (tty && !once) {
        fputs("\x1b[?1049h\x1b[2J\x1b[?25l", stdout);
        fflush(stdout);
    }

    int fi = 0;
    int playing = 0;
    int show_orig = 0;
    TuiTool tool = TUI_TOOL_VIEW;
    unsigned char brush_rgb[3] = {216, 255, 42};
    int cur_x = src_anim->w / 2;
    int cur_y = src_anim->h / 2;
    if (opt->scale <= 0.0) opt->scale = 0.35;
    if (opt->fx.pixel_size < 1) opt->fx.pixel_size = 1;

    TuiUndo undo[TUI_MAX_UNDO];
    memset(undo, 0, sizeof(undo));
    int undo_cnt = 0, undo_pos = -1;
    tui_undo_push(undo, &undo_cnt, &undo_pos, &src_anim->frames[0]);

    char toast[128] = "Ready  (Tab: tool  w: save  q: quit)";
    int dirty_proc = 1;
    Animation proc_anim;
    memset(&proc_anim, 0, sizeof(proc_anim));
    StrBuf sb;
    memset(&sb, 0, sizeof(sb));
    g_stop_play = 0;

    const char *base_name = input_path;
    for (const char *p = input_path; *p; p++) {
        if (*p == '/' || *p == '\\') base_name = p + 1;
    }
    char save_target[1024];
    if (out_path && strcmp(out_path, "out.png") != 0) {
        strncpy(save_target, out_path, sizeof(save_target) - 1);
        save_target[sizeof(save_target) - 1] = '\0';
    } else {
        snprintf(save_target, sizeof(save_target), "output\\tui_%s",
                 pixeler_is_gif_path(input_path) ? "edit.gif" : "edit.png");
    }

    unsigned long long last_anim_ms = px_now_ms();
    int need_redraw = 1;

    while (!g_stop_play) {
        if (dirty_proc) {
            pixeler_animation_free(&proc_anim);
            PixelerOptions po = *opt;
            po.mode = (ps->preset_idx >= 0 || ps->using_custom) ? PIXELER_MODE_RETRO : PIXELER_MODE_DOWNSCALE;
            po.fx = ps->fx;
            po.dither_mode = ps->dither_mode;
            po.dither = (ps->dither_mode == PIXELER_DITHER_FLOYD);
            PixelerPalette active_pal;
            pixeler_palette_init(&active_pal);
            if (ps->preset_idx >= 0) {
                pixeler_palette_load_preset(&active_pal, ps->preset_idx);
                po.use_palette = 1;
                po.palette = &active_pal;
                po.mode = PIXELER_MODE_RETRO;
            } else if (ps->using_custom && pal && pal->count > 0) {
                pixeler_palette_copy(&active_pal, pal);
                po.use_palette = 1;
                po.palette = &active_pal;
                po.mode = PIXELER_MODE_RETRO;
            } else {
                po.use_palette = 0;
                po.palette = NULL;
            }
            if (!pixeler_process_animation(src_anim, &proc_anim, &po)) {
                snprintf(toast, sizeof(toast), "Error processing image.");
            }
            pixeler_palette_free(&active_pal);
            dirty_proc = 0;
            need_redraw = 1;
        }

        if (need_redraw && proc_anim.count > 0) {
            const Image *disp_im = show_orig ? &src_anim->frames[fi] : &proc_anim.frames[fi];
            /* Fit display copy cleanly into canvas_cols x canvas_rows (half-block cells or braille) */
            int pw_mul = (ps->style == TERM_STYLE_BRAILLE) ? 2 : 1;
            int ph_mul = (ps->style == TERM_STYLE_BRAILLE) ? 4 : 2;
            int max_w = canvas_cols * pw_mul;
            int max_h = canvas_rows * ph_mul;
            double fs = (double)max_w / disp_im->w;
            if ((double)max_h / disp_im->h < fs) fs = (double)max_h / disp_im->h;
            if (fs > 4.0) fs = 4.0;
            int fw = (int)(disp_im->w * fs + 0.5);
            int fh = (int)(disp_im->h * fs + 0.5);
            if (fw < 2) fw = 2;
            if (fh < 2) fh = 2;
            if (fw > max_w) fw = max_w;
            if (fh > max_h) fh = max_h;

            /* Build resized preview frame for terminal canvas */
            Image fit_im;
            memset(&fit_im, 0, sizeof(fit_im));
            fit_im.w = fw; fit_im.h = fh; fit_im.n = disp_im->n;
            fit_im.px = (unsigned char *)malloc((size_t)fw * fh * disp_im->n);
            if (fit_im.px) {
                for (int y = 0; y < fh; y++) {
                    int sy = (y * disp_im->h) / fh;
                    if (sy >= disp_im->h) sy = disp_im->h - 1;
                    for (int x = 0; x < fw; x++) {
                        int sx = (x * disp_im->w) / fw;
                        if (sx >= disp_im->w) sx = disp_im->w - 1;
                        memcpy(fit_im.px + ((size_t)y * fw + x) * disp_im->n,
                               disp_im->px + ((size_t)sy * disp_im->w + sx) * disp_im->n,
                               (size_t)disp_im->n);
                    }
                }
                /* Draw cursor highlight pixel when editing */
                if (tool != TUI_TOOL_VIEW) {
                    int cx = (cur_x * fw) / (src_anim->w ? src_anim->w : 1);
                    int cy = (cur_y * fh) / (src_anim->h ? src_anim->h : 1);
                    if (cx >= 0 && cx < fw && cy >= 0 && cy < fh) {
                        unsigned char *cp = fit_im.px + ((size_t)cy * fw + cx) * fit_im.n;
                        cp[0] = 255; cp[1] = 255; cp[2] = 255;
                    }
                }
            }

            sb.len = 0;
            sb_append_str(&sb, "\x1b[H");
            char hdr[200];

            /* Draw sidebar rows 1..rows-1 */
            int sr = 1;
            tui_goto(&sb, sr++, 1);
            sb_append_str(&sb, "\x1b[48;2;24;27;32m\x1b[38;2;216;255;42m  PIXELER TUI EDITOR        \x1b[0m");
            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), "\x1b[38;2;160;166;178m File:\x1b[0m %-21.21s", base_name);
            sb_append_str(&sb, hdr);
            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), "\x1b[38;2;160;166;178m Size:\x1b[0m %dx%d  f%d/%d       ",
                     proc_anim.w, proc_anim.h, fi + 1, proc_anim.count);
            sb_append_str(&sb, hdr);
            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), "\x1b[38;2;160;166;178m Tool:\x1b[0m \x1b[38;2;216;255;42m%-8s\x1b[0m %s",
                     tui_tool_name(tool), show_orig ? "[ORIG]" : "      ");
            sb_append_str(&sb, hdr);
            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), "\x1b[38;2;160;166;178m Mode:\x1b[0m %-8s %s       ",
                     term_style_name(ps->style), ps->mono ? "MONO" : "    ");
            sb_append_str(&sb, hdr);
            tui_goto(&sb, sr++, 1);
            const char *pname = ps->preset_idx >= 0 ? pixeler_preset_get(ps->preset_idx)->name
                                                    : (ps->using_custom ? "Custom Palette" : "Full Color");
            snprintf(hdr, sizeof(hdr), "\x1b[38;2;160;166;178m Pal: \x1b[0m %-21.21s", pname);
            sb_append_str(&sb, hdr);

            /* Swatch preview row */
            tui_goto(&sb, sr++, 1);
            sb_append_str(&sb, " ");
            PixelerPalette swp;
            pixeler_palette_init(&swp);
            if (ps->preset_idx >= 0) pixeler_palette_load_preset(&swp, ps->preset_idx);
            else if (ps->using_custom && pal) pixeler_palette_copy(&swp, pal);
            int max_sw = swp.count < 13 ? swp.count : 13;
            for (int k = 0; k < max_sw; k++) {
                char sc[48];
                unsigned char *c = swp.colors[k].rgb;
                snprintf(sc, sizeof(sc), "\x1b[38;2;%d;%d;%dm\xE2\x96\x88\xE2\x96\x88", c[0], c[1], c[2]);
                sb_append_str(&sb, sc);
            }
            sb_append_str(&sb, "\x1b[0m");
            pixeler_palette_free(&swp);

            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), "\x1b[38;2;160;166;178m Dith:\x1b[0m %-9s %s",
                     pixeler_dither_mode_name(ps->dither_mode), ps->fx.duotone_lum ? "DUO" : "   ");
            sb_append_str(&sb, hdr);

            /* FX Bars */
            sr++;
            tui_goto(&sb, sr++, 1);
            sb_append_str(&sb, "\x1b[38;2;120;128;140m --- FX RACK ---            \x1b[0m");
            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " Scale %3d%% ", (int)(opt->scale * 100.0 + 0.5));
            sb_append_str(&sb, hdr);
            tui_draw_bar(&sb, (int)(opt->scale * 100.0), 5, 100, 12, 216, 255, 42);

            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " Pixel  %2dx  ", ps->fx.pixel_size);
            sb_append_str(&sb, hdr);
            tui_draw_bar(&sb, ps->fx.pixel_size, 1, 10, 12, 90, 210, 255);

            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " Cntrst%+4d ", ps->fx.contrast);
            sb_append_str(&sb, hdr);
            tui_draw_bar(&sb, ps->fx.contrast, -100, 100, 12, 255, 180, 50);

            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " CRT   %3d%% ", ps->fx.scanlines);
            sb_append_str(&sb, hdr);
            tui_draw_bar(&sb, ps->fx.scanlines, 0, 100, 12, 120, 255, 160);

            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " Glitch%3d%% ", ps->fx.glitch);
            sb_append_str(&sb, hdr);
            tui_draw_bar(&sb, ps->fx.glitch, 0, 100, 12, 255, 80, 140);

            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " RGB    %2dpx", ps->fx.rgb_shift);
            sb_append_str(&sb, hdr);
            tui_draw_bar(&sb, ps->fx.rgb_shift, 0, 12, 12, 180, 130, 255);

            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " Vign  %3d%% ", ps->fx.vignette);
            sb_append_str(&sb, hdr);
            tui_draw_bar(&sb, ps->fx.vignette, 0, 100, 12, 160, 168, 186);

            sr++;
            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " Brush \x1b[38;2;%d;%d;%dm\xE2\x96\x88\xE2\x96\x88\x1b[0m #%02X%02X%02X",
                     brush_rgb[0], brush_rgb[1], brush_rgb[2],
                     brush_rgb[0], brush_rgb[1], brush_rgb[2]);
            sb_append_str(&sb, hdr);
            tui_goto(&sb, sr++, 1);
            snprintf(hdr, sizeof(hdr), " Pos:(%3d,%3d) Undo:%d/%d", cur_x, cur_y, undo_pos, undo_cnt - 1);
            sb_append_str(&sb, hdr);

            /* Vertical separator */
            for (int r = 1; r <= rows - 2; r++) {
                tui_goto(&sb, r, side_w + 1);
                sb_append_str(&sb, "\x1b[38;2;58;64;74m\xE2\x94\x82\x1b[0m");
            }

            /* Render canvas image positioned right of separator */
            if (fit_im.px) {
                StrBuf cbuf;
                memset(&cbuf, 0, sizeof(cbuf));
                PlayState cps = *ps;
                cps.show_info = 0;
                if (render_frame_ansi(&fit_im, &cbuf, fi, proc_anim.count, &cps, 0)) {
                    const char *line = cbuf.data;
                    int r_out = 1;
                    while (line && *line && r_out <= canvas_rows) {
                        const char *nl = strchr(line, '\n');
                        size_t ll = nl ? (size_t)(nl - line) : strlen(line);
                        tui_goto(&sb, r_out, side_w + 2);
                        sb_append_mem(&sb, line, ll);
                        r_out++;
                        line = nl ? nl + 1 : NULL;
                    }
                }
                free(cbuf.data);
                free(fit_im.px);
            }

            /* Bottom status + key legend */
            tui_goto(&sb, rows - 1, 1);
            snprintf(hdr, sizeof(hdr), "\x1b[48;2;24;27;32m\x1b[38;2;216;255;42m %-*.*s\x1b[0m\x1b[K",
                     cols - 2, cols - 2, toast);
            sb_append_str(&sb, hdr);
            tui_goto(&sb, rows, 1);
            sb_append_str(&sb, "\x1b[38;2;150;158;172m[Tab] tool  [Arrows/HJKL] move  [Spc] apply  [1-6] style  [p] pal  [d] dith  [s] CRT  [g] gltch  [o] orig  [z/y] undo  [w] save  [e] HTML  [q] quit\x1b[0m\x1b[K");

            fwrite(sb.data, 1, sb.len, stdout);
            fflush(stdout);
            need_redraw = 0;
        }

        if (once) break;

        if (playing && proc_anim.count > 1) {
            unsigned long long now = px_now_ms();
            int d = (proc_anim.delays && proc_anim.delays[fi] > 0) ? proc_anim.delays[fi] : 100;
            if (now - last_anim_ms >= (unsigned long long)d) {
                fi = (fi + 1) % proc_anim.count;
                ps->tick++;
                last_anim_ms = now;
                need_redraw = 1;
            }
        }

        if (tty) {
            int k = tui_read_key_ext();
            if (k == 'q' || k == 'Q' || k == 27) break;
            else if (k == '\t' || k == 't' || k == 'T') {
                tool = (TuiTool)(((int)tool + 1) % TUI_TOOL_COUNT);
                snprintf(toast, sizeof(toast), "Tool: %s", tui_tool_name(tool));
                need_redraw = 1;
            } else if (k == '1' || k == '2' || k == '3' || k == '4' || k == '5' || k == '6') {
                ps->style = (TermStyle)(k - '1');
                if (tty) fputs("\x1b[2J", stdout);
                snprintf(toast, sizeof(toast), "Style: %s", term_style_name(ps->style));
                need_redraw = 1;
            } else if (k == 'm' || k == 'M') {
                ps->style = (TermStyle)(((int)ps->style + 1) % TERM_STYLE_COUNT);
                if (tty) fputs("\x1b[2J", stdout);
                need_redraw = 1;
            } else if (k == 'p') {
                ps->using_custom = 0;
                ps->preset_idx++;
                if (ps->preset_idx >= pixeler_preset_count()) ps->preset_idx = -1;
                dirty_proc = 1;
            } else if (k == 'P') {
                ps->using_custom = 0;
                ps->preset_idx--;
                if (ps->preset_idx < -1) ps->preset_idx = pixeler_preset_count() - 1;
                dirty_proc = 1;
            } else if (k == 'd' || k == 'D') {
                ps->dither_mode = (PixelerDither)(((int)ps->dither_mode + 1) % 6);
                dirty_proc = 1;
            } else if (k == 'u' || k == 'U') {
                ps->fx.duotone_lum = !ps->fx.duotone_lum;
                dirty_proc = 1;
            } else if (k == 'n' || k == 'N') {
                ps->mono = !ps->mono;
                need_redraw = 1;
            } else if (k == 'o' || k == 'O') {
                show_orig = !show_orig;
                snprintf(toast, sizeof(toast), show_orig ? "Showing ORIGINAL source" : "Showing EDITED output");
                need_redraw = 1;
            } else if (k == 'a' || k == 'A') {
                playing = !playing;
                snprintf(toast, sizeof(toast), playing ? "Playback ON" : "Playback PAUSED");
                need_redraw = 1;
            } else if (k == '[') {
                opt->scale -= 0.05; if (opt->scale < 0.05) opt->scale = 0.05;
                dirty_proc = 1;
            } else if (k == ']') {
                opt->scale += 0.05; if (opt->scale > 1.0) opt->scale = 1.0;
                dirty_proc = 1;
            } else if (k == ',') {
                if (ps->fx.pixel_size > 1) { ps->fx.pixel_size--; dirty_proc = 1; }
            } else if (k == '.') {
                if (ps->fx.pixel_size < 10) { ps->fx.pixel_size++; dirty_proc = 1; }
            } else if (k == 'c') {
                ps->fx.contrast += 15; if (ps->fx.contrast > 100) ps->fx.contrast = 100;
                dirty_proc = 1;
            } else if (k == 'C') {
                ps->fx.contrast -= 15; if (ps->fx.contrast < -100) ps->fx.contrast = -100;
                dirty_proc = 1;
            } else if (k == 's' || k == 'S') {
                ps->fx.scanlines = (ps->fx.scanlines == 0) ? 40 : (ps->fx.scanlines == 40 ? 70 : (ps->fx.scanlines == 70 ? 100 : 0));
                ps->scanlines = ps->fx.scanlines > 0;
                dirty_proc = 1;
            } else if (k == 'g' || k == 'G') {
                ps->fx.glitch = (ps->fx.glitch == 0) ? 35 : (ps->fx.glitch == 35 ? 65 : 0);
                dirty_proc = 1;
            } else if (k == 'r' || k == 'R') {
                ps->fx.rgb_shift = (ps->fx.rgb_shift + 2) % 8;
                dirty_proc = 1;
            } else if (k == 'v' || k == 'V') {
                ps->fx.vignette = (ps->fx.vignette == 0) ? 45 : (ps->fx.vignette == 45 ? 80 : 0);
                dirty_proc = 1;
            } else if (k == 'w' || k == 'W') {
                int saved = pixeler_is_gif_path(save_target)
                            ? pixeler_save_animation_ex(save_target, &proc_anim, opt->levels, pal, 90)
                            : pixeler_save_frame_ex(save_target, &proc_anim.frames[fi], opt->levels, pal, 90);
                snprintf(toast, sizeof(toast), saved ? "Saved: %s" : "Failed saving: %s", save_target);
                need_redraw = 1;
            } else if (k == 'e' || k == 'E') {
                const char *hp = "output\\tui_player.html";
                int okh = pixeler_export_html(hp, &proc_anim, base_name, &ps->fx,
                                              ps->preset_idx >= 0 ? pixeler_preset_get(ps->preset_idx)->name : "custom");
                snprintf(toast, sizeof(toast), okh ? "Exported HTML CRT: %s" : "HTML export failed", hp);
                need_redraw = 1;
            } else if (k == 'z' || k == 'Z') {
                if (undo_pos > 0) {
                    undo_pos--;
                    memcpy(src_anim->frames[fi].px, undo[undo_pos].px, undo[undo_pos].bytes);
                    snprintf(toast, sizeof(toast), "Undo (%d/%d)", undo_pos, undo_cnt - 1);
                    dirty_proc = 1;
                }
            } else if (k == 'y' || k == 'Y') {
                if (undo_pos + 1 < undo_cnt) {
                    undo_pos++;
                    memcpy(src_anim->frames[fi].px, undo[undo_pos].px, undo[undo_pos].bytes);
                    snprintf(toast, sizeof(toast), "Redo (%d/%d)", undo_pos, undo_cnt - 1);
                    dirty_proc = 1;
                }
            } else if (k == 1001 || k == 'k') {
                if (tool != TUI_TOOL_VIEW) { cur_y -= 2; if (cur_y < 0) cur_y = 0; need_redraw = 1; }
            } else if (k == 1002 || k == 'j') {
                if (tool != TUI_TOOL_VIEW) { cur_y += 2; if (cur_y >= src_anim->h) cur_y = src_anim->h - 1; need_redraw = 1; }
            } else if (k == 1003 || k == 'h' || k == 'H') {
                if (tool != TUI_TOOL_VIEW) { cur_x -= 2; if (cur_x < 0) cur_x = 0; need_redraw = 1; }
                else if (src_anim->count > 1) { fi = (fi - 1 + src_anim->count) % src_anim->count; need_redraw = 1; }
            } else if (k == 1004 || k == 'l') {
                if (tool != TUI_TOOL_VIEW) { cur_x += 2; if (cur_x >= src_anim->w) cur_x = src_anim->w - 1; need_redraw = 1; }
                else if (src_anim->count > 1) { fi = (fi + 1) % src_anim->count; need_redraw = 1; }
            } else if (k == ' ' || k == '\r' || k == '\n') {
                Image *im = &src_anim->frames[fi];
                if (tool == TUI_TOOL_EYEDROP) {
                    unsigned char *p = im->px + ((size_t)cur_y * im->w + cur_x) * im->n;
                    brush_rgb[0] = p[0];
                    brush_rgb[1] = im->n > 1 ? p[1] : p[0];
                    brush_rgb[2] = im->n > 2 ? p[2] : p[0];
                    pixeler_palette_add(pal, brush_rgb[0], brush_rgb[1], brush_rgb[2]);
                    snprintf(toast, sizeof(toast), "Picked #%02X%02X%02X", brush_rgb[0], brush_rgb[1], brush_rgb[2]);
                    need_redraw = 1;
                } else if (tool == TUI_TOOL_BRUSH || tool == TUI_TOOL_ERASE) {
                    int rad = opt->fx.pixel_size > 1 ? opt->fx.pixel_size : 3;
                    for (int dy = -rad; dy <= rad; dy++) {
                        int yy = cur_y + dy;
                        if (yy < 0 || yy >= im->h) continue;
                        for (int dx = -rad; dx <= rad; dx++) {
                            int xx = cur_x + dx;
                            if (xx < 0 || xx >= im->w) continue;
                            unsigned char *p = im->px + ((size_t)yy * im->w + xx) * im->n;
                            if (tool == TUI_TOOL_BRUSH) {
                                p[0] = brush_rgb[0];
                                if (im->n > 1) p[1] = brush_rgb[1];
                                if (im->n > 2) p[2] = brush_rgb[2];
                            } else {
                                p[0] = 0;
                                if (im->n > 1) p[1] = 0;
                                if (im->n > 2) p[2] = 0;
                            }
                        }
                    }
                    tui_undo_push(undo, &undo_cnt, &undo_pos, im);
                    snprintf(toast, sizeof(toast), tool == TUI_TOOL_BRUSH ? "Painted brush" : "Erased");
                    dirty_proc = 1;
                }
            }
        }
        px_sleep_ms(16);
    }

    if (tty && !once) {
        fputs("\x1b[0m\x1b[?25h\x1b[?1049l", stdout);
        fflush(stdout);
    } else {
        fputs("\x1b[0m", stdout);
        fflush(stdout);
    }
    for (int i = 0; i < undo_cnt; i++) tui_undo_free(&undo[i]);
    free(sb.data);
    pixeler_animation_free(&proc_anim);
#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, FALSE);
    if (tty && h_out != INVALID_HANDLE_VALUE) {
        if (had_mode) SetConsoleMode(h_out, old_mode);
        SetConsoleOutputCP(old_cp);
    }
#endif
    return 0;
}

static int usage(void) {
    printf(
"pixeler - retro image, GIF, video, webcam, terminal & live-display engine.\n"
"\n"
"Usage:\n"
"  pixeler downscale <input> -o <output> [options]\n"
"  pixeler colors    <input> -o <output> [options]\n"
"  pixeler retro     <input> -o <output> [options]\n"
"  pixeler html      <input> -o <player.html> [options]\n"
"  pixeler video     <input.mp4> -o <out.gif|.html> [options]\n"
"  pixeler play      <input.gif|.png|.mp4> [options]\n"
"  pixeler tui       <input.gif|.png|.mp4> [options] (interactive TUI editor)\n"
"  pixeler webcam    [options]\n"
"  pixeler call      [--peer IP:PORT] [--port 5555] [--source file] [options]\n"
"  pixeler overlay   [options]                (Windows live display filter)\n"
"  pixeler --list-presets\n"
"\n"
"Color & dithering options:\n"
"  -c, --colors <n>           color levels per channel (default 4)\n"
"  --palette <hex,...>        custom comma-separated hex palette (any count)\n"
"  --preset <name>            acid, acid4, amber, phosphor, 8bit, 16bit, gba, snes, ...\n"
"  --dither                   enable Floyd-Steinberg dithering\n"
"  --dither-mode <mode>       none, floyd, bayer2, bayer4, bayer8, atkinson\n"
"  --duotone                  map luminance directly through ordered palette\n"
"\n"
"FX / retro shader options:\n"
"  --pixel-size <n>           chunky pixel magnification (default 1; overlay default 3)\n"
"  --contrast <-100..100>     contrast adjustment before dithering\n"
"  --scanlines [0..100]       CRT scanlines (default 65)\n"
"  --vignette [0..100]        edge darkening (default 55)\n"
"  --rgb-shift <px>           chromatic aberration horizontal shift\n"
"  --glitch [0..100]          VHS tear slices + tracking bar\n"
"\n"
"Terminal playback (play / webcam):\n"
"  --style <mode>             blocks, braille, ascii, shades, matrix, edge\n"
"  --mono                     monochrome / classic tint\n"
"  --fit                      fit to terminal window\n"
"  --once / --loops <n>       control frame count / loops\n"
"  --record-out <path.gif>    target path for live [r] record key\n"
"  --device <name>            DirectShow webcam device name\n"
"  --fps <n> / --max-frames <n>  video/webcam capture settings\n"
"\n"
"Live display filter (overlay):\n"
"  --alpha <20..255>          overlay opacity (default 255)\n"
"  --seconds <n>              auto-exit after N seconds\n"
"  Global hotkeys: Ctrl+Alt+P palette, D dither, S CRT, G glitch, Up/Down size, Q quit\n"
"\n"
"Peer-to-peer retro terminal video call (call):\n"
"  --peer <HOST:PORT>         friend's IPv4 / Tailscale IP / MagicDNS:port\n"
"  --port <n>                 local UDP port (default 5555)\n"
"  --source <gif|png|mp4>     stream a file instead of webcam (great for testing)\n"
"  Privacy: raw webcam video is NEVER sent — outgoing frames are always\n"
"           pixelated & quantized (active palette/dither or -c levels).\n"
"  Live keys: 1-6/m style, p preset, d dither, s CRT, n mono, v PiP, q quit\n"
    );
    return 1;
}

static int parse_palette_list(const char *arg, PixelerPalette *pal) {
    const char *p = arg;
    int added = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t') p++;
        char tok[16];
        size_t len = (size_t)(p - start);
        if (len >= sizeof(tok)) return 0;
        memcpy(tok, start, len);
        tok[len] = '\0';
        unsigned char rgb[3];
        if (!pixeler_parse_hex_color(tok, rgb)) return 0;
        if (!pixeler_palette_add(pal, rgb[0], rgb[1], rgb[2])) return 0;
        added++;
    }
    return added > 0;
}

int main(int argc, char **argv) {
    const char *cmd;
    const char *input = NULL;
    const char *output = "out.png";
    PixelerOptions opt;
    PixelerPalette pal;
    int frame = 0;
    int is_play = 0, is_html = 0, is_video = 0, is_webcam = 0, is_overlay = 0, is_call = 0, is_tui = 0;
    const char *peer_arg = NULL;
    const char *source_file = NULL;
    int bind_port = 5555;
    int send_fx = 0;
    int play_fit = 0;
    int play_once = 0;
    int play_loops = 0; /* 0 = forever */
    int play_show_info = 1;
    TermStyle play_style = TERM_STYLE_BLOCKS;
    int play_scanlines = 0;
    int play_mono = 0;
    int play_preset_idx = -1;
    int play_using_custom = 0;
    const char *record_out = NULL;
    const char *device_arg = NULL;
    int cap_fps = 12;
    int max_frames = 120;
    int overlay_alpha = 255;
    int max_seconds = 0;
    int gave_size = 0;
    int gave_color_opt = 0;
    int gave_levels = 0;
    int i;

    pixeler_palette_init(&pal);
    if (argc < 2) return usage();
    cmd = argv[1];
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 ||
        strcmp(cmd, "-h") == 0)
        return usage();
    if (strcmp(cmd, "--list-presets") == 0 || strcmp(cmd, "presets") == 0) {
        int n = pixeler_preset_count();
        for (int k = 0; k < n; k++) {
            const PixelerPreset *pr = pixeler_preset_get(k);
            printf("  %-12s %s\n", pr->id, pr->name);
        }
        return 0;
    }

    if (strcmp(cmd, "downscale") != 0 && strcmp(cmd, "colors") != 0 &&
        strcmp(cmd, "retro") != 0 && strcmp(cmd, "play") != 0 &&
        strcmp(cmd, "html") != 0 && strcmp(cmd, "video") != 0 &&
        strcmp(cmd, "webcam") != 0 && strcmp(cmd, "overlay") != 0 &&
        strcmp(cmd, "call") != 0 && strcmp(cmd, "tui") != 0) {
        fprintf(stderr, "error: unknown command %s\n", cmd);
        return usage();
    }

    pixeler_options_default(&opt);
    if (strcmp(cmd, "downscale") == 0) opt.mode = PIXELER_MODE_DOWNSCALE;
    else if (strcmp(cmd, "colors") == 0) opt.mode = PIXELER_MODE_COLORS;
    else if (strcmp(cmd, "html") == 0) {
        is_html = 1;
        opt.mode = PIXELER_MODE_RETRO;
        output = "output\\player.html";
    } else if (strcmp(cmd, "video") == 0) {
        is_video = 1;
        opt.mode = PIXELER_MODE_RETRO;
        output = "output\\video.gif";
    } else if (strcmp(cmd, "webcam") == 0) {
        is_webcam = 1;
        opt.mode = PIXELER_MODE_DOWNSCALE;
    } else if (strcmp(cmd, "overlay") == 0) {
        is_overlay = 1;
        opt.fx.pixel_size = 3;
    } else if (strcmp(cmd, "call") == 0) {
        is_call = 1;
        opt.mode = PIXELER_MODE_DOWNSCALE;
        opt.fx.pixel_size = 2; /* always chunky pixelated by default */
    } else if (strcmp(cmd, "tui") == 0) {
        is_tui = 1;
        opt.mode = PIXELER_MODE_RETRO;
        opt.scale = 0.35;
    } else if (strcmp(cmd, "play") == 0) {
        is_play = 1;
        opt.mode = PIXELER_MODE_DOWNSCALE;
        opt.scale = 0.3;
    } else opt.mode = PIXELER_MODE_RETRO;

    i = 2;
    while (i < argc) {
        if (!input && argv[i][0] != '-') {
            input = argv[i];
        } else if (strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: -o needs a path\n"); pixeler_palette_free(&pal); return 1; }
            output = argv[++i];
        } else if (strcmp(argv[i], "--scale") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --scale needs a value\n"); pixeler_palette_free(&pal); return 1; }
            opt.scale = atof(argv[++i]);
            gave_size = 1;
        } else if (strcmp(argv[i], "--width") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --width needs a value\n"); pixeler_palette_free(&pal); return 1; }
            opt.width = atoi(argv[++i]);
            gave_size = 1;
        } else if (strcmp(argv[i], "--height") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --height needs a value\n"); pixeler_palette_free(&pal); return 1; }
            opt.height = atoi(argv[++i]);
            gave_size = 1;
        } else if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--colors") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --colors needs a value\n"); pixeler_palette_free(&pal); return 1; }
            opt.levels = atoi(argv[++i]);
            gave_color_opt = 1;
            gave_levels = 1;
        } else if (strcmp(argv[i], "--palette") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --palette needs hex colors\n"); pixeler_palette_free(&pal); return 1; }
            if (!parse_palette_list(argv[++i], &pal)) {
                fprintf(stderr, "error: invalid --palette list (use e.g. \"#000000,#FFFFFF\")\n");
                pixeler_palette_free(&pal);
                return 1;
            }
            opt.use_palette = 1;
            play_using_custom = 1;
            gave_color_opt = 1;
        } else if (strcmp(argv[i], "--preset") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --preset needs a name\n"); pixeler_palette_free(&pal); return 1; }
            const char *pname = argv[++i];
            int pidx = pixeler_preset_find(pname);
            if (pidx < 0 || !pixeler_palette_load_preset(&pal, pidx)) {
                fprintf(stderr, "error: unknown preset '%s' (run --list-presets)\n", pname);
                pixeler_palette_free(&pal);
                return 1;
            }
            opt.use_palette = 1;
            play_preset_idx = pidx;
            gave_color_opt = 1;
        } else if (strcmp(argv[i], "--dither") == 0) {
            opt.dither = 1;
            opt.dither_mode = PIXELER_DITHER_FLOYD;
        } else if (strcmp(argv[i], "--dither-mode") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --dither-mode needs a mode\n"); pixeler_palette_free(&pal); return 1; }
            if (!pixeler_parse_dither_mode(argv[++i], &opt.dither_mode)) {
                fprintf(stderr, "error: unknown --dither-mode (none, floyd, bayer2, bayer4, bayer8, atkinson)\n");
                pixeler_palette_free(&pal);
                return 1;
            }
            opt.dither = (opt.dither_mode == PIXELER_DITHER_FLOYD);
        } else if (strcmp(argv[i], "--duotone") == 0) {
            opt.fx.duotone_lum = 1;
        } else if (strcmp(argv[i], "--pixel-size") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --pixel-size needs a number\n"); pixeler_palette_free(&pal); return 1; }
            opt.fx.pixel_size = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--contrast") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --contrast needs a number\n"); pixeler_palette_free(&pal); return 1; }
            opt.fx.contrast = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--rgb-shift") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --rgb-shift needs pixels\n"); pixeler_palette_free(&pal); return 1; }
            opt.fx.rgb_shift = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--vignette") == 0) {
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9')
                opt.fx.vignette = atoi(argv[++i]);
            else
                opt.fx.vignette = 55;
        } else if (strcmp(argv[i], "--glitch") == 0) {
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9')
                opt.fx.glitch = atoi(argv[++i]);
            else
                opt.fx.glitch = 60;
        } else if (strcmp(argv[i], "--scanlines") == 0 || strcmp(argv[i], "--crt") == 0) {
            play_scanlines = 1;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9')
                opt.fx.scanlines = atoi(argv[++i]);
            else
                opt.fx.scanlines = 65;
        } else if (strcmp(argv[i], "--nearest") == 0) {
            opt.nearest = 1;
        } else if (strcmp(argv[i], "--frame") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --frame needs a value\n"); pixeler_palette_free(&pal); return 1; }
            frame = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--style") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --style needs a mode\n"); pixeler_palette_free(&pal); return 1; }
            if (!parse_term_style(argv[++i], &play_style)) {
                fprintf(stderr, "error: unknown --style (use blocks, braille, ascii, shades, matrix, edge)\n");
                pixeler_palette_free(&pal);
                return 1;
            }
        } else if (strcmp(argv[i], "--mono") == 0) {
            play_mono = 1;
        } else if (strcmp(argv[i], "--fit") == 0) {
            play_fit = 1;
        } else if (strcmp(argv[i], "--once") == 0) {
            play_once = 1;
        } else if (strcmp(argv[i], "--loops") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --loops needs a value\n"); pixeler_palette_free(&pal); return 1; }
            play_loops = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--no-info") == 0) {
            play_show_info = 0;
        } else if (strcmp(argv[i], "--record-out") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --record-out needs a path\n"); pixeler_palette_free(&pal); return 1; }
            record_out = argv[++i];
        } else if (strcmp(argv[i], "--device") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --device needs a camera name\n"); pixeler_palette_free(&pal); return 1; }
            device_arg = argv[++i];
        } else if (strcmp(argv[i], "--fps") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --fps needs a number\n"); pixeler_palette_free(&pal); return 1; }
            cap_fps = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--max-frames") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --max-frames needs a number\n"); pixeler_palette_free(&pal); return 1; }
            max_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--alpha") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --alpha needs 20..255\n"); pixeler_palette_free(&pal); return 1; }
            overlay_alpha = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--seconds") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --seconds needs a number\n"); pixeler_palette_free(&pal); return 1; }
            max_seconds = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--peer") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --peer needs IP:PORT\n"); pixeler_palette_free(&pal); return 1; }
            peer_arg = argv[++i];
        } else if (strcmp(argv[i], "--port") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --port needs a port number\n"); pixeler_palette_free(&pal); return 1; }
            bind_port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--source") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "error: --source needs a file path\n"); pixeler_palette_free(&pal); return 1; }
            source_file = argv[++i];
        } else if (strcmp(argv[i], "--send-fx") == 0) {
            send_fx = 1;
        } else {
            fprintf(stderr, "error: unknown option %s\n", argv[i]);
            pixeler_palette_free(&pal);
            return 1;
        }
        i++;
    }

    if (is_overlay) {
#ifdef _WIN32
        int rc = run_screen_overlay(play_preset_idx, &pal, play_using_custom,
                                    opt.dither_mode, opt.fx, overlay_alpha, max_seconds);
        pixeler_palette_free(&pal);
        return rc;
#else
        fprintf(stderr, "error: overlay mode is only supported on Windows.\n");
        pixeler_palette_free(&pal);
        return 1;
#endif
    }

    if (is_call) {
        PlayState ps;
        memset(&ps, 0, sizeof(ps));
        ps.style = play_style;
        ps.scanlines = play_scanlines;
        ps.mono = play_mono;
        ps.show_info = play_show_info;
        ps.speed = 1.0;
        ps.preset_idx = play_preset_idx;
        ps.using_custom = play_using_custom;
        ps.dither = opt.dither;
        ps.dither_mode = opt.dither_mode;
        ps.fx = opt.fx;
        (void)send_fx;
        int rc = run_p2p_call(peer_arg, bind_port, device_arg, source_file,
                              opt.width, opt.height, cap_fps, opt.levels,
                              &ps, &pal, max_seconds);
        pixeler_palette_free(&pal);
        return rc;
    }

    if (is_webcam) {
        PlayState ps;
        memset(&ps, 0, sizeof(ps));
        ps.style = play_style;
        ps.scanlines = play_scanlines;
        ps.mono = play_mono;
        ps.show_info = play_show_info;
        ps.speed = 1.0;
        ps.preset_idx = play_preset_idx;
        ps.using_custom = play_using_custom;
        ps.dither = opt.dither;
        ps.dither_mode = opt.dither_mode;
        ps.fx = opt.fx;
        int rc = run_webcam_terminal(device_arg, opt.width, opt.height, cap_fps,
                                     &ps, &pal, max_seconds);
        pixeler_palette_free(&pal);
        return rc;
    }

    if (!input) {
        fprintf(stderr, "error: missing input\n");
        pixeler_palette_free(&pal);
        return usage();
    }
    if (opt.scale < 0) opt.scale = 0;
    if (is_play && gave_color_opt) opt.mode = PIXELER_MODE_RETRO;
    if (is_html && !gave_size && !gave_color_opt) opt.mode = PIXELER_MODE_COLORS;
    if (opt.use_palette) opt.palette = &pal;

    Animation src, out;
    memset(&src, 0, sizeof(src));
    memset(&out, 0, sizeof(out));
    int loaded = 0;
    if (is_video || is_video_path(input)) {
        loaded = load_video_via_ffmpeg(input, &src, opt.width, opt.height, cap_fps, max_frames);
        if (loaded) {
            /* Already scaled by ffmpeg */
            opt.width = src.w;
            opt.height = src.h;
            opt.scale = 0;
        }
    } else {
        loaded = pixeler_load_animation(input, &src);
    }
    if (!loaded) {
        fprintf(stderr, "error: cannot load %s\n", input);
        pixeler_palette_free(&pal);
        return 1;
    }

    if (is_play && (play_fit || !gave_size)) {
        int cols = 0, rows = 0;
        if (get_term_size(&cols, &rows) && cols > 2 && rows > 3) {
            int pw_mul = (play_style == TERM_STYLE_BRAILLE) ? 2 : 1;
            int ph_mul = (play_style == TERM_STYLE_BRAILLE) ? 4 : 2;
            int max_w = cols * pw_mul;
            int max_h = (rows - (play_show_info ? 2 : 1)) * ph_mul;
            int dw = 0, dh = 0;
            pixeler_target_size(src.w, src.h, &opt, &dw, &dh);
            if (dw > max_w || dh > max_h) {
                double sx = (double)max_w / src.w;
                double sy = (double)max_h / src.h;
                double s = sx < sy ? sx : sy;
                if (s > 0.0) {
                    opt.width = 0;
                    opt.height = 0;
                    opt.scale = s;
                }
            }
        }
    }

    int rc = 0;
    if (is_tui) {
        PlayState ps;
        memset(&ps, 0, sizeof(ps));
        ps.style = play_style;
        ps.scanlines = play_scanlines;
        ps.mono = play_mono;
        ps.show_info = 1;
        ps.speed = 1.0;
        ps.preset_idx = play_preset_idx;
        ps.using_custom = play_using_custom;
        ps.dither = opt.dither;
        ps.dither_mode = opt.dither_mode;
        ps.fx = opt.fx;
        rc = run_tui_editor(&src, input, output, &ps, &pal, &opt, play_once);
    } else if (is_play) {
        PixelerOptions resize_opt = opt;
        resize_opt.mode = PIXELER_MODE_DOWNSCALE;
        resize_opt.use_palette = 0;
        resize_opt.palette = NULL;
        resize_opt.dither = 0;
        resize_opt.dither_mode = PIXELER_DITHER_NONE;
        pixeler_fx_default(&resize_opt.fx);
        if (!pixeler_process_animation(&src, &out, &resize_opt)) {
            fprintf(stderr, "error: cannot process %s\n", input);
            rc = 1;
        } else {
            PlayState ps;
            memset(&ps, 0, sizeof(ps));
            ps.style = play_style;
            ps.scanlines = play_scanlines;
            ps.mono = play_mono;
            ps.show_info = play_show_info;
            ps.paused = 0;
            ps.speed = 1.0;
            ps.preset_idx = play_preset_idx;
            ps.using_custom = play_using_custom;
            ps.dither = opt.dither;
            ps.dither_mode = opt.dither_mode;
            ps.fx = opt.fx;
            ps.record_out = record_out;
            rc = play_animation_terminal(&out, input, play_loops, play_once, &ps,
                                         &pal, opt.levels,
                                         gave_levels && play_preset_idx < 0 && !play_using_custom);
        }
    } else if (!pixeler_process_animation(&src, &out, &opt)) {
        fprintf(stderr, "error: cannot process %s\n", input);
        rc = 1;
    } else if (is_html || has_ext_ci(output, ".html") || has_ext_ci(output, ".htm")) {
        const char *pname = play_preset_idx >= 0 ? pixeler_preset_get(play_preset_idx)->name
                                                 : (play_using_custom ? "custom" : "full");
        if (!pixeler_export_html(output, &out, input, &opt.fx, pname)) {
            fprintf(stderr, "error: cannot write %s\n", output);
            rc = 1;
        } else {
            printf("exported HTML player %s (%dx%d, %d frame%s)\n",
                   output, out.w, out.h, out.count, out.count == 1 ? "" : "s");
        }
    } else {
        int saving_gif = pixeler_is_gif_path(output);
        int ok = 0;
        const PixelerPalette *save_pal = opt.use_palette ? &pal : NULL;
        if (saving_gif) {
            ok = pixeler_save_animation_ex(output, &out, opt.levels, save_pal, opt.jpg_quality);
        } else {
            if (frame < 0) frame = 0;
            if (frame >= out.count) frame = out.count - 1;
            ok = pixeler_save_frame_ex(output, &out.frames[frame], opt.levels,
                                       save_pal, opt.jpg_quality);
        }
        if (!ok) {
            fprintf(stderr, "error: cannot write %s\n", output);
            rc = 1;
        } else {
            if (out.count > 1) {
                if (saving_gif)
                    printf("saved %s (%dx%d, %d frames)\n", output, out.w, out.h,
                           out.count);
                else
                    printf("saved %s (%dx%d, %d frames, frame %d)\n", output,
                           out.w, out.h, out.count, frame);
            } else {
                printf("saved %s (%dx%d)\n", output, out.w, out.h);
            }
        }
    }

    pixeler_animation_free(&src);
    pixeler_animation_free(&out);
    pixeler_palette_free(&pal);
    return rc;
}
