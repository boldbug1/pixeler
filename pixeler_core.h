/* pixeler_core.h - shared image/animation pipeline for CLI and GUI. */
#ifndef PIXELER_CORE_H
#define PIXELER_CORE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int w, h, n;      /* n = channels (3=RGB, 4=RGBA) */
    unsigned char *px;
} Image;

typedef struct {
    Image *frames;    /* count frames, all w x h */
    int count;
    int w, h;
    int *delays;      /* milliseconds per frame */
    int loop;         /* 0 = forever, -1 = play once, >0 = repeats */
} Animation;

typedef struct {
    unsigned char rgb[3];
} PixelerColor;

typedef struct {
    PixelerColor *colors;
    int count;
    int cap;
} PixelerPalette;

typedef struct {
    const char *id;   /* CLI/short identifier, e.g. "gameboy" */
    const char *name; /* Display name, e.g. "Game Boy (4)" */
    const unsigned char (*colors)[3];
    int count;
} PixelerPreset;

typedef enum {
    PIXELER_DITHER_NONE = 0,
    PIXELER_DITHER_FLOYD = 1,
    PIXELER_DITHER_BAYER2 = 2,
    PIXELER_DITHER_BAYER4 = 3,
    PIXELER_DITHER_BAYER8 = 4,
    PIXELER_DITHER_ATKINSON = 5
} PixelerDither;

typedef struct {
    int scanlines;   /* 0..100 strength */
    int vignette;    /* 0..100 strength */
    int rgb_shift;   /* 0..32 px horizontal chromatic aberration */
    int glitch;      /* 0..100 VHS tear/jitter/bar strength */
    int contrast;    /* -100..100 contrast boost */
    int pixel_size;  /* >= 1 chunky pixel magnification */
    int duotone_lum; /* 1 = map luminance directly through ordered palette */
} PixelerFx;

typedef enum {
    PIXELER_MODE_DOWNSCALE = 0,
    PIXELER_MODE_COLORS = 1,
    PIXELER_MODE_RETRO = 2
} PixelerMode;

typedef struct {
    PixelerMode mode;
    double scale;     /* > 0 scales by factor */
    int width;        /* > 0 forces width */
    int height;       /* > 0 forces height */
    int levels;       /* color levels per channel (2..256); GIF output caps at 6 */
    int nearest;      /* 1 = nearest-neighbor, 0 = smooth box filter */
    int frame;        /* frame used by single-frame outputs */
    int jpg_quality;
    int use_palette;  /* 1 = map pixels to custom palette */
    const PixelerPalette *palette; /* borrowed pointer; may be NULL */
    int dither;       /* 1 = Floyd-Steinberg (legacy flag; used if dither_mode==NONE) */
    PixelerDither dither_mode; /* NONE/FLOYD/BAYER2/BAYER4/BAYER8/ATKINSON */
    PixelerFx fx;     /* optional CRT/VHS/glitch/contrast post-processing */
} PixelerOptions;

void pixeler_options_default(PixelerOptions *opt);
void pixeler_fx_default(PixelerFx *fx);
int pixeler_parse_dither_mode(const char *s, PixelerDither *out);
const char *pixeler_dither_mode_name(PixelerDither mode);

void pixeler_palette_init(PixelerPalette *pal);
void pixeler_palette_free(PixelerPalette *pal);
void pixeler_palette_clear(PixelerPalette *pal);
int pixeler_palette_add(PixelerPalette *pal, unsigned char r, unsigned char g, unsigned char b);
int pixeler_palette_contains(const PixelerPalette *pal, unsigned char r, unsigned char g, unsigned char b);
int pixeler_palette_set(PixelerPalette *pal, int index, unsigned char r, unsigned char g, unsigned char b);
void pixeler_palette_remove(PixelerPalette *pal, int index);
int pixeler_palette_copy(PixelerPalette *dst, const PixelerPalette *src);
int pixeler_palette_load_preset(PixelerPalette *pal, int preset_index);
int pixeler_palette_find_nearest(const PixelerPalette *pal, unsigned char r, unsigned char g, unsigned char b);
int pixeler_parse_hex_color(const char *s, unsigned char rgb[3]);

int pixeler_preset_count(void);
const PixelerPreset *pixeler_preset_get(int index);
int pixeler_preset_find(const char *id);

int pixeler_load_animation(const char *path, Animation *anim);
int pixeler_process_animation(const Animation *src, Animation *dst, const PixelerOptions *opt);
int pixeler_save_animation(const char *path, const Animation *anim, int levels, int jpg_quality);
int pixeler_save_animation_ex(const char *path, const Animation *anim, int levels,
                              const PixelerPalette *pal, int jpg_quality);
int pixeler_save_frame(const char *path, const Image *img, int levels, int jpg_quality);
int pixeler_save_frame_ex(const char *path, const Image *img, int levels,
                          const PixelerPalette *pal, int jpg_quality);
int pixeler_export_html(const char *path, const Animation *anim, const char *title,
                        const PixelerFx *fx, const char *palette_name);
int pixeler_is_gif_path(const char *path);

void pixeler_target_size(int sw, int sh, const PixelerOptions *opt, int *dw, int *dh);
void pixeler_quantize_inplace(Image *img, int levels);
void pixeler_quantize_palette_inplace(Image *img, const PixelerPalette *pal, int dither);
void pixeler_quantize_palette_mode_inplace(Image *img, const PixelerPalette *pal,
                                           PixelerDither mode, int duotone_lum);
void pixeler_apply_fx_inplace(Image *img, const PixelerFx *fx, int frame_idx);
void pixeler_pixelate_inplace(Image *img, int pixel_size);
void pixeler_make_lut(int levels, unsigned char lut[256]);

void pixeler_image_free(Image *img);
void pixeler_animation_free(Animation *anim);
int pixeler_ensure_parent_dirs(const char *path);

#ifdef __cplusplus
}
#endif

#endif
