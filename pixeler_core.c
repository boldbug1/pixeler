/* pixeler_core.c - image loading, animation (GIF89a) decoding/encoding,
 * downscaling and color quantization.
 *
 * Dependencies: stb_image.h and stb_image_write.h (single-header, no install).
 */

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include "pixeler_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <ctype.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define px_mkdir(p) _mkdir(p)
#else
#define px_mkdir(p) mkdir((p), 0777)
#endif

/* ------------------------------------------------------------------ */
/* small helpers                                                      */
/* ------------------------------------------------------------------ */

void pixeler_fx_default(PixelerFx *fx) {
    if (!fx) return;
    memset(fx, 0, sizeof(*fx));
    fx->pixel_size = 1;
}

void pixeler_options_default(PixelerOptions *opt) {
    memset(opt, 0, sizeof(*opt));
    opt->mode = PIXELER_MODE_RETRO;
    opt->levels = 4;
    opt->jpg_quality = 85;
    opt->dither_mode = PIXELER_DITHER_NONE;
    pixeler_fx_default(&opt->fx);
}

const char *pixeler_dither_mode_name(PixelerDither mode) {
    switch (mode) {
    case PIXELER_DITHER_FLOYD:    return "floyd";
    case PIXELER_DITHER_BAYER2:   return "bayer2";
    case PIXELER_DITHER_BAYER4:   return "bayer4";
    case PIXELER_DITHER_BAYER8:   return "bayer8";
    case PIXELER_DITHER_ATKINSON: return "atkinson";
    default:                      return "none";
    }
}

int pixeler_parse_dither_mode(const char *s, PixelerDither *out) {
    if (!s || !out) return 0;
    char low[32];
    size_t i = 0;
    while (s[i] && i < sizeof(low) - 1) {
        low[i] = (char)tolower((unsigned char)s[i]);
        i++;
    }
    low[i] = '\0';
    if (strcmp(low, "none") == 0 || strcmp(low, "off") == 0) { *out = PIXELER_DITHER_NONE; return 1; }
    if (strcmp(low, "floyd") == 0 || strcmp(low, "fs") == 0 || strcmp(low, "floyd-steinberg") == 0)
        { *out = PIXELER_DITHER_FLOYD; return 1; }
    if (strcmp(low, "bayer2") == 0 || strcmp(low, "2x2") == 0) { *out = PIXELER_DITHER_BAYER2; return 1; }
    if (strcmp(low, "bayer") == 0 || strcmp(low, "bayer4") == 0 || strcmp(low, "4x4") == 0 || strcmp(low, "ordered") == 0)
        { *out = PIXELER_DITHER_BAYER4; return 1; }
    if (strcmp(low, "bayer8") == 0 || strcmp(low, "8x8") == 0) { *out = PIXELER_DITHER_BAYER8; return 1; }
    if (strcmp(low, "atkinson") == 0 || strcmp(low, "mac") == 0) { *out = PIXELER_DITHER_ATKINSON; return 1; }
    return 0;
}

void pixeler_image_free(Image *img) {
    if (!img) return;
    if (img->px) free(img->px);
    memset(img, 0, sizeof(*img));
}

void pixeler_animation_free(Animation *anim) {
    if (!anim) return;
    if (anim->frames) {
        for (int i = 0; i < anim->count; i++) {
            if (anim->frames[i].px) free(anim->frames[i].px);
        }
        free(anim->frames);
    }
    if (anim->delays) free(anim->delays);
    memset(anim, 0, sizeof(*anim));
}

static void *px_alloc(size_t n) {
    if (n == 0) n = 1;
    return malloc(n);
}

int pixeler_ensure_parent_dirs(const char *path) {
    char tmp[1024];
    size_t len;
    if (!path) return 0;
    len = strlen(path);
    if (len >= sizeof(tmp)) return 0;
    memcpy(tmp, path, len + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char saved = *p;
            *p = '\0';
            size_t tlen = strlen(tmp);
            if (tlen > 0 && !(tlen == 2 && tmp[1] == ':')) {
                if (px_mkdir(tmp) != 0) {
                    struct stat st;
                    if (stat(tmp, &st) != 0) {
                        *p = saved;
                        return 0;
                    }
                }
            }
            *p = saved;
        }
    }
    return 1;
}

static const char *px_ext(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *base = path;
    if (slash && slash > base) base = slash + 1;
    if (bslash && bslash + 1 > base) base = bslash + 1;
    const char *dot = strrchr(base, '.');
    return dot ? dot : "";
}

static int px_ext_is(const char *path, const char *ext) {
    const char *e = px_ext(path);
    if (strlen(e) != strlen(ext)) return 0;
    for (size_t i = 0; e[i]; i++) {
        if (tolower((unsigned char)e[i]) != tolower((unsigned char)ext[i]))
            return 0;
    }
    return 1;
}

int pixeler_is_gif_path(const char *path) {
    return px_ext_is(path, ".gif");
}

/* ------------------------------------------------------------------ */
/* quantization LUT                                                   */
/* ------------------------------------------------------------------ */

void pixeler_make_lut(int levels, unsigned char lut[256]) {
    if (levels < 2) levels = 2;
    if (levels > 256) levels = 256;
    if (levels == 256) {
        for (int i = 0; i < 256; i++) lut[i] = (unsigned char)i;
        return;
    }
    double to_q = (double)(levels - 1) / 255.0;
    double from_q = 255.0 / (double)(levels - 1);
    for (int i = 0; i < 256; i++) {
        int q = (int)llround(i * to_q);
        int v = (int)llround(q * from_q);
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        lut[i] = (unsigned char)v;
    }
}

static void pixeler_quantize_lut_inplace(Image *img, int levels);

void pixeler_quantize_inplace(Image *img, int levels) {
    pixeler_quantize_lut_inplace(img, levels);
}

static void pixeler_quantize_lut_inplace(Image *img, int levels) {
    unsigned char lut[256];
    size_t npix;
    pixeler_make_lut(levels, lut);
    npix = (size_t)img->w * img->h;
    if (img->n == 4) {
        unsigned char *p = img->px;
        for (size_t i = 0; i < npix; i++, p += 4) {
            p[0] = lut[p[0]];
            p[1] = lut[p[1]];
            p[2] = lut[p[2]];
        }
    } else if (img->n == 3) {
        unsigned char *p = img->px;
        for (size_t i = 0; i < npix; i++, p += 3) {
            p[0] = lut[p[0]];
            p[1] = lut[p[1]];
            p[2] = lut[p[2]];
        }
    } else {
        for (size_t i = 0; i < npix; i++) {
            unsigned char *p = img->px + i * img->n;
            p[0] = lut[p[0]];
            if (img->n > 1) p[1] = lut[p[1]];
            if (img->n > 2) p[2] = lut[p[2]];
        }
    }
}

/* ------------------------------------------------------------------ */
/* custom palette & presets                                           */
/* ------------------------------------------------------------------ */

/* Classic NES 2C02 8-bit palette (54 distinct RGB colors). */
static const unsigned char PRESET_8BIT_NES[][3] = {
    {84, 84, 84},    {0, 30, 116},    {8, 16, 144},    {48, 0, 136},
    {68, 0, 100},    {92, 0, 48},     {84, 4, 0},      {60, 24, 0},
    {32, 42, 0},     {8, 58, 0},      {0, 64, 0},      {0, 60, 0},
    {0, 50, 60},     {0, 0, 0},
    {152, 150, 152}, {8, 76, 196},    {48, 50, 236},   {92, 30, 228},
    {136, 20, 176},  {160, 20, 100},  {152, 34, 32},   {120, 60, 0},
    {84, 90, 0},     {40, 114, 0},    {8, 124, 0},     {0, 118, 40},
    {0, 102, 120},
    {236, 238, 236}, {76, 154, 236},  {120, 124, 236}, {176, 98, 236},
    {228, 84, 236},  {236, 88, 180},  {236, 106, 100}, {212, 136, 32},
    {160, 170, 0},   {116, 196, 0},   {76, 208, 32},   {56, 204, 108},
    {56, 180, 204},  {60, 60, 60},
    {255, 255, 255}, {168, 204, 236}, {188, 188, 236}, {212, 178, 236},
    {236, 174, 236}, {236, 174, 212}, {236, 180, 176}, {228, 196, 144},
    {204, 210, 120}, {180, 222, 120}, {168, 226, 144}, {152, 226, 180},
    {160, 214, 228}
};

/* Balanced 16-bit retro console/arcade palette (32 colors). */
static const unsigned char PRESET_16BIT[][3] = {
    {0, 0, 0},       {28, 24, 38},    {64, 58, 79},    {112, 106, 125},
    {176, 172, 186}, {255, 255, 255}, {68, 24, 24},    {148, 36, 36},
    {224, 56, 48},   {248, 136, 64},  {248, 208, 72},  {248, 244, 168},
    {88, 48, 24},    {152, 88, 44},   {216, 148, 88},  {248, 208, 160},
    {20, 56, 36},    {36, 112, 56},   {72, 184, 72},   {160, 232, 112},
    {16, 64, 88},    {24, 120, 148},  {56, 200, 224},  {152, 240, 248},
    {24, 32, 96},    {40, 72, 184},   {88, 144, 248},  {168, 200, 255},
    {64, 24, 88},    {128, 48, 168},  {208, 88, 192},  {248, 168, 216}
};

/* Vibrant Game Boy Advance style palette (32 colors). */
static const unsigned char PRESET_GBA[][3] = {
    {16, 16, 24},    {48, 48, 64},    {96, 96, 112},   {152, 152, 168},
    {208, 216, 224}, {248, 248, 248}, {72, 24, 32},    {152, 32, 48},
    {232, 64, 64},   {248, 136, 80},  {248, 200, 56},  {248, 240, 136},
    {96, 56, 32},    {160, 104, 56},  {224, 168, 112}, {248, 216, 176},
    {16, 72, 48},    {32, 136, 72},   {80, 200, 88},   {168, 240, 128},
    {16, 80, 112},   {32, 144, 184},  {88, 208, 240},  {176, 240, 248},
    {24, 48, 128},   {48, 96, 216},   {112, 160, 248}, {184, 208, 248},
    {80, 32, 120},   {144, 64, 192},  {224, 104, 184}, {248, 176, 216}
};

/* Rich Super Nintendo (SNES) style palette (32 colors). */
static const unsigned char PRESET_SNES[][3] = {
    {12, 10, 18},    {42, 38, 56},    {88, 84, 102},   {142, 138, 156},
    {198, 196, 208}, {248, 246, 240}, {82, 26, 34},    {158, 42, 48},
    {228, 78, 62},   {244, 146, 74},  {248, 212, 92},  {248, 242, 176},
    {92, 54, 34},    {148, 92, 54},   {208, 148, 100}, {244, 202, 162},
    {28, 62, 38},    {52, 116, 58},   {98, 178, 76},   {176, 224, 124},
    {26, 68, 88},    {44, 122, 144},  {86, 186, 206},  {168, 228, 238},
    {34, 42, 104},   {62, 86, 178},   {114, 152, 232}, {184, 206, 248},
    {74, 34, 96},    {132, 62, 156},  {198, 106, 172}, {238, 174, 208}
};

static const unsigned char PRESET_BW[][3] = {
    {0, 0, 0}, {255, 255, 255}
};

static const unsigned char PRESET_GRAY4[][3] = {
    {0, 0, 0}, {85, 85, 85}, {170, 170, 170}, {255, 255, 255}
};

static const unsigned char PRESET_GAMEBOY[][3] = {
    {15, 56, 15}, {48, 98, 48}, {139, 172, 15}, {155, 188, 15}
};

static const unsigned char PRESET_SEPIA[][3] = {
    {46, 26, 15}, {110, 71, 43}, {184, 138, 94}, {242, 223, 196}
};

static const unsigned char PRESET_CGA[][3] = {
    {0, 0, 0}, {85, 255, 255}, {255, 85, 255}, {255, 255, 255}
};

static const unsigned char PRESET_VAPORWAVE[][3] = {
    {26, 16, 61}, {83, 43, 120}, {214, 64, 159},
    {255, 113, 206}, {1, 205, 254}, {255, 241, 250}
};

static const unsigned char PRESET_CYBERPUNK[][3] = {
    {13, 15, 24}, {35, 42, 66}, {0, 229, 255},
    {255, 42, 133}, {255, 212, 71}, {244, 247, 255}
};

static const unsigned char PRESET_PICO8[][3] = {
    {0, 0, 0}, {29, 43, 83}, {126, 37, 83}, {0, 135, 81},
    {171, 82, 54}, {95, 87, 79}, {194, 195, 199}, {255, 241, 232},
    {255, 0, 77}, {255, 163, 0}, {255, 236, 39}, {0, 228, 54},
    {41, 173, 255}, {131, 118, 156}, {255, 119, 168}, {255, 204, 170}
};

static const unsigned char PRESET_C64[][3] = {
    {0, 0, 0}, {255, 255, 255}, {136, 0, 0}, {170, 255, 238},
    {204, 68, 204}, {0, 204, 85}, {0, 0, 170}, {238, 238, 119},
    {221, 136, 85}, {102, 68, 0}, {255, 119, 119}, {51, 51, 51},
    {119, 119, 119}, {170, 255, 102}, {0, 136, 255}, {187, 187, 187}
};

static const unsigned char PRESET_ACID[][3] = {
    {0, 0, 0}, {216, 255, 42}
};

static const unsigned char PRESET_ACID4[][3] = {
    {6, 8, 2}, {68, 86, 12}, {150, 192, 24}, {218, 255, 48}
};

static const unsigned char PRESET_AMBER[][3] = {
    {14, 8, 0}, {255, 176, 0}
};

static const unsigned char PRESET_PHOSPHOR[][3] = {
    {0, 16, 0}, {51, 255, 102}
};

static const PixelerPreset G_PRESETS[] = {
    {"acid",      "Acid Lime (2)",     PRESET_ACID,      (int)(sizeof(PRESET_ACID) / 3)},
    {"acid4",     "Acid Ramp (4)",     PRESET_ACID4,     (int)(sizeof(PRESET_ACID4) / 3)},
    {"amber",     "Amber CRT (2)",     PRESET_AMBER,     (int)(sizeof(PRESET_AMBER) / 3)},
    {"phosphor",  "Phosphor CRT (2)",  PRESET_PHOSPHOR,  (int)(sizeof(PRESET_PHOSPHOR) / 3)},
    {"8bit",      "8-bit / NES (54)",  PRESET_8BIT_NES,  (int)(sizeof(PRESET_8BIT_NES) / 3)},
    {"16bit",     "16-bit (32)",       PRESET_16BIT,     (int)(sizeof(PRESET_16BIT) / 3)},
    {"gba",       "GBA (32)",          PRESET_GBA,       (int)(sizeof(PRESET_GBA) / 3)},
    {"snes",      "SNES (32)",         PRESET_SNES,      (int)(sizeof(PRESET_SNES) / 3)},
    {"gameboy",   "Game Boy (4)",      PRESET_GAMEBOY,   (int)(sizeof(PRESET_GAMEBOY) / 3)},
    {"pico8",     "Pico-8 (16)",       PRESET_PICO8,     (int)(sizeof(PRESET_PICO8) / 3)},
    {"c64",       "C64 (16)",          PRESET_C64,       (int)(sizeof(PRESET_C64) / 3)},
    {"cga",       "CGA Cyan/Mag (4)",  PRESET_CGA,       (int)(sizeof(PRESET_CGA) / 3)},
    {"bw",        "Black & White (2)", PRESET_BW,        (int)(sizeof(PRESET_BW) / 3)},
    {"gray4",     "Grayscale (4)",     PRESET_GRAY4,     (int)(sizeof(PRESET_GRAY4) / 3)},
    {"sepia",     "Sepia (4)",         PRESET_SEPIA,     (int)(sizeof(PRESET_SEPIA) / 3)},
    {"vaporwave", "Vaporwave (6)",     PRESET_VAPORWAVE, (int)(sizeof(PRESET_VAPORWAVE) / 3)},
    {"cyberpunk", "Cyberpunk (6)",     PRESET_CYBERPUNK, (int)(sizeof(PRESET_CYBERPUNK) / 3)}
};

static int px_stricmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

int pixeler_preset_count(void) {
    return (int)(sizeof(G_PRESETS) / sizeof(G_PRESETS[0]));
}

const PixelerPreset *pixeler_preset_get(int index) {
    if (index < 0 || index >= pixeler_preset_count()) return NULL;
    return &G_PRESETS[index];
}

int pixeler_preset_find(const char *id) {
    if (!id || !id[0]) return -1;
    int n = pixeler_preset_count();
    for (int i = 0; i < n; i++) {
        if (px_stricmp(G_PRESETS[i].id, id) == 0 ||
            px_stricmp(G_PRESETS[i].name, id) == 0) {
            return i;
        }
    }
    return -1;
}

void pixeler_palette_init(PixelerPalette *pal) {
    if (!pal) return;
    pal->colors = NULL;
    pal->count = 0;
    pal->cap = 0;
}

void pixeler_palette_free(PixelerPalette *pal) {
    if (!pal) return;
    free(pal->colors);
    pal->colors = NULL;
    pal->count = 0;
    pal->cap = 0;
}

void pixeler_palette_clear(PixelerPalette *pal) {
    if (!pal) return;
    pal->count = 0;
}

int pixeler_palette_contains(const PixelerPalette *pal, unsigned char r, unsigned char g, unsigned char b) {
    if (!pal) return -1;
    for (int i = 0; i < pal->count; i++) {
        if (pal->colors[i].rgb[0] == r &&
            pal->colors[i].rgb[1] == g &&
            pal->colors[i].rgb[2] == b) {
            return i;
        }
    }
    return -1;
}

int pixeler_palette_add(PixelerPalette *pal, unsigned char r, unsigned char g, unsigned char b) {
    if (!pal) return 0;
    if (pal->count >= pal->cap) {
        int ncap = pal->cap ? pal->cap * 2 : 16;
        PixelerColor *nc = (PixelerColor *)realloc(pal->colors, (size_t)ncap * sizeof(PixelerColor));
        if (!nc) return 0;
        pal->colors = nc;
        pal->cap = ncap;
    }
    pal->colors[pal->count].rgb[0] = r;
    pal->colors[pal->count].rgb[1] = g;
    pal->colors[pal->count].rgb[2] = b;
    pal->count++;
    return 1;
}

int pixeler_palette_set(PixelerPalette *pal, int index, unsigned char r, unsigned char g, unsigned char b) {
    if (!pal || index < 0 || index >= pal->count) return 0;
    pal->colors[index].rgb[0] = r;
    pal->colors[index].rgb[1] = g;
    pal->colors[index].rgb[2] = b;
    return 1;
}

void pixeler_palette_remove(PixelerPalette *pal, int index) {
    if (!pal || index < 0 || index >= pal->count) return;
    for (int i = index; i < pal->count - 1; i++) {
        pal->colors[i] = pal->colors[i + 1];
    }
    pal->count--;
}

int pixeler_palette_copy(PixelerPalette *dst, const PixelerPalette *src) {
    if (!dst) return 0;
    pixeler_palette_clear(dst);
    if (!src || src->count <= 0) return 1;
    for (int i = 0; i < src->count; i++) {
        if (!pixeler_palette_add(dst, src->colors[i].rgb[0],
                                 src->colors[i].rgb[1], src->colors[i].rgb[2])) {
            return 0;
        }
    }
    return 1;
}

int pixeler_palette_load_preset(PixelerPalette *pal, int preset_index) {
    const PixelerPreset *pr = pixeler_preset_get(preset_index);
    if (!pal || !pr) return 0;
    pixeler_palette_clear(pal);
    for (int i = 0; i < pr->count; i++) {
        if (!pixeler_palette_add(pal, pr->colors[i][0], pr->colors[i][1], pr->colors[i][2])) {
            return 0;
        }
    }
    return 1;
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int pixeler_parse_hex_color(const char *s, unsigned char rgb[3]) {
    if (!s || !rgb) return 0;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    if (*s == '#') s++;
    char buf[8];
    int len = 0;
    while (s[len] && s[len] != ' ' && s[len] != '\t' && s[len] != '\r' && s[len] != '\n' && s[len] != ',') {
        if (len >= 7) return 0;
        buf[len] = s[len];
        len++;
    }
    buf[len] = '\0';
    if (len == 3) {
        int r = hex_digit(buf[0]), g = hex_digit(buf[1]), b = hex_digit(buf[2]);
        if (r < 0 || g < 0 || b < 0) return 0;
        rgb[0] = (unsigned char)(r * 17);
        rgb[1] = (unsigned char)(g * 17);
        rgb[2] = (unsigned char)(b * 17);
        return 1;
    }
    if (len == 6) {
        int r1 = hex_digit(buf[0]), r2 = hex_digit(buf[1]);
        int g1 = hex_digit(buf[2]), g2 = hex_digit(buf[3]);
        int b1 = hex_digit(buf[4]), b2 = hex_digit(buf[5]);
        if (r1 < 0 || r2 < 0 || g1 < 0 || g2 < 0 || b1 < 0 || b2 < 0) return 0;
        rgb[0] = (unsigned char)((r1 << 4) | r2);
        rgb[1] = (unsigned char)((g1 << 4) | g2);
        rgb[2] = (unsigned char)((b1 << 4) | b2);
        return 1;
    }
    return 0;
}

/* Perceptual redmean weighted squared RGB distance (fast, integer-only). */
static long long color_dist_sq(int r1, int g1, int b1, int r2, int g2, int b2) {
    int rmean = (r1 + r2) >> 1;
    int dr = r1 - r2;
    int dg = g1 - g2;
    int db = b1 - b2;
    return (((512LL + rmean) * dr * dr) >> 8)
         + 4LL * dg * dg
         + (((767LL - rmean) * db * db) >> 8);
}

int pixeler_palette_find_nearest(const PixelerPalette *pal, unsigned char r, unsigned char g, unsigned char b) {
    if (!pal || pal->count <= 0) return -1;
    int best = 0;
    long long best_d = color_dist_sq(r, g, b,
                                     pal->colors[0].rgb[0],
                                     pal->colors[0].rgb[1],
                                     pal->colors[0].rgb[2]);
    if (best_d == 0) return 0;
    for (int i = 1; i < pal->count; i++) {
        long long d = color_dist_sq(r, g, b,
                                    pal->colors[i].rgb[0],
                                    pal->colors[i].rgb[1],
                                    pal->colors[i].rgb[2]);
        if (d < best_d) {
            best_d = d;
            best = i;
            if (best_d == 0) break;
        }
    }
    return best;
}

#define PAL_CACHE_SIZE 16384
typedef struct {
    unsigned int key; /* 0xFF000000 | (r<<16) | (g<<8) | b; 0 means empty */
    int index;
} PalCacheEntry;

static int find_nearest_cached(const PixelerPalette *pal, PalCacheEntry *cache,
                               unsigned char r, unsigned char g, unsigned char b) {
    unsigned int key = 0x01000000u | ((unsigned int)r << 16) | ((unsigned int)g << 8) | b;
    unsigned int slot = (((unsigned int)r * 73856093u) ^
                         ((unsigned int)g * 19349663u) ^
                         ((unsigned int)b * 83492791u)) & (PAL_CACHE_SIZE - 1);
    if (cache[slot].key == key) return cache[slot].index;
    int idx = pixeler_palette_find_nearest(pal, r, g, b);
    cache[slot].key = key;
    cache[slot].index = idx;
    return idx;
}

static int clamp_byte(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return v;
}

static const int BAYER2[2][2] = {
    {0, 2},
    {3, 1}
};

static const int BAYER4[4][4] = {
    { 0,  8,  2, 10},
    {12,  4, 14,  6},
    { 3, 11,  1,  9},
    {15,  7, 13,  5}
};

static const int BAYER8[8][8] = {
    { 0, 32,  8, 40,  2, 34, 10, 42},
    {48, 16, 56, 24, 50, 18, 58, 26},
    {12, 44,  4, 36, 14, 46,  6, 38},
    {60, 28, 52, 20, 62, 30, 54, 22},
    { 3, 35, 11, 43,  1, 33,  9, 41},
    {51, 19, 59, 27, 49, 17, 57, 25},
    {15, 47,  7, 39, 13, 45,  5, 37},
    {63, 31, 55, 23, 61, 29, 53, 21}
};

static int px_luma_rgb(unsigned char r, unsigned char g, unsigned char b) {
    return (r * 77 + g * 150 + b * 29) >> 8;
}

static int cmp_pal_luma(const void *a, const void *b) {
    const PixelerColor *ca = (const PixelerColor *)a;
    const PixelerColor *cb = (const PixelerColor *)b;
    int la = px_luma_rgb(ca->rgb[0], ca->rgb[1], ca->rgb[2]);
    int lb = px_luma_rgb(cb->rgb[0], cb->rgb[1], cb->rgb[2]);
    return la - lb;
}

static double bayer_norm(PixelerDither mode, int x, int y) {
    if (mode == PIXELER_DITHER_BAYER2) return (BAYER2[y & 1][x & 1] + 0.5) / 4.0;
    if (mode == PIXELER_DITHER_BAYER8) return (BAYER8[y & 7][x & 7] + 0.5) / 64.0;
    return (BAYER4[y & 3][x & 3] + 0.5) / 16.0;
}

static void quantize_atkinson(Image *img, const PixelerPalette *pal, PalCacheEntry *cache) {
    int w = img->w, h = img->h, n = img->n;
    /* Keep 3 rolling error rows (y, y+1, y+2) for Atkinson 1/8 diffusion. */
    size_t row_elems = (size_t)(w + 4) * 3;
    int *r0 = (int *)calloc(row_elems, sizeof(int));
    int *r1 = (int *)calloc(row_elems, sizeof(int));
    int *r2 = (int *)calloc(row_elems, sizeof(int));
    if (!r0 || !r1 || !r2) {
        free(r0); free(r1); free(r2);
        return;
    }
    for (int y = 0; y < h; y++) {
        memset(r2, 0, row_elems * sizeof(int));
        unsigned char *row = img->px + (size_t)y * w * n;
        for (int x = 0; x < w; x++) {
            unsigned char *p = row + (size_t)x * n;
            if (n == 4 && p[3] < 128) continue;
            int ep = (x + 2) * 3;
            int sr = clamp_byte((int)p[0] + r0[ep + 0] / 8);
            int sg = clamp_byte((int)p[1] + r0[ep + 1] / 8);
            int sb = clamp_byte((int)p[2] + r0[ep + 2] / 8);
            int idx = find_nearest_cached(pal, cache,
                                          (unsigned char)sr, (unsigned char)sg, (unsigned char)sb);
            int nr = pal->colors[idx].rgb[0];
            int ng = pal->colors[idx].rgb[1];
            int nb = pal->colors[idx].rgb[2];
            p[0] = (unsigned char)nr;
            p[1] = (unsigned char)ng;
            p[2] = (unsigned char)nb;
            /* Atkinson distributes 1/8 of error to 6 neighbors (6/8 total -> crisp high contrast). */
            int er = sr - nr, eg = sg - ng, eb = sb - nb;
            r0[ep + 3 + 0] += er; r0[ep + 3 + 1] += eg; r0[ep + 3 + 2] += eb;
            r0[ep + 6 + 0] += er; r0[ep + 6 + 1] += eg; r0[ep + 6 + 2] += eb;
            r1[ep - 3 + 0] += er; r1[ep - 3 + 1] += eg; r1[ep - 3 + 2] += eb;
            r1[ep + 0]     += er; r1[ep + 1]     += eg; r1[ep + 2]     += eb;
            r1[ep + 3 + 0] += er; r1[ep + 3 + 1] += eg; r1[ep + 3 + 2] += eb;
            r2[ep + 0]     += er; r2[ep + 1]     += eg; r2[ep + 2]     += eb;
        }
        int *tmp = r0; r0 = r1; r1 = r2; r2 = tmp;
    }
    free(r0); free(r1); free(r2);
}

static void quantize_bayer(Image *img, const PixelerPalette *pal, PalCacheEntry *cache,
                           PixelerDither mode, int duotone_lum) {
    int w = img->w, h = img->h, n = img->n;
    int is_ordered_ramp = duotone_lum || (pal->count == 2);

    if (is_ordered_ramp) {
        /* Sort palette dark -> light for exact cross-hatch / checkerboard ramp dithering. */
        PixelerColor *sorted = (PixelerColor *)malloc((size_t)pal->count * sizeof(PixelerColor));
        if (!sorted) return;
        memcpy(sorted, pal->colors, (size_t)pal->count * sizeof(PixelerColor));
        qsort(sorted, (size_t)pal->count, sizeof(PixelerColor), cmp_pal_luma);
        int max_i = pal->count - 1;
        for (int y = 0; y < h; y++) {
            unsigned char *row = img->px + (size_t)y * w * n;
            for (int x = 0; x < w; x++) {
                unsigned char *p = row + (size_t)x * n;
                if (n == 4 && p[3] < 128) continue;
                double l = (double)px_luma_rgb(p[0], p[1], p[2]) / 255.0;
                double t = bayer_norm(mode, x, y); /* 0..1 */
                int idx;
                if (pal->count == 2) {
                    idx = (l >= t) ? 1 : 0;
                } else {
                    double v = l * max_i;
                    int lo = (int)floor(v);
                    if (lo >= max_i) idx = max_i;
                    else idx = ((v - lo) >= t) ? (lo + 1) : lo;
                }
                if (idx < 0) idx = 0;
                if (idx > max_i) idx = max_i;
                p[0] = sorted[idx].rgb[0];
                p[1] = sorted[idx].rgb[1];
                p[2] = sorted[idx].rgb[2];
            }
        }
        free(sorted);
        return;
    }

    /* Multi-color RGB ordered Bayer dithering with balanced spread. */
    double spread = 255.0 / (double)(pal->count < 4 ? 2 : (pal->count < 16 ? 4 : 6));
    if (spread < 32.0) spread = 32.0;
    if (spread > 96.0) spread = 96.0;
    for (int y = 0; y < h; y++) {
        unsigned char *row = img->px + (size_t)y * w * n;
        for (int x = 0; x < w; x++) {
            unsigned char *p = row + (size_t)x * n;
            if (n == 4 && p[3] < 128) continue;
            int bias = (int)llround((bayer_norm(mode, x, y) - 0.5) * spread);
            unsigned char rr = (unsigned char)clamp_byte((int)p[0] + bias);
            unsigned char gg = (unsigned char)clamp_byte((int)p[1] + bias);
            unsigned char bb = (unsigned char)clamp_byte((int)p[2] + bias);
            int idx = find_nearest_cached(pal, cache, rr, gg, bb);
            p[0] = pal->colors[idx].rgb[0];
            p[1] = pal->colors[idx].rgb[1];
            p[2] = pal->colors[idx].rgb[2];
        }
    }
}

void pixeler_quantize_palette_mode_inplace(Image *img, const PixelerPalette *pal,
                                           PixelerDither mode, int duotone_lum) {
    if (!img || !img->px || !pal || pal->count <= 0) return;
    if (img->w <= 0 || img->h <= 0 || img->n < 3) return;

    if (mode == PIXELER_DITHER_BAYER2 || mode == PIXELER_DITHER_BAYER4 || mode == PIXELER_DITHER_BAYER8) {
        PalCacheEntry *cache = (PalCacheEntry *)calloc(PAL_CACHE_SIZE, sizeof(PalCacheEntry));
        if (cache) {
            quantize_bayer(img, pal, cache, mode, duotone_lum);
            free(cache);
            return;
        }
    }
    if (mode == PIXELER_DITHER_ATKINSON) {
        PalCacheEntry *cache = (PalCacheEntry *)calloc(PAL_CACHE_SIZE, sizeof(PalCacheEntry));
        if (cache) {
            quantize_atkinson(img, pal, cache);
            free(cache);
            return;
        }
    }
    if (duotone_lum && mode == PIXELER_DITHER_NONE) {
        PixelerColor *sorted = (PixelerColor *)malloc((size_t)pal->count * sizeof(PixelerColor));
        if (sorted) {
            memcpy(sorted, pal->colors, (size_t)pal->count * sizeof(PixelerColor));
            qsort(sorted, (size_t)pal->count, sizeof(PixelerColor), cmp_pal_luma);
            size_t np = (size_t)img->w * img->h;
            unsigned char *p = img->px;
            int max_i = pal->count - 1;
            for (size_t i = 0; i < np; i++, p += img->n) {
                if (img->n == 4 && p[3] < 128) continue;
                int l = px_luma_rgb(p[0], p[1], p[2]);
                int idx = (l * max_i + 127) / 255;
                p[0] = sorted[idx].rgb[0];
                p[1] = sorted[idx].rgb[1];
                p[2] = sorted[idx].rgb[2];
            }
            free(sorted);
            return;
        }
    }
    pixeler_quantize_palette_inplace(img, pal, mode == PIXELER_DITHER_FLOYD ? 1 : 0);
}

void pixeler_pixelate_inplace(Image *img, int pixel_size) {
    if (!img || !img->px || pixel_size <= 1 || img->n < 3) return;
    int w = img->w, h = img->h, n = img->n;
    for (int y = 0; y < h; y += pixel_size) {
        int y_end = y + pixel_size;
        if (y_end > h) y_end = h;
        for (int x = 0; x < w; x += pixel_size) {
            int x_end = x + pixel_size;
            if (x_end > w) x_end = w;
            /* Average block color for smooth chunky pixels before dithering. */
            unsigned long long rs = 0, gs = 0, bs = 0, cnt = 0;
            for (int yy = y; yy < y_end; yy++) {
                const unsigned char *p = img->px + ((size_t)yy * w + x) * n;
                for (int xx = x; xx < x_end; xx++, p += n) {
                    rs += p[0]; gs += p[1]; bs += p[2]; cnt++;
                }
            }
            if (!cnt) continue;
            unsigned char ar = (unsigned char)(rs / cnt);
            unsigned char ag = (unsigned char)(gs / cnt);
            unsigned char ab = (unsigned char)(bs / cnt);
            for (int yy = y; yy < y_end; yy++) {
                unsigned char *p = img->px + ((size_t)yy * w + x) * n;
                for (int xx = x; xx < x_end; xx++, p += n) {
                    p[0] = ar; p[1] = ag; p[2] = ab;
                }
            }
        }
    }
}

static unsigned int fx_hash(unsigned int x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static void apply_contrast_inplace(Image *img, int contrast) {
    if (!img || !img->px || contrast == 0 || img->n < 3) return;
    if (contrast < -100) contrast = -100;
    if (contrast > 100) contrast = 100;
    double c = (double)contrast * 2.55;
    double f = (259.0 * (c + 255.0)) / (255.0 * (259.0 - c));
    unsigned char lut[256];
    for (int i = 0; i < 256; i++) {
        lut[i] = (unsigned char)clamp_byte((int)llround(f * (i - 128) + 128));
    }
    size_t np = (size_t)img->w * img->h;
    unsigned char *p = img->px;
    for (size_t i = 0; i < np; i++, p += img->n) {
        p[0] = lut[p[0]];
        p[1] = lut[p[1]];
        p[2] = lut[p[2]];
    }
}

void pixeler_apply_fx_inplace(Image *img, const PixelerFx *fx, int frame_idx) {
    if (!img || !img->px || !fx || img->n < 3) return;
    int w = img->w, h = img->h, n = img->n;

    /* 1. Chromatic aberration (RGB horizontal shift) */
    if (fx->rgb_shift > 0) {
        int shift = fx->rgb_shift;
        if (shift > w / 2) shift = w / 2;
        size_t bytes = (size_t)w * h * n;
        unsigned char *copy = (unsigned char *)malloc(bytes);
        if (copy) {
            memcpy(copy, img->px, bytes);
            for (int y = 0; y < h; y++) {
                const unsigned char *srow = copy + (size_t)y * w * n;
                unsigned char *drow = img->px + (size_t)y * w * n;
                for (int x = 0; x < w; x++) {
                    int xr = x - shift; if (xr < 0) xr = 0;
                    int xb = x + shift; if (xb >= w) xb = w - 1;
                    drow[x * n + 0] = srow[xr * n + 0];
                    drow[x * n + 2] = srow[xb * n + 2];
                }
            }
            free(copy);
        }
    }

    /* 2. VHS Glitch: horizontal tear slices + subtle tracking bar */
    if (fx->glitch > 0) {
        int gstr = fx->glitch > 100 ? 100 : fx->glitch;
        size_t bytes = (size_t)w * h * n;
        unsigned char *copy = (unsigned char *)malloc(bytes);
        if (copy) {
            memcpy(copy, img->px, bytes);
            int max_tear = (w * gstr) / 900 + 2;
            int bar_y = (int)(fx_hash((unsigned int)(frame_idx * 919 + 41)) % (unsigned int)(h ? h : 1));
            int bar_h = 2 + (h * gstr) / 1400;
            for (int y = 0; y < h; y++) {
                unsigned int slice_h = fx_hash((unsigned int)((y / 6) * 2654435u + frame_idx * 7919u));
                int dx = 0;
                if ((int)(slice_h % 100u) < (gstr / 3 + 4)) {
                    dx = (int)(slice_h % (unsigned int)(max_tear * 2 + 1)) - max_tear;
                }
                int in_bar = (y >= bar_y && y < bar_y + bar_h);
                if (in_bar) dx += (int)(fx_hash((unsigned int)(y + frame_idx * 13)) % 11u) - 5;
                if (dx == 0 && !in_bar) continue;
                const unsigned char *srow = copy + (size_t)y * w * n;
                unsigned char *drow = img->px + (size_t)y * w * n;
                for (int x = 0; x < w; x++) {
                    int sx = x - dx;
                    while (sx < 0) sx += w;
                    while (sx >= w) sx -= w;
                    int r = srow[sx * n + 0];
                    int g = srow[sx * n + 1];
                    int b = srow[sx * n + 2];
                    if (in_bar) {
                        int noise = (int)(fx_hash((unsigned int)(x * 31 + y * 97 + frame_idx)) % 45u);
                        r = clamp_byte(r + noise + 18);
                        g = clamp_byte(g + noise + 18);
                        b = clamp_byte(b + noise + 28);
                    }
                    drow[x * n + 0] = (unsigned char)r;
                    drow[x * n + 1] = (unsigned char)g;
                    drow[x * n + 2] = (unsigned char)b;
                }
            }
            free(copy);
        }
    }

    /* 3. CRT Scanlines */
    if (fx->scanlines > 0) {
        int s = fx->scanlines > 100 ? 100 : fx->scanlines;
        int keep = 100 - (s * 55) / 100; /* at 100, odd lines keep 45% brightness */
        int step = fx->pixel_size > 1 ? fx->pixel_size : 2;
        for (int y = 0; y < h; y++) {
            if (((y / (step > 2 ? step / 2 : 1)) & 1) == 0) continue;
            unsigned char *p = img->px + (size_t)y * w * n;
            for (int x = 0; x < w; x++, p += n) {
                p[0] = (unsigned char)((p[0] * keep) / 100);
                p[1] = (unsigned char)((p[1] * keep) / 100);
                p[2] = (unsigned char)((p[2] * keep) / 100);
            }
        }
    }

    /* 4. Radial Vignette */
    if (fx->vignette > 0) {
        double vs = (double)(fx->vignette > 100 ? 100 : fx->vignette) / 100.0;
        double cx = (double)w * 0.5;
        double cy = (double)h * 0.5;
        double inv_r2 = 1.0 / (cx * cx + cy * cy + 1.0);
        for (int y = 0; y < h; y++) {
            double dy = (double)y - cy;
            unsigned char *p = img->px + (size_t)y * w * n;
            for (int x = 0; x < w; x++, p += n) {
                double dx = (double)x - cx;
                double d2 = (dx * dx + dy * dy) * inv_r2; /* 0..1 */
                double att = 1.0 - vs * d2 * d2 * 1.1;
                if (att < 0.15) att = 0.15;
                p[0] = (unsigned char)clamp_byte((int)llround(p[0] * att));
                p[1] = (unsigned char)clamp_byte((int)llround(p[1] * att));
                p[2] = (unsigned char)clamp_byte((int)llround(p[2] * att));
            }
        }
    }
}

void pixeler_quantize_palette_inplace(Image *img, const PixelerPalette *pal, int dither) {
    if (!img || !img->px || !pal || pal->count <= 0) return;
    if (img->w <= 0 || img->h <= 0 || img->n < 3) return;

    int w = img->w, h = img->h, n = img->n;
    PalCacheEntry *cache = (PalCacheEntry *)calloc(PAL_CACHE_SIZE, sizeof(PalCacheEntry));
    if (!cache) {
        /* fallback without cache */
        size_t npix = (size_t)w * h;
        for (size_t i = 0; i < npix; i++) {
            unsigned char *p = img->px + i * n;
            if (n == 4 && p[3] < 128) continue;
            int idx = pixeler_palette_find_nearest(pal, p[0], p[1], p[2]);
            p[0] = pal->colors[idx].rgb[0];
            p[1] = pal->colors[idx].rgb[1];
            p[2] = pal->colors[idx].rgb[2];
        }
        return;
    }

    if (!dither) {
        size_t npix = (size_t)w * h;
        unsigned char *p = img->px;
        for (size_t i = 0; i < npix; i++, p += n) {
            if (n == 4 && p[3] < 128) continue;
            int idx = find_nearest_cached(pal, cache, p[0], p[1], p[2]);
            p[0] = pal->colors[idx].rgb[0];
            p[1] = pal->colors[idx].rgb[1];
            p[2] = pal->colors[idx].rgb[2];
        }
        free(cache);
        return;
    }

    /* Floyd-Steinberg error diffusion using 2 rolling rows (fixed-point /16). */
    size_t row_elems = (size_t)(w + 2) * 3;
    int *cur_err = (int *)calloc(row_elems, sizeof(int));
    int *nxt_err = (int *)calloc(row_elems, sizeof(int));
    if (!cur_err || !nxt_err) {
        free(cur_err);
        free(nxt_err);
        free(cache);
        pixeler_quantize_palette_inplace(img, pal, 0);
        return;
    }

    for (int y = 0; y < h; y++) {
        memset(nxt_err, 0, row_elems * sizeof(int));
        unsigned char *row = img->px + (size_t)y * w * n;
        int serpentine = (y & 1);
        int x_start = serpentine ? w - 1 : 0;
        int x_end = serpentine ? -1 : w;
        int x_step = serpentine ? -1 : 1;

        for (int x = x_start; x != x_end; x += x_step) {
            unsigned char *p = row + (size_t)x * n;
            if (n == 4 && p[3] < 128) continue;

            int epos = (x + 1) * 3;
            int sr = clamp_byte((int)p[0] + (cur_err[epos + 0] / 16));
            int sg = clamp_byte((int)p[1] + (cur_err[epos + 1] / 16));
            int sb = clamp_byte((int)p[2] + (cur_err[epos + 2] / 16));

            int idx = find_nearest_cached(pal, cache,
                                          (unsigned char)sr,
                                          (unsigned char)sg,
                                          (unsigned char)sb);
            int nr = pal->colors[idx].rgb[0];
            int ng = pal->colors[idx].rgb[1];
            int nb = pal->colors[idx].rgb[2];

            p[0] = (unsigned char)nr;
            p[1] = (unsigned char)ng;
            p[2] = (unsigned char)nb;

            int er = sr - nr;
            int eg = sg - ng;
            int eb = sb - nb;

            int ep_fwd = (x + 1 + x_step) * 3;
            int ep_bwd = (x + 1 - x_step) * 3;

            cur_err[ep_fwd + 0] += er * 7;
            cur_err[ep_fwd + 1] += eg * 7;
            cur_err[ep_fwd + 2] += eb * 7;

            nxt_err[ep_bwd + 0] += er * 3;
            nxt_err[ep_bwd + 1] += eg * 3;
            nxt_err[ep_bwd + 2] += eb * 3;

            nxt_err[epos + 0] += er * 5;
            nxt_err[epos + 1] += eg * 5;
            nxt_err[epos + 2] += eb * 5;

            nxt_err[ep_fwd + 0] += er;
            nxt_err[ep_fwd + 1] += eg;
            nxt_err[ep_fwd + 2] += eb;
        }

        int *tmp = cur_err;
        cur_err = nxt_err;
        nxt_err = tmp;
    }

    free(cur_err);
    free(nxt_err);
    free(cache);
}

/* ------------------------------------------------------------------ */
/* GIF decoding                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    const unsigned char *data;
    size_t len;
    size_t pos;
} PxReader;

static int rd_u8(PxReader *r, unsigned char *v) {
    if (r->pos >= r->len) return 0;
    *v = r->data[r->pos++];
    return 1;
}

static int rd_u16(PxReader *r, int *v) {
    unsigned char a, b;
    if (!rd_u8(r, &a) || !rd_u8(r, &b)) return 0;
    *v = (int)a | ((int)b << 8);
    return 1;
}

static int rd_skip(PxReader *r, size_t n) {
    if (n > r->len || r->pos > r->len - n) return 0;
    r->pos += n;
    return 1;
}

static int skip_subblocks(PxReader *r) {
    for (;;) {
        unsigned char n;
        if (!rd_u8(r, &n)) return 0;
        if (n == 0) return 1;
        if (!rd_skip(r, n)) return 0;
    }
}

static int read_subblocks(PxReader *r, unsigned char **out, size_t *out_len) {
    size_t cap = 256, len = 0;
    unsigned char *buf = (unsigned char *)malloc(cap);
    if (!buf) return 0;
    for (;;) {
        unsigned char n;
        if (!rd_u8(r, &n)) { free(buf); return 0; }
        if (n == 0) break;
        if (!rd_skip(r, n)) { free(buf); return 0; }
        const unsigned char *chunk = r->data + r->pos - n;
        if (len + n > cap) {
            while (cap < len + n) cap *= 2;
            unsigned char *nb = (unsigned char *)realloc(buf, cap);
            if (!nb) { free(buf); return 0; }
            buf = nb;
        }
        memcpy(buf + len, chunk, n);
        len += n;
    }
    *out = buf;
    *out_len = len;
    return 1;
}

/* LZW decode for GIF. out must have out_count bytes. */
static int gif_lzw_decode(const unsigned char *data, size_t len, int min_code,
                          unsigned char *out, size_t out_count) {
    int prefix[4096];
    unsigned char suffix[4096];
    unsigned char stack[4096];
    int clear, end, code_size, next, prev, first;
    size_t bitpos = 0, op = 0;

    if (min_code < 2 || min_code > 8) return 0;
    clear = 1 << min_code;
    end = clear + 1;
    code_size = min_code + 1;
    next = end + 1;
    prev = -1;
    first = 0;

    while (op < out_count) {
        int code = 0;
        if (bitpos + (size_t)code_size > len * 8) break;
        for (int i = 0; i < code_size; i++) {
            size_t bp = bitpos + (size_t)i;
            if (data[bp >> 3] & (1u << (bp & 7))) code |= 1 << i;
        }
        bitpos += (size_t)code_size;

        if (code == clear) {
            code_size = min_code + 1;
            next = end + 1;
            prev = -1;
            continue;
        }
        if (code == end) break;
        if (code > next) return 0;

        int c = code;
        int sp = 0;
        if (c == next) {
            if (prev < 0) return 0;
            stack[sp++] = (unsigned char)first;
            c = prev;
        }
        int guard = 0;
        while (c >= clear) {
            if (c >= 4096 || ++guard > 4096) return 0;
            if (sp >= 4096) return 0;
            stack[sp++] = suffix[c];
            c = prefix[c];
        }
        first = c;
        if (sp >= 4096) return 0;
        stack[sp++] = (unsigned char)first;

        while (sp > 0 && op < out_count) out[op++] = stack[--sp];

        if (prev >= 0 && next < 4096) {
            prefix[next] = prev;
            suffix[next] = (unsigned char)first;
            next++;
            if (next == (1 << code_size) && code_size < 12) code_size++;
        }
        prev = code;
    }
    return 1;
}

static void deinterlace(const unsigned char *src, unsigned char *dst, int w, int h) {
    static const int starts[4] = {0, 4, 2, 1};
    static const int steps[4] = {8, 8, 4, 2};
    int row = 0;
    for (int pass = 0; pass < 4; pass++) {
        for (int y = starts[pass]; y < h && row < h; y += steps[pass], row++) {
            memcpy(dst + (size_t)y * w, src + (size_t)row * w, (size_t)w);
        }
    }
}

static void clear_canvas_rect(unsigned char *canvas, int w, int h,
                              int x, int y, int rw, int rh,
                              const unsigned char rgb[3], int opaque) {
    if (x < 0) { rw += x; x = 0; }
    if (y < 0) { rh += y; y = 0; }
    if (x + rw > w) rw = w - x;
    if (y + rh > h) rh = h - y;
    if (rw <= 0 || rh <= 0) return;
    for (int yy = y; yy < y + rh; yy++) {
        unsigned char *p = canvas + ((size_t)yy * w + x) * 4;
        for (int xx = 0; xx < rw; xx++, p += 4) {
            if (opaque) {
                p[0] = rgb[0]; p[1] = rgb[1]; p[2] = rgb[2]; p[3] = 255;
            } else {
                p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0;
            }
        }
    }
}

static int gif_decode(const unsigned char *data, size_t len, Animation *anim) {
    PxReader r;
    int w, h, loop = -1, has_loop = 0;
    unsigned char packed, bgidx, aspect;
    unsigned char gct[256 * 3];
    int gct_count = 0;
    unsigned char bg[3] = {0, 0, 0};
    int has_bg = 0;
    unsigned char *canvas = NULL, *saved = NULL;
    Image *frames = NULL;
    int *delays = NULL;
    int count = 0, cap = 0;
    int disposal = 0, delay_cs = 0, trans = -1;
    int prev_disposal = 0, prev_has_trans = 0;
    int prev_x = 0, prev_y = 0, prev_w = 0, prev_h = 0;
    int ok = 0;

    memset(anim, 0, sizeof(*anim));
    if (len < 13) return 0;
    if (memcmp(data, "GIF87a", 6) != 0 && memcmp(data, "GIF89a", 6) != 0)
        return 0;

    r.data = data; r.len = len; r.pos = 6;
    if (!rd_u16(&r, &w) || !rd_u16(&r, &h) ||
        !rd_u8(&r, &packed) || !rd_u8(&r, &bgidx) || !rd_u8(&r, &aspect))
        return 0;
    if (w <= 0 || h <= 0 || w > 20000 || h > 20000) return 0;

    if (packed & 0x80) {
        int sz = 1 << ((packed & 7) + 1);
        if (r.pos + (size_t)sz * 3 > len) return 0;
        memcpy(gct, data + r.pos, (size_t)sz * 3);
        r.pos += (size_t)sz * 3;
        gct_count = sz;
        if (bgidx < sz) {
            bg[0] = gct[bgidx * 3 + 0];
            bg[1] = gct[bgidx * 3 + 1];
            bg[2] = gct[bgidx * 3 + 2];
            has_bg = 1;
        }
    }

    canvas = (unsigned char *)malloc((size_t)w * h * 4);
    if (!canvas) goto cleanup;
    if (has_bg) {
        unsigned char *p = canvas;
        for (size_t i = 0; i < (size_t)w * h; i++, p += 4) {
            p[0] = bg[0]; p[1] = bg[1]; p[2] = bg[2]; p[3] = 255;
        }
    } else {
        memset(canvas, 0, (size_t)w * h * 4);
    }

    for (;;) {
        unsigned char intro;
        if (!rd_u8(&r, &intro)) break;
        if (intro == 0x3B) break;

        if (intro == 0x21) {
            unsigned char label;
            if (!rd_u8(&r, &label)) break;
            if (label == 0xF9) {
                unsigned char bsz, p = 0, dlo = 0, dhi = 0, ti = 0;
                if (!rd_u8(&r, &bsz)) break;
                if (bsz >= 4) {
                    if (!rd_u8(&r, &p) || !rd_u8(&r, &dlo) ||
                        !rd_u8(&r, &dhi) || !rd_u8(&r, &ti)) break;
                    if (bsz > 4 && !rd_skip(&r, bsz - 4)) break;
                    disposal = (p >> 2) & 7;
                    delay_cs = (int)dlo | ((int)dhi << 8);
                    trans = (p & 1) ? (int)ti : -1;
                } else if (bsz > 0 && !rd_skip(&r, bsz)) break;
                if (!skip_subblocks(&r)) break;
            } else if (label == 0xFF) {
                unsigned char bsz;
                char app[12];
                memset(app, 0, sizeof(app));
                if (!rd_u8(&r, &bsz)) break;
                if (bsz > 0) {
                    if (r.pos + bsz > len) break;
                    size_t cp = bsz < 11 ? bsz : 11;
                    memcpy(app, data + r.pos, cp);
                    if (!rd_skip(&r, bsz)) break;
                }
                for (;;) {
                    unsigned char n;
                    if (!rd_u8(&r, &n)) break;
                    if (n == 0) break;
                    if (r.pos + n > len) { r.pos = len; break; }
                    if ((strncmp(app, "NETSCAPE2.0", 11) == 0 ||
                         strncmp(app, "ANIMEXTS1.0", 11) == 0) &&
                        n >= 3 && data[r.pos] == 1) {
                        loop = (int)data[r.pos + 1] | ((int)data[r.pos + 2] << 8);
                        has_loop = 1;
                    }
                    if (!rd_skip(&r, n)) break;
                }
            } else {
                unsigned char bsz;
                if (!rd_u8(&r, &bsz)) break;
                if (bsz > 0 && !rd_skip(&r, bsz)) break;
                if (!skip_subblocks(&r)) break;
            }
        } else if (intro == 0x2C) {
            int fx, fy, fw, fh;
            unsigned char ipacked;
            unsigned char lct[256 * 3];
            int lct_count = 0;
            unsigned char min_code;
            unsigned char *sub = NULL, *idx = NULL, *ordered = NULL;
            size_t sublen = 0, npix;
            const unsigned char *pal;
            int pal_count;

            if (count > 0) {
                if (prev_disposal == 2) {
                    clear_canvas_rect(canvas, w, h, prev_x, prev_y, prev_w, prev_h,
                                      bg, (!prev_has_trans && has_bg) ? 1 : 0);
                } else if (prev_disposal == 3 && saved) {
                    memcpy(canvas, saved, (size_t)w * h * 4);
                }
            }

            if (!rd_u16(&r, &fx) || !rd_u16(&r, &fy) ||
                !rd_u16(&r, &fw) || !rd_u16(&r, &fh) ||
                !rd_u8(&r, &ipacked)) break;
            if (fw <= 0 || fh <= 0 || fw > 20000 || fh > 20000) break;

            if (ipacked & 0x80) {
                int sz = 1 << ((ipacked & 7) + 1);
                if (r.pos + (size_t)sz * 3 > len) break;
                memcpy(lct, data + r.pos, (size_t)sz * 3);
                r.pos += (size_t)sz * 3;
                lct_count = sz;
            }

            if (!rd_u8(&r, &min_code)) break;
            if (!read_subblocks(&r, &sub, &sublen)) break;

            npix = (size_t)fw * fh;
            idx = (unsigned char *)calloc(npix ? npix : 1, 1);
            if (!idx) { free(sub); break; }
            if (!gif_lzw_decode(sub, sublen, min_code, idx, npix)) {
                free(sub); free(idx); break;
            }
            free(sub);

            if (ipacked & 0x40) {
                ordered = (unsigned char *)malloc(npix ? npix : 1);
                if (!ordered) { free(idx); break; }
                deinterlace(idx, ordered, fw, fh);
                free(idx);
                idx = ordered;
            }

            if (disposal == 3) {
                unsigned char *ns = (unsigned char *)realloc(saved, (size_t)w * h * 4);
                if (ns) {
                    saved = ns;
                    memcpy(saved, canvas, (size_t)w * h * 4);
                }
            }

            pal = lct_count ? lct : gct;
            pal_count = lct_count ? lct_count : gct_count;
            for (int row = 0; row < fh; row++) {
                int cy = fy + row;
                if (cy < 0 || cy >= h) continue;
                unsigned char *crow = canvas + (size_t)cy * w * 4;
                for (int col = 0; col < fw; col++) {
                    int cx = fx + col;
                    int index;
                    if (cx < 0 || cx >= w) continue;
                    index = idx[(size_t)row * fw + col];
                    if (index == trans || index >= pal_count) continue;
                    unsigned char *d = crow + (size_t)cx * 4;
                    d[0] = pal[index * 3 + 0];
                    d[1] = pal[index * 3 + 1];
                    d[2] = pal[index * 3 + 2];
                    d[3] = 255;
                }
            }
            free(idx);

            if (count == cap) {
                int ncap = cap ? cap * 2 : 8;
                Image *nf = (Image *)realloc(frames, (size_t)ncap * sizeof(Image));
                if (!nf) break;
                frames = nf;
                int *nd = (int *)realloc(delays, (size_t)ncap * sizeof(int));
                if (!nd) break;
                delays = nd;
                cap = ncap;
            }
            frames[count].w = w;
            frames[count].h = h;
            frames[count].n = 4;
            frames[count].px = (unsigned char *)malloc((size_t)w * h * 4);
            if (!frames[count].px) break;
            memcpy(frames[count].px, canvas, (size_t)w * h * 4);
            delays[count] = delay_cs * 10;
            count++;

            prev_disposal = disposal;
            prev_has_trans = (trans >= 0);
            prev_x = fx; prev_y = fy; prev_w = fw; prev_h = fh;
            disposal = 0; delay_cs = 0; trans = -1;
        } else {
            break;
        }
    }

    if (count > 0) {
        anim->frames = frames;
        anim->count = count;
        anim->w = w;
        anim->h = h;
        anim->delays = delays;
        anim->loop = has_loop ? loop : -1;
        frames = NULL;
        delays = NULL;
        ok = 1;
    }

cleanup:
    free(canvas);
    free(saved);
    if (frames) {
        for (int i = 0; i < count; i++) free(frames[i].px);
        free(frames);
    }
    free(delays);
    return ok;
}

/* ------------------------------------------------------------------ */
/* loading                                                            */
/* ------------------------------------------------------------------ */

int pixeler_load_animation(const char *path, Animation *anim) {
    FILE *f;
    unsigned char *buf;
    long fsz;
    size_t len;
    int is_gif;

    memset(anim, 0, sizeof(*anim));
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    fsz = ftell(f);
    if (fsz <= 0) { fclose(f); return 0; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    buf = (unsigned char *)malloc((size_t)fsz);
    if (!buf) { fclose(f); return 0; }
    len = fread(buf, 1, (size_t)fsz, f);
    fclose(f);
    if (len == 0) { free(buf); return 0; }

    is_gif = len >= 6 && (memcmp(buf, "GIF87a", 6) == 0 ||
                          memcmp(buf, "GIF89a", 6) == 0);
    if (is_gif) {
        if (gif_decode(buf, len, anim)) {
            free(buf);
            return 1;
        }
        pixeler_animation_free(anim);
    }

    {
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load_from_memory(buf, (int)len, &w, &h, &n, 4);
        free(buf);
        if (!px) return 0;
        anim->frames = (Image *)calloc(1, sizeof(Image));
        anim->delays = (int *)calloc(1, sizeof(int));
        if (!anim->frames || !anim->delays) {
            free(px);
            free(anim->frames);
            free(anim->delays);
            memset(anim, 0, sizeof(*anim));
            return 0;
        }
        anim->frames[0].w = w;
        anim->frames[0].h = h;
        anim->frames[0].n = 4;
        anim->frames[0].px = px;
        anim->delays[0] = 100;
        anim->count = 1;
        anim->w = w;
        anim->h = h;
        anim->loop = -1;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* resizing                                                           */
/* ------------------------------------------------------------------ */

static int resize_nearest(const Image *src, Image *dst, int dw, int dh) {
    int n = src->n;
    unsigned char *out = (unsigned char *)px_alloc((size_t)dw * dh * n);
    int *xmap = (int *)malloc((size_t)dw * sizeof(int));
    int *ymap = (int *)malloc((size_t)dh * sizeof(int));
    if (!out || !xmap || !ymap) {
        free(out); free(xmap); free(ymap);
        return 0;
    }
    for (int x = 0; x < dw; x++) xmap[x] = (int)((long long)x * src->w / dw);
    for (int y = 0; y < dh; y++) ymap[y] = (int)((long long)y * src->h / dh);

    for (int y = 0; y < dh; y++) {
        const unsigned char *srow = src->px + (size_t)ymap[y] * src->w * n;
        unsigned char *drow = out + (size_t)y * dw * n;
        for (int x = 0; x < dw; x++) {
            memcpy(drow + (size_t)x * n, srow + (size_t)xmap[x] * n, (size_t)n);
        }
    }
    free(xmap);
    free(ymap);
    dst->w = dw; dst->h = dh; dst->n = n; dst->px = out;
    return 1;
}

/* Box-filter downscale, alpha-weighted for RGBA. */
static int resize_box(const Image *src, Image *dst, int dw, int dh) {
    int n = src->n;
    unsigned char *out = (unsigned char *)px_alloc((size_t)dw * dh * n);
    if (!out) return 0;
    for (int dy = 0; dy < dh; dy++) {
        int y0 = (int)((long long)dy * src->h / dh);
        int y1 = (int)((long long)(dy + 1) * src->h / dh);
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > src->h) y1 = src->h;
        for (int dx = 0; dx < dw; dx++) {
            int x0 = (int)((long long)dx * src->w / dw);
            int x1 = (int)((long long)(dx + 1) * src->w / dw);
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > src->w) x1 = src->w;
            unsigned long long r = 0, g = 0, b = 0, a = 0, cnt = 0;
            for (int y = y0; y < y1; y++) {
                const unsigned char *p = src->px + ((size_t)y * src->w + x0) * n;
                for (int x = x0; x < x1; x++, p += n) {
                    unsigned int alpha = (n == 4) ? p[3] : 255;
                    r += (unsigned int)p[0] * alpha;
                    if (n > 1) g += (unsigned int)p[1] * alpha;
                    if (n > 2) b += (unsigned int)p[2] * alpha;
                    a += alpha;
                    cnt++;
                }
            }
            unsigned char *d = out + ((size_t)dy * dw + dx) * n;
            if (n == 4) {
                if (a == 0) { d[0] = d[1] = d[2] = d[3] = 0; }
                else {
                    d[0] = (unsigned char)((r + a / 2) / a);
                    d[1] = (unsigned char)((g + a / 2) / a);
                    d[2] = (unsigned char)((b + a / 2) / a);
                    d[3] = (unsigned char)((a + cnt / 2) / cnt);
                }
            } else {
                if (a == 0) { d[0] = d[1] = d[2] = 0; }
                else {
                    d[0] = (unsigned char)((r + a / 2) / a);
                    if (n > 1) d[1] = (unsigned char)((g + a / 2) / a);
                    if (n > 2) d[2] = (unsigned char)((b + a / 2) / a);
                }
            }
        }
    }
    dst->w = dw; dst->h = dh; dst->n = n; dst->px = out;
    return 1;
}

static int resize_image(const Image *src, Image *dst, int dw, int dh, int nearest) {
    if (dw == src->w && dh == src->h) {
        size_t bytes = (size_t)src->w * src->h * src->n;
        unsigned char *copy = (unsigned char *)px_alloc(bytes);
        if (!copy) return 0;
        memcpy(copy, src->px, bytes);
        dst->w = src->w; dst->h = src->h; dst->n = src->n; dst->px = copy;
        return 1;
    }
    if (nearest) return resize_nearest(src, dst, dw, dh);
    return resize_box(src, dst, dw, dh);
}

/* ------------------------------------------------------------------ */
/* processing                                                         */
/* ------------------------------------------------------------------ */

void pixeler_target_size(int sw, int sh, const PixelerOptions *opt, int *dw, int *dh) {
    int w = sw, h = sh;
    if (sw <= 0 || sh <= 0) { *dw = 1; *dh = 1; return; }
    if (opt->width > 0 && opt->height > 0) {
        w = opt->width; h = opt->height;
    } else if (opt->width > 0) {
        w = opt->width;
        h = (int)llround((double)sh * w / sw);
    } else if (opt->height > 0) {
        h = opt->height;
        w = (int)llround((double)sw * h / sh);
    } else if (opt->scale > 0) {
        w = (int)llround(sw * opt->scale);
        h = (int)llround(sh * opt->scale);
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    *dw = w; *dh = h;
}

static int process_frame(const Image *src, Image *dst, const PixelerOptions *opt,
                         int dw, int dh, int frame_idx) {
    int rc = 0;
    int use_pal = opt->use_palette && opt->palette && opt->palette->count > 0;
    PixelerDither dmode = opt->dither_mode;
    if (dmode == PIXELER_DITHER_NONE && opt->dither) dmode = PIXELER_DITHER_FLOYD;

    if (opt->mode == PIXELER_MODE_DOWNSCALE) {
        rc = resize_image(src, dst, dw, dh, opt->nearest);
    } else if (opt->mode == PIXELER_MODE_COLORS) {
        size_t bytes = (size_t)src->w * src->h * src->n;
        dst->px = (unsigned char *)px_alloc(bytes);
        if (dst->px) {
            memcpy(dst->px, src->px, bytes);
            dst->w = src->w; dst->h = src->h; dst->n = src->n;
            if (opt->fx.contrast != 0) apply_contrast_inplace(dst, opt->fx.contrast);
            if (opt->fx.pixel_size > 1) pixeler_pixelate_inplace(dst, opt->fx.pixel_size);
            if (use_pal)
                pixeler_quantize_palette_mode_inplace(dst, opt->palette, dmode, opt->fx.duotone_lum);
            else if (!opt->use_palette)
                pixeler_quantize_inplace(dst, opt->levels);
            rc = 1;
        }
    } else { /* RETRO: nearest resize + quantize */
        if (resize_image(src, dst, dw, dh, 1)) {
            if (opt->fx.contrast != 0) apply_contrast_inplace(dst, opt->fx.contrast);
            if (opt->fx.pixel_size > 1) pixeler_pixelate_inplace(dst, opt->fx.pixel_size);
            if (use_pal)
                pixeler_quantize_palette_mode_inplace(dst, opt->palette, dmode, opt->fx.duotone_lum);
            else if (!opt->use_palette)
                pixeler_quantize_inplace(dst, opt->levels);
            rc = 1;
        }
    }
    if (rc) {
        if (opt->mode == PIXELER_MODE_DOWNSCALE) {
            if (opt->fx.contrast != 0) apply_contrast_inplace(dst, opt->fx.contrast);
            if (opt->fx.pixel_size > 1) pixeler_pixelate_inplace(dst, opt->fx.pixel_size);
        }
        pixeler_apply_fx_inplace(dst, &opt->fx, frame_idx);
    } else {
        memset(dst, 0, sizeof(*dst));
    }
    return rc;
}

int pixeler_process_animation(const Animation *src, Animation *dst, const PixelerOptions *opt) {
    int dw, dh;
    memset(dst, 0, sizeof(*dst));
    if (!src || src->count <= 0 || !src->frames) return 0;
    if (opt->mode == PIXELER_MODE_COLORS) {
        dw = src->w; dh = src->h;
    } else {
        pixeler_target_size(src->w, src->h, opt, &dw, &dh);
    }

    dst->frames = (Image *)calloc((size_t)src->count, sizeof(Image));
    dst->delays = (int *)malloc((size_t)src->count * sizeof(int));
    if (!dst->frames || !dst->delays) {
        pixeler_animation_free(dst);
        return 0;
    }
    dst->count = src->count;
    dst->w = dw;
    dst->h = dh;
    dst->loop = src->loop;
    if (src->delays) memcpy(dst->delays, src->delays, (size_t)src->count * sizeof(int));

    for (int i = 0; i < src->count; i++) {
        if (!process_frame(&src->frames[i], &dst->frames[i], opt, dw, dh, i)) {
            pixeler_animation_free(dst);
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* GIF encoding                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    FILE *f;
    unsigned char block[255];
    int block_len;
    unsigned int bitbuf;
    int bitcnt;
    int error;
} GifOut;

static void go_byte(GifOut *g, unsigned char b) {
    if (g->block_len == 255) {
        fputc(255, g->f);
        if (fwrite(g->block, 1, 255, g->f) != 255) g->error = 1;
        g->block_len = 0;
    }
    g->block[g->block_len++] = b;
}

static void go_code(GifOut *g, int code, int bits) {
    g->bitbuf |= (unsigned int)code << g->bitcnt;
    g->bitcnt += bits;
    while (g->bitcnt >= 8) {
        go_byte(g, (unsigned char)(g->bitbuf & 0xFF));
        g->bitbuf >>= 8;
        g->bitcnt -= 8;
    }
}

static void go_flush(GifOut *g) {
    if (g->bitcnt > 0) {
        go_byte(g, (unsigned char)(g->bitbuf & 0xFF));
        g->bitbuf = 0;
        g->bitcnt = 0;
    }
    if (g->block_len > 0) {
        fputc(g->block_len, g->f);
        if (fwrite(g->block, 1, (size_t)g->block_len, g->f) != (size_t)g->block_len)
            g->error = 1;
        g->block_len = 0;
    }
    fputc(0, g->f);
}

static void go_u16(GifOut *g, int v) {
    if (v < 0) v = 0;
    if (v > 65535) v = 65535;
    fputc(v & 0xFF, g->f);
    fputc((v >> 8) & 0xFF, g->f);
}

#define LZW_HASH 8192

static int hash_find(const int *keys, const int *vals, int key) {
    unsigned h = (((unsigned)key * 2654435761u) >> 19) & (LZW_HASH - 1);
    while (keys[h] != -1) {
        if (keys[h] == key) return vals[h];
        h = (h + 1) & (LZW_HASH - 1);
    }
    return -1;
}

static void hash_add(int *keys, int *vals, int key, int val) {
    unsigned h = (((unsigned)key * 2654435761u) >> 19) & (LZW_HASH - 1);
    while (keys[h] != -1) h = (h + 1) & (LZW_HASH - 1);
    keys[h] = key;
    vals[h] = val;
}

static void lzw_encode(GifOut *g, const unsigned char *indices, size_t count, int min_code) {
    int keys[LZW_HASH], vals[LZW_HASH];
    int clear = 1 << min_code;
    int end = clear + 1;
    int code_size = min_code + 1;
    int next = end + 1;
    memset(keys, 0xFF, sizeof(keys));
    go_code(g, clear, code_size); /* clear */
    if (count == 0) {
        go_code(g, end, code_size);
        go_flush(g);
        return;
    }
    int cur = indices[0];
    for (size_t i = 1; i < count; i++) {
        int c = indices[i];
        int key = (cur << 8) | c;
        int found = hash_find(keys, vals, key);
        if (found >= 0) {
            cur = found;
        } else {
            go_code(g, cur, code_size);
            if (next < 4096) {
                hash_add(keys, vals, key, next);
                next++;
                if (next > (1 << code_size) && code_size < 12) code_size++;
            } else {
                go_code(g, clear, code_size);
                memset(keys, 0xFF, sizeof(keys));
                code_size = min_code + 1;
                next = end + 1;
            }
            cur = c;
        }
    }
    go_code(g, cur, code_size);
    go_code(g, end, code_size);
    go_flush(g);
}

typedef struct {
    unsigned int rgb;
    unsigned int count;
} FreqEntry;

static int cmp_freq_desc(const void *a, const void *b) {
    const FreqEntry *fa = (const FreqEntry *)a;
    const FreqEntry *fb = (const FreqEntry *)b;
    if (fa->count < fb->count) return 1;
    if (fa->count > fb->count) return -1;
    return 0;
}

/* Build up to max_colors table from the most frequent opaque RGB values in anim. */
static int build_top_colors_table(const Animation *anim, int max_colors,
                                  unsigned char pal_out[256 * 3]) {
    size_t cap = 4096, used = 0;
    FreqEntry *ht = (FreqEntry *)calloc(cap, sizeof(FreqEntry));
    if (!ht) return 0;

    for (int fi = 0; fi < anim->count; fi++) {
        const Image *im = &anim->frames[fi];
        size_t np = (size_t)im->w * im->h;
        for (size_t k = 0; k < np; k++) {
            const unsigned char *p = im->px + k * im->n;
            if (im->n == 4 && p[3] < 128) continue;
            unsigned int key = 0x01000000u |
                               ((unsigned int)p[0] << 16) |
                               ((unsigned int)(im->n > 1 ? p[1] : 0) << 8) |
                               (unsigned int)(im->n > 2 ? p[2] : 0);
            if (used * 2 >= cap) {
                size_t ncap = cap * 2;
                FreqEntry *nht = (FreqEntry *)calloc(ncap, sizeof(FreqEntry));
                if (!nht) break;
                for (size_t s = 0; s < cap; s++) {
                    if (ht[s].rgb) {
                        size_t h = ((ht[s].rgb * 2654435761u) >> 12) & (ncap - 1);
                        while (nht[h].rgb) h = (h + 1) & (ncap - 1);
                        nht[h] = ht[s];
                    }
                }
                free(ht);
                ht = nht;
                cap = ncap;
            }
            size_t h = ((key * 2654435761u) >> 12) & (cap - 1);
            while (ht[h].rgb && ht[h].rgb != key) h = (h + 1) & (cap - 1);
            if (!ht[h].rgb) { ht[h].rgb = key; ht[h].count = 1; used++; }
            else ht[h].count++;
        }
    }

    FreqEntry *list = (FreqEntry *)malloc((used ? used : 1) * sizeof(FreqEntry));
    int nout = 0;
    if (list && used > 0) {
        size_t m = 0;
        for (size_t s = 0; s < cap; s++) {
            if (ht[s].rgb) list[m++] = ht[s];
        }
        qsort(list, m, sizeof(FreqEntry), cmp_freq_desc);
        nout = (int)m < max_colors ? (int)m : max_colors;
        for (int i = 0; i < nout; i++) {
            unsigned int rgb = list[i].rgb;
            pal_out[i * 3 + 0] = (unsigned char)((rgb >> 16) & 0xFF);
            pal_out[i * 3 + 1] = (unsigned char)((rgb >> 8) & 0xFF);
            pal_out[i * 3 + 2] = (unsigned char)(rgb & 0xFF);
        }
    }
    free(list);
    free(ht);
    return nout;
}

static int gif_write(const char *path, const Animation *anim, int levels,
                     const PixelerPalette *custom_pal) {
    FILE *f;
    GifOut g;
    unsigned char pal[256 * 3];
    unsigned char to_q[256];
    unsigned char qval[8];
    int use_custom = (custom_pal && custom_pal->count > 0);
    PixelerPalette gif_pal;
    int ncolors, has_trans = 0, total, bits = 1, table_size = 2, min_code = 2;
    int w, h;
    PalCacheEntry *cache = NULL;

    pixeler_palette_init(&gif_pal);
    if (!anim || anim->count <= 0 || !anim->frames) return 0;
    w = anim->w; h = anim->h;
    if (w <= 0 || h <= 0) return 0;

    for (int i = 0; i < anim->count && !has_trans; i++) {
        const Image *im = &anim->frames[i];
        if (im->n == 4) {
            size_t np = (size_t)im->w * im->h;
            for (size_t k = 0; k < np; k++) {
                if (im->px[k * 4 + 3] < 128) { has_trans = 1; break; }
            }
        }
    }

    memset(pal, 0, sizeof(pal));
    if (use_custom) {
        int max_opaque = has_trans ? 255 : 256;
        if (custom_pal->count <= max_opaque) {
            ncolors = custom_pal->count;
            for (int i = 0; i < ncolors; i++) {
                pal[i * 3 + 0] = custom_pal->colors[i].rgb[0];
                pal[i * 3 + 1] = custom_pal->colors[i].rgb[1];
                pal[i * 3 + 2] = custom_pal->colors[i].rgb[2];
                pixeler_palette_add(&gif_pal, pal[i * 3 + 0], pal[i * 3 + 1], pal[i * 3 + 2]);
            }
        } else {
            ncolors = build_top_colors_table(anim, max_opaque, pal);
            if (ncolors <= 0) {
                ncolors = max_opaque;
                for (int i = 0; i < ncolors; i++) {
                    pal[i * 3 + 0] = custom_pal->colors[i].rgb[0];
                    pal[i * 3 + 1] = custom_pal->colors[i].rgb[1];
                    pal[i * 3 + 2] = custom_pal->colors[i].rgb[2];
                }
            }
            for (int i = 0; i < ncolors; i++) {
                pixeler_palette_add(&gif_pal, pal[i * 3 + 0], pal[i * 3 + 1], pal[i * 3 + 2]);
            }
        }
        cache = (PalCacheEntry *)calloc(PAL_CACHE_SIZE, sizeof(PalCacheEntry));
    } else {
        if (levels < 2) levels = 2;
        if (levels > 6) levels = 6; /* 6^3 + 1 transparent = 217 <= 256 */
        ncolors = levels * levels * levels;
        for (int i = 0; i < 256; i++) {
            int q = (int)llround((double)i * (levels - 1) / 255.0);
            if (q < 0) q = 0;
            if (q > levels - 1) q = levels - 1;
            to_q[i] = (unsigned char)q;
        }
        for (int q = 0; q < levels; q++) {
            int v = (int)llround((double)q * 255.0 / (levels - 1));
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            qval[q] = (unsigned char)v;
        }
        for (int r = 0; r < levels; r++) {
            for (int gg = 0; gg < levels; gg++) {
                for (int b = 0; b < levels; b++) {
                    int idx = (r * levels + gg) * levels + b;
                    pal[idx * 3 + 0] = qval[r];
                    pal[idx * 3 + 1] = qval[gg];
                    pal[idx * 3 + 2] = qval[b];
                }
            }
        }
    }

    total = ncolors + (has_trans ? 1 : 0);
    bits = 1; table_size = 2;
    while (table_size < total) { table_size <<= 1; bits++; }
    if (bits > 8) { bits = 8; table_size = 256; }
    min_code = bits < 2 ? 2 : bits;

    if (!pixeler_ensure_parent_dirs(path)) {
        free(cache);
        pixeler_palette_free(&gif_pal);
        return 0;
    }
    f = fopen(path, "wb");
    if (!f) {
        free(cache);
        pixeler_palette_free(&gif_pal);
        return 0;
    }

    memset(&g, 0, sizeof(g));
    g.f = f;

    fwrite("GIF89a", 1, 6, f);
    go_u16(&g, w);
    go_u16(&g, h);
    fputc(0x80 | (7 << 4) | (bits - 1), f);
    fputc(0, f); /* background index */
    fputc(0, f); /* aspect */
    if (fwrite(pal, 1, (size_t)table_size * 3, f) != (size_t)table_size * 3)
        g.error = 1;

    if (anim->count > 1 && anim->loop >= 0) {
        fwrite("\x21\xFF\x0BNETSCAPE2.0\x03\x01", 1, 16, f);
        go_u16(&g, anim->loop);
        fputc(0, f);
    }

    for (int fi = 0; fi < anim->count && !g.error; fi++) {
        const Image *im = &anim->frames[fi];
        int delay_cs = 0;
        unsigned char *indices = (unsigned char *)malloc((size_t)w * h);
        if (!indices) { g.error = 1; break; }
        if (anim->delays && anim->delays[fi] > 0) {
            delay_cs = (anim->delays[fi] + 5) / 10;
            if (delay_cs < 1) delay_cs = 1;
            if (delay_cs > 65535) delay_cs = 65535;
        } else if (anim->count > 1) {
            delay_cs = 4;
        } else {
            delay_cs = 10;
        }

        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                int sx = x * im->w / w;
                int sy = y * im->h / h;
                if (sx >= im->w) sx = im->w - 1;
                if (sy >= im->h) sy = im->h - 1;
                const unsigned char *p = im->px + ((size_t)sy * im->w + sx) * im->n;
                unsigned char index;
                if (has_trans && im->n == 4 && p[3] < 128) {
                    index = (unsigned char)(ncolors);
                } else if (use_custom) {
                    unsigned char r = p[0];
                    unsigned char gg = im->n > 1 ? p[1] : 0;
                    unsigned char b = im->n > 2 ? p[2] : 0;
                    int idx = cache ? find_nearest_cached(&gif_pal, cache, r, gg, b)
                                    : pixeler_palette_find_nearest(&gif_pal, r, gg, b);
                    index = (unsigned char)(idx < 0 ? 0 : idx);
                } else {
                    int qr = to_q[p[0]];
                    int qg = to_q[im->n > 1 ? p[1] : 0];
                    int qb = to_q[im->n > 2 ? p[2] : 0];
                    index = (unsigned char)((qr * levels + qg) * levels + qb);
                }
                indices[(size_t)y * w + x] = index;
            }
        }

        /* Graphic control extension: disposal 1 (leave in place) */
        fputc(0x21, f); fputc(0xF9, f); fputc(0x04, f);
        fputc(0x04 | (has_trans ? 1 : 0), f);
        go_u16(&g, delay_cs);
        fputc(has_trans ? ncolors : 0, f);
        fputc(0, f);

        /* Image descriptor */
        fputc(0x2C, f);
        go_u16(&g, 0);
        go_u16(&g, 0);
        go_u16(&g, w);
        go_u16(&g, h);
        fputc(0, f); /* no local table, not interlaced */

        fputc(min_code, f); /* min code size */
        lzw_encode(&g, indices, (size_t)w * h, min_code);
        free(indices);
    }

    fputc(0x3B, f);
    if (ferror(f)) g.error = 1;
    fclose(f);
    free(cache);
    pixeler_palette_free(&gif_pal);
    return !g.error;
}

/* ------------------------------------------------------------------ */
/* saving                                                             */
/* ------------------------------------------------------------------ */

int pixeler_save_animation_ex(const char *path, const Animation *anim, int levels,
                              const PixelerPalette *pal, int jpg_quality) {
    if (!anim || anim->count <= 0 || !anim->frames) return 0;
    if (pixeler_is_gif_path(path)) {
        return gif_write(path, anim, levels, pal);
    }
    return pixeler_save_frame_ex(path, &anim->frames[0], levels, pal, jpg_quality);
}

int pixeler_save_animation(const char *path, const Animation *anim, int levels, int jpg_quality) {
    return pixeler_save_animation_ex(path, anim, levels, NULL, jpg_quality);
}

int pixeler_save_frame_ex(const char *path, const Image *img, int levels,
                          const PixelerPalette *pal, int jpg_quality) {
    int ok = 0;
    if (!img || !img->px) return 0;
    if (pixeler_is_gif_path(path)) {
        Animation a;
        int delays[1];
        memset(&a, 0, sizeof(a));
        delays[0] = 100;
        a.frames = (Image *)img;
        a.count = 1;
        a.w = img->w;
        a.h = img->h;
        a.delays = delays;
        a.loop = -1;
        return gif_write(path, &a, levels, pal);
    }
    if (!pixeler_ensure_parent_dirs(path)) return 0;
    if (px_ext_is(path, ".jpg") || px_ext_is(path, ".jpeg")) {
        unsigned char *rgb = NULL;
        int n = img->n;
        if (n == 4) {
            size_t np = (size_t)img->w * img->h;
            rgb = (unsigned char *)malloc(np * 3);
            if (!rgb) return 0;
            for (size_t i = 0; i < np; i++) {
                rgb[i * 3 + 0] = img->px[i * 4 + 0];
                rgb[i * 3 + 1] = img->px[i * 4 + 1];
                rgb[i * 3 + 2] = img->px[i * 4 + 2];
            }
            ok = stbi_write_jpg(path, img->w, img->h, 3, rgb,
                                jpg_quality > 0 ? jpg_quality : 85);
            free(rgb);
        } else {
            ok = stbi_write_jpg(path, img->w, img->h, n, img->px,
                                jpg_quality > 0 ? jpg_quality : 85);
        }
        return ok;
    }
    if (px_ext_is(path, ".bmp")) {
        ok = stbi_write_bmp(path, img->w, img->h, img->n, img->px);
    } else if (px_ext_is(path, ".tga")) {
        ok = stbi_write_tga(path, img->w, img->h, img->n, img->px);
    } else {
        ok = stbi_write_png(path, img->w, img->h, img->n, img->px,
                            img->w * img->n);
    }
    (void)levels;
    return ok;
}

int pixeler_save_frame(const char *path, const Image *img, int levels, int jpg_quality) {
    return pixeler_save_frame_ex(path, img, levels, NULL, jpg_quality);
}

/* ------------------------------------------------------------------ */
/* standalone offline HTML5 CRT player export                         */
/* ------------------------------------------------------------------ */

typedef struct {
    unsigned char *data;
    size_t len;
    size_t cap;
} MemBuf;

static void png_mem_cb(void *ctx, void *data, int size) {
    MemBuf *mb = (MemBuf *)ctx;
    if (!mb || !data || size <= 0) return;
    size_t sz = (size_t)size;
    if (mb->len + sz > mb->cap) {
        size_t ncap = mb->cap ? mb->cap * 2 : 8192;
        while (ncap < mb->len + sz) ncap *= 2;
        unsigned char *nd = (unsigned char *)realloc(mb->data, ncap);
        if (!nd) return;
        mb->data = nd;
        mb->cap = ncap;
    }
    memcpy(mb->data + mb->len, data, sz);
    mb->len += sz;
}

static void write_base64(FILE *f, const unsigned char *in, size_t len) {
    static const char B64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < len; i += 3) {
        unsigned int a = in[i];
        unsigned int b = (i + 1 < len) ? in[i + 1] : 0;
        unsigned int c = (i + 2 < len) ? in[i + 2] : 0;
        unsigned int t = (a << 16) | (b << 8) | c;
        fputc(B64[(t >> 18) & 63], f);
        fputc(B64[(t >> 12) & 63], f);
        fputc((i + 1 < len) ? B64[(t >> 6) & 63] : '=', f);
        fputc((i + 2 < len) ? B64[t & 63] : '=', f);
    }
}

static void write_html_escaped(FILE *f, const char *s) {
    if (!s) return;
    for (; *s; s++) {
        if (*s == '&') fputs("&amp;", f);
        else if (*s == '<') fputs("&lt;", f);
        else if (*s == '>') fputs("&gt;", f);
        else if (*s == '"') fputs("&quot;", f);
        else fputc(*s, f);
    }
}

int pixeler_export_html(const char *path, const Animation *anim, const char *title,
                        const PixelerFx *fx, const char *palette_name) {
    if (!path || !anim || anim->count <= 0 || !anim->frames) return 0;
    if (!pixeler_ensure_parent_dirs(path)) return 0;
    FILE *f = fopen(path, "wb");
    if (!f) return 0;

    int init_crt = (fx && fx->scanlines > 0) ? 1 : 0;
    const char *safe_title = (title && title[0]) ? title : "Pixeler CRT Player";
    const char *safe_pal = (palette_name && palette_name[0]) ? palette_name : "full";

    fputs("<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
          "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
          "<title>", f);
    write_html_escaped(f, safe_title);
    fputs("</title><style>"
          "*{box-sizing:border-box}"
          "body{margin:0;min-height:100vh;display:flex;flex-direction:column;align-items:center;"
          "justify-content:center;background:#0a0b0e;color:#e6e8ec;font-family:ui-monospace,Consolas,monospace;padding:24px}"
          ".bezel{position:relative;padding:18px;border-radius:20px;background:linear-gradient(145deg,#22252d,#101216);"
          "box-shadow:0 28px 80px rgba(0,0,0,.75),inset 0 2px 0 rgba(255,255,255,.08)}"
          ".screen{position:relative;overflow:hidden;border-radius:12px;background:#000;line-height:0;"
          "box-shadow:inset 0 0 40px rgba(0,0,0,.9)}"
          ".screen img{display:block;max-width:min(86vw,960px);max-height:70vh;width:auto;height:auto;"
          "image-rendering:pixelated;image-rendering:crisp-edges}"
          ".crt .screen::after{content:\"\";position:absolute;inset:0;pointer-events:none;"
          "background:repeating-linear-gradient(to bottom,rgba(0,0,0,0) 0px,rgba(0,0,0,0) 2px,rgba(0,0,0,.38) 3px,rgba(0,0,0,.38) 4px)}"
          ".glow .screen img{filter:contrast(1.08) saturate(1.12) drop-shadow(0 0 10px rgba(180,255,140,.22))}"
          ".vignette::before{content:\"\";position:absolute;inset:0;pointer-events:none;"
          "background:radial-gradient(ellipse at center,transparent 55%,rgba(0,0,0,.62) 100%)}"
          ".hud{display:flex;flex-wrap:wrap;gap:10px;align-items:center;justify-content:center;"
          "margin-top:16px;font-size:13px}"
          "button{background:#1d2129;color:#eef1f6;border:1px solid #353c49;border-radius:8px;"
          "padding:7px 14px;font:inherit;cursor:pointer}"
          "button:hover{background:#29303c}"
          "button.on{border-color:#d8ff2a;color:#d8ff2a}"
          "input[type=range]{accent-color:#d8ff2a;cursor:pointer}"
          ".meta{margin-top:10px;color:#8a91a0;font-size:12px}"
          "</style></head><body class=\"", f);
    if (init_crt) fputs("crt glow", f);
    fputs("\"><div class=\"bezel\"><div class=\"screen vignette\">"
          "<img id=\"v\" alt=\"frame\"></div></div>"
          "<div class=\"hud\">"
          "<button id=\"play\">Pause</button>"
          "<input id=\"scrub\" type=\"range\" min=\"0\" max=\"", f);
    fprintf(f, "%d", anim->count > 1 ? anim->count - 1 : 0);
    fputs("\" value=\"0\">"
          "<label>Speed <input id=\"spd\" type=\"range\" min=\"0.25\" max=\"3\" step=\"0.25\" value=\"1\"></label>"
          "<button id=\"bcrt\" class=\"", f);
    if (init_crt) fputs("on", f);
    fputs("\">CRT</button>"
          "<button id=\"bglow\" class=\"", f);
    if (init_crt) fputs("on", f);
    fputs("\">Glow</button>"
          "</div><div class=\"meta\" id=\"meta\">", f);
    write_html_escaped(f, safe_title);
    fprintf(f, " | %dx%d | %d frame%s | palette: ",
            anim->w, anim->h, anim->count, anim->count == 1 ? "" : "s");
    write_html_escaped(f, safe_pal);
    fputs("</div><script>\nconst F=[\n", f);

    for (int i = 0; i < anim->count; i++) {
        MemBuf mb;
        memset(&mb, 0, sizeof(mb));
        const Image *im = &anim->frames[i];
        stbi_write_png_to_func(png_mem_cb, &mb, im->w, im->h, im->n, im->px, im->w * im->n);
        fputs("\"data:image/png;base64,", f);
        if (mb.data && mb.len > 0) write_base64(f, mb.data, mb.len);
        fputs(i + 1 < anim->count ? "\",\n" : "\"\n", f);
        free(mb.data);
    }

    fputs("];\nconst D=[", f);
    for (int i = 0; i < anim->count; i++) {
        int d = (anim->delays && anim->delays[i] > 0) ? anim->delays[i] : 100;
        if (d < 16) d = 16;
        fprintf(f, "%d%s", d, i + 1 < anim->count ? "," : "");
    }
    fputs("];\n"
          "let i=0,playing=F.length>1,spd=1,t=null;"
          "const img=document.getElementById('v'),sc=document.getElementById('scrub'),"
          "pb=document.getElementById('play'),sb=document.getElementById('spd'),"
          "bc=document.getElementById('bcrt'),bg=document.getElementById('bglow');"
          "function show(k){i=(k+F.length)%F.length;img.src=F[i];sc.value=i;}"
          "function tick(){if(!playing)return;show(i+1);t=setTimeout(tick,Math.max(16,D[i]/spd));}"
          "function restart(){clearTimeout(t);if(playing)t=setTimeout(tick,Math.max(16,D[i]/spd));}"
          "pb.onclick=()=>{playing=!playing;pb.textContent=playing?'Pause':'Play';restart();};"
          "if(F.length<=1){pb.disabled=true;pb.textContent='Static';sc.disabled=true;}"
          "sc.oninput=()=>{show(+sc.value);restart();};"
          "sb.oninput=()=>{spd=+sb.value;restart();};"
          "bc.onclick=()=>{const on=document.body.classList.toggle('crt');bc.classList.toggle('on',on);};"
          "bg.onclick=()=>{const on=document.body.classList.toggle('glow');bg.classList.toggle('on',on);};"
          "show(0);restart();"
          "</script></body></html>\n", f);

    int err = ferror(f);
    fclose(f);
    return !err;
}
