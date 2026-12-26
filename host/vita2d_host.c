/* vita2d en PC: apunta cada dibujo en una lista que host/render.py convierte en PNG. */
#include "advances.h"
#include "sim.h"
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>
struct vita2d_font { int id; }; struct vita2d_pgf { int id; };
typedef struct { char path[64]; int w, h; unsigned char *px; } Tex;
static int nfont;
#define O(...) do { if (sim_out) fprintf(sim_out, __VA_ARGS__); } while (0)
int vita2d_init(void) { return 0; } int vita2d_init_advanced(unsigned s) { (void)s; return 0; } int vita2d_fini(void) { return 0; }
void vita2d_set_clear_color(unsigned c) { (void)c; } void vita2d_clear_screen(void) {} void vita2d_start_drawing(void) {} void vita2d_end_drawing(void) {}
void vita2d_start_drawing_advanced(vita2d_texture *t, unsigned f) { (void)t; (void)f; } int vita2d_common_dialog_update(void) { return 0; }
void vita2d_swap_buffers(void) { sim_frame_done(); } void vita2d_wait_rendering_done(void) {}
void vita2d_set_vblank_wait(int e) { (void)e; }
void vita2d_enable_clipping(void) { O("K\t1\n"); } void vita2d_disable_clipping(void) { O("K\t0\n"); } void vita2d_set_clip_rectangle(int a, int b, int c, int d) { O("Q\t%d\t%d\t%d\t%d\n", a, b, c, d); }
void vita2d_draw_rectangle(float x, float y, float w, float h, unsigned c) { O("R\t%.2f\t%.2f\t%.2f\t%.2f\t%u\n", x, y, w, h, c); }
void vita2d_draw_fill_circle(float x, float y, float r, unsigned c) { O("C\t%.2f\t%.2f\t%.2f\t%u\n", x, y, r, c); }
void vita2d_draw_line(float a, float b, float c, float d, unsigned k) { O("L\t%.2f\t%.2f\t%.2f\t%.2f\t%u\n", a, b, c, d, k); }
void *vita2d_pool_memalign(unsigned n, unsigned a) { (void)a; static __thread char pool[1 << 16]; return n < sizeof pool ? pool : NULL; }
void vita2d_draw_array(SceGxmPrimitiveType m, const vita2d_color_vertex *v, size_t n) { (void)m; if (n == 4) O("G\t%.2f\t%.2f\t%.2f\t%.2f\t%u\t%u\t%u\t%u\n", v[0].x, v[0].y, v[3].x - v[0].x, v[3].y - v[0].y, v[0].color, v[1].color, v[2].color, v[3].color); }
static int width(int f, float size, const char *s) {
    float w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p;) { unsigned c = *p++; if (c >= 0xC0) { c &= c >= 0xF0 ? 7 : c >= 0xE0 ? 15 : 31; while ((*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F); } if (f < 2 && c < 384 && size < 52) { w += ADVPX[f][(int)size][c]; continue; } w += (c < 384 ? ADV[f][c] : c >= 0x2E80 ? 2048 : 1200) * size / 2048.f; }
    return (int)(w + .5f);
}
vita2d_font *vita2d_load_font_mem(const void *b, unsigned n) { (void)b; vita2d_font *f = malloc(sizeof *f); f->id = n == NUNITO_BOLD_SIZE; nfont++; return f; }
vita2d_font *vita2d_load_font_file(const char *p) { vita2d_font *f = malloc(sizeof *f); f->id = strstr(p, "bold") != NULL; return f; }
void vita2d_free_font(vita2d_font *f) { free(f); }
int vita2d_font_draw_text(vita2d_font *f, int x, int y, unsigned c, unsigned s, const char *t) { O("T\t%d\t%u\t%d\t%d\t%u\t%s\n", f->id, s, x, y, c, t); return width(f->id, (float)s, t); }
int vita2d_font_text_width(vita2d_font *f, unsigned s, const char *t) { return width(f->id, (float)s, t); }
vita2d_pgf *vita2d_load_default_pgf(void) { static vita2d_pgf p; return &p; } void vita2d_free_pgf(vita2d_pgf *f) { (void)f; }
int vita2d_pgf_draw_text(vita2d_pgf *f, int x, int y, unsigned c, float s, const char *t) { (void)f; O("T\t2\t%.2f\t%d\t%d\t%u\t%s\n", s * 18.5f, x, y, c, t); return width(2, s * 18.5f, t); }
int vita2d_pgf_text_width(vita2d_pgf *f, float s, const char *t) { (void)f; return width(2, s * 18.5f, t); }
/* imagenes */
void vita2d_draw_array_textured(const vita2d_texture *t, SceGxmPrimitiveType m, const vita2d_texture_vertex *v, size_t n, unsigned c) { (void)m; (void)n; (void)c; O("A\t%s\t%.1f\t%.1f\t%.1f\n", ((Tex *)t)->path, v[0].x, v[0].y, v[1].x - v[0].x); }
static vita2d_texture *load(const unsigned char *d, size_t n, int png) {
    Tex *t = calloc(1, sizeof *t); unsigned k = 5381; for (size_t i = 0; i < n; i++) k = k * 33 ^ d[i];
    if (png) { t->w = d[18] << 8 | d[19]; t->h = d[22] << 8 | d[23]; }
    else for (size_t i = 2; i + 9 < n;) { if (d[i] != 255) { i++; continue; } if (d[i + 1] >= 0xC0 && d[i + 1] <= 0xC2) { t->h = d[i + 5] << 8 | d[i + 6]; t->w = d[i + 7] << 8 | d[i + 8]; break; } i += 2 + (d[i + 2] << 8 | d[i + 3]); }
    snprintf(t->path, 64, "build-host/img/%08x", k); FILE *f = fopen(t->path, "wb"); if (f) { fwrite(d, 1, n, f); fclose(f); } return (vita2d_texture *)t;
}
vita2d_texture *vita2d_load_PNG_buffer(const void *b) { const unsigned char *d = b; size_t n = 8; for (;;) { unsigned l = (unsigned)d[n] << 24 | d[n + 1] << 16 | d[n + 2] << 8 | d[n + 3]; int end = !memcmp(d + n + 4, "IEND", 4); n += l + 12; if (end) break; } return load(d, n, 1); }
vita2d_texture *vita2d_load_JPEG_buffer(const void *b, unsigned long n) { return load(b, n, 0); }
vita2d_texture *vita2d_load_PNG_file(const char *p) { static unsigned char b[1 << 20]; FILE *f = fopen(strncmp(p, "app0:", 5) ? p : p + 5, "rb"); if (!f) return NULL; fread(b, 1, sizeof b, f); fclose(f); return vita2d_load_PNG_buffer(b); }
vita2d_texture *vita2d_create_empty_texture_rendertarget(unsigned w, unsigned h, SceGxmTextureFormat f) { (void)w; (void)h; (void)f; return NULL; }
vita2d_texture *vita2d_create_empty_texture_format(unsigned w, unsigned h, SceGxmTextureFormat f) { (void)f; Tex *t = calloc(1, sizeof *t); strcpy(t->path, "build-host/video.png"); t->w = (int)w; t->h = (int)h; t->px = calloc(w * h, 4); return (vita2d_texture *)t; }
void vita2d_free_texture(vita2d_texture *t) { free(((Tex *)t)->px); free(t); }
unsigned vita2d_texture_get_width(const vita2d_texture *t) { return (unsigned)((Tex *)t)->w; } unsigned vita2d_texture_get_height(const vita2d_texture *t) { return (unsigned)((Tex *)t)->h; }
unsigned vita2d_texture_get_stride(const vita2d_texture *t) { return (unsigned)((Tex *)t)->w * 4; } void *vita2d_texture_get_datap(const vita2d_texture *t) { return ((Tex *)t)->px; }
void vita2d_texture_set_filters(vita2d_texture *t, SceGxmTextureFilter a, SceGxmTextureFilter b) { (void)t; (void)a; (void)b; }
void vita2d_draw_texture_tint_part_scale(const vita2d_texture *t, float x, float y, float a, float b, float w, float h, float sx, float sy, unsigned c) { O("I\t%s\t%.2f\t%.2f\t%.2f\t%.2f\t%.2f\t%.2f\t%.4f\t%.4f\t%u\n", ((Tex *)t)->path, x, y, a, b, w, h, sx, sy, c); }
void vita2d_draw_texture_part_scale(const vita2d_texture *t, float x, float y, float a, float b, float w, float h, float sx, float sy) { vita2d_draw_texture_tint_part_scale(t, x, y, a, b, w, h, sx, sy, ~0u); }
void vita2d_draw_texture_scale(const vita2d_texture *t, float x, float y, float sx, float sy) { vita2d_draw_texture_part_scale(t, x, y, 0, 0, (float)((Tex *)t)->w, (float)((Tex *)t)->h, sx, sy); }
void vita2d_draw_texture_tint_scale(const vita2d_texture *t, float x, float y, float sx, float sy, unsigned c) { vita2d_draw_texture_tint_part_scale(t, x, y, 0, 0, (float)((Tex *)t)->w, (float)((Tex *)t)->h, sx, sy, c); }
void vita2d_draw_texture_part(const vita2d_texture *t, float x, float y, float a, float b, float w, float h) { vita2d_draw_texture_part_scale(t, x, y, a, b, w, h, 1, 1); }
