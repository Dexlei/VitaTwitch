#include "ui.h"
#include "log.h"
#include "text.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/touch.h>
#ifdef __vita__
#include <ft2build.h>
#include FT_FREETYPE_H
#endif

vita2d_pgf *ui_font;
static vita2d_texture *g_atlas, *g_logo;

/* ------------------------------------------------------------ fuentes */

/* vita2d guarda cada letra al primer tamano que se uso y luego la estira:
 * con una fuente por tamano el texto queda nitido. */
static struct { void *data; unsigned len; } g_file[2];
static struct { int font, size; vita2d_font *f; } g_fonts[24];
static unsigned char g_has[8192]; /* caracteres (hasta U+FFFF) que tiene Nunito */

static int read_file(const char *path, void **data, unsigned *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    *data = n > 0 ? malloc((size_t)n) : NULL;
    int ok = *data && fread(*data, 1, (size_t)n, f) == (size_t)n;
    *len = (unsigned)n;
    fclose(f);
    return ok ? 0 : -1;
}

static void find_glyphs(void)
{
#ifdef __vita__
    FT_Library l;
    FT_Face f;
    if (FT_Init_FreeType(&l))
        return;
    if (!FT_New_Memory_Face(l, g_file[0].data, (FT_Long)g_file[0].len, 0, &f)) {
        FT_UInt g;
        for (FT_ULong c = FT_Get_First_Char(f, &g); g && c < 0x10000; c = FT_Get_Next_Char(f, c, &g))
            g_has[c >> 3] |= (unsigned char)(1 << (c & 7));
        FT_Done_Face(f);
    }
    FT_Done_FreeType(l);
#else
    memset(g_has, 0xFF, 0x250 / 8);
#endif
}

int ui_init(void)
{
    ui_font = vita2d_load_default_pgf();
    int r = read_file("app0:assets/nunito-regular.ttf", &g_file[0].data, &g_file[0].len) |
            read_file("app0:assets/nunito-bold.ttf", &g_file[1].data, &g_file[1].len);
    if (r < 0)
        LOGE("ui: no se pudieron leer las fuentes, uso la del sistema");
    else
        find_glyphs();
    g_atlas = vita2d_load_PNG_file("app0:assets/ui.png");
    g_logo = vita2d_load_PNG_file("app0:assets/logo.png");
    if (g_atlas)
        vita2d_texture_set_filters(g_atlas, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    if (g_logo)
        vita2d_texture_set_filters(g_logo, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    if (!ui_font || !g_atlas)
        LOGE("ui: fuente del sistema %p, atlas %p", (void *)ui_font, (void *)g_atlas);
    return r < 0 || !g_atlas ? -1 : 0;
}

static vita2d_font *get_font(int font, int size)
{
    if (!g_file[font].data)
        return NULL;
    for (int i = 0; i < 24; i++) {
        if (!g_fonts[i].f) {
            g_fonts[i].font = font;
            g_fonts[i].size = size;
            return g_fonts[i].f = vita2d_load_font_mem(g_file[font].data, g_file[font].len);
        }
        if (g_fonts[i].font == font && g_fonts[i].size == size)
            return g_fonts[i].f;
    }
    return g_fonts[0].f;
}

void ui_clean_text(const char *in, char *out, size_t cap)
{
    text_clean(in, out, cap);
}

/* Dibuja (o solo mide) alternando entre Nunito y la fuente del sistema. */
static int text_runs(int font, int size, int x, int y, unsigned color, const char *s, int draw)
{
    vita2d_font *f = get_font(font, size);
    int x0 = x;
    float k = (float)size / 18.5f; /* la fuente del sistema mide unos 18,5 px a escala 1 */
    while (*s) {
        char b[256];
        int n = 0, own = -1;
        while (*s && n < 250) {
            unsigned char c = (unsigned char)*s;
            int l = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
            unsigned u = c;
            for (int i = 1; i < l; i++)
                if (((unsigned char)s[i] & 0xC0) != 0x80)
                    l = 1; /* UTF-8 cortado */
            if (l == 2) u = (c & 31u) << 6 | ((unsigned char)s[1] & 63u);
            if (l == 3) u = (c & 15u) << 12 | ((unsigned char)s[1] & 63u) << 6 | ((unsigned char)s[2] & 63u);
            if (l == 4 || (l == 1 && c >= 0x80)) {
                s += l;
                continue;
            }
            int o = f && (u < 0x80 || ((g_has[u >> 3] >> (u & 7)) & 1) || !ui_font);
            if (own >= 0 && o != own)
                break;
            own = o;
            while (l--)
                b[n++] = *s++;
        }
        b[n] = 0;
        if (!n)
            continue;
        if (own) {
            if (draw)
                vita2d_font_draw_text(f, x, y, color, (unsigned)size, b);
            x += vita2d_font_text_width(f, (unsigned)size, b);
        } else if (ui_font) {
            if (draw)
                vita2d_pgf_draw_text(ui_font, x, y, color, k, b);
            x += vita2d_pgf_text_width(ui_font, k, b);
        }
    }
    return x - x0;
}

int ui_text_w(int font, int size, const char *s)
{
    return text_runs(font, size, 0, 0, 0, s, 0);
}

void ui_text(int font, int size, int x, int y, unsigned color, const char *s)
{
    text_runs(font, size, x, y, color, s, 1);
}

void ui_text_center(int font, int size, int cx, int y, unsigned color, const char *s)
{
    ui_text(font, size, cx - ui_text_w(font, size, s) / 2, y, color, s);
}

static int utf8_back(const char *s, int n)
{
    if (n > 0) n--;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    return n;
}

/* Recortar mide muchas veces: el resultado se recuerda, porque los mismos
 * titulos se dibujan en cada fotograma. */
static struct { unsigned key; char s[200]; } g_fit[128];

void ui_text_fit(int font, int size, int x, int y, int max_w, unsigned color, const char *s)
{
    unsigned k = 5381;
    for (const char *p = s; *p; p++)
        k = k * 33 ^ (unsigned char)*p;
    k = (k * 33 ^ (unsigned)(max_w * 128 + size * 2 + font)) | 1;
    char *b = g_fit[k >> 1 & 127].s;
    if (g_fit[k >> 1 & 127].key != k) {
        g_fit[k >> 1 & 127].key = k;
        int n = (int)strlen(s), cut = 0;
        if (n > 190) {
            n = utf8_back(s, 191);
            cut = 1;
        }
        memcpy(b, s, (size_t)n);
        b[n] = 0;
        while (n > 0 && ui_text_w(font, size, b) > max_w) {
            if (cut) n = utf8_back(b, n);
            cut = 1;
            while (n > 0 && b[n - 1] == ' ') n--;
            strcpy(b + n, "...");
        }
    }
    ui_text(font, size, x, y, color, b);
}

int ui_text_wrap(int font, int size, int x, int y, int max_w, int line_h, int max_lines, int center, unsigned color, const char *s)
{
    int lines = 0;
    while (*s && lines < max_lines) {
        char b[256];
        int best = 0;
        while (*s == ' ') s++;
        for (int i = 1; i < 250; i++) {
            if (s[i] && s[i] != ' ')
                continue;
            snprintf(b, sizeof(b), "%.*s", i, s);
            if (ui_text_w(font, size, b) > max_w)
                break;
            best = i;
            if (!s[i])
                break;
        }
        if (!best || (lines == max_lines - 1 && s[best])) {
            ui_text_fit(font, size, center ? x - max_w / 2 : x, y, max_w, color, s);
            return lines + 1;
        }
        snprintf(b, sizeof(b), "%.*s", best, s);
        if (center) ui_text_center(font, size, x, y, color, b);
        else ui_text(font, size, x, y, color, b);
        s += best;
        y += line_h;
        lines++;
    }
    return lines;
}

/* -------------------------------------------------------------- formas */

/* Cuatro cuartos del circulo del atlas (o de su negativo) en las esquinas. */
static void corners(int x, int y, int w, int h, int r, int negative, unsigned color)
{
    int n = (int)(sizeof(ATLAS_CIRCLE) / sizeof(ATLAS_CIRCLE[0])), i = 0;
    if (!g_atlas || r <= 0)
        return;
    while (i < n - 1 && ATLAS_CIRCLE[i][0] < r) i++;
    float R = ATLAS_CIRCLE[i][0], s = (float)r / R;
    float u = (float)ATLAS_CIRCLE[i][1] + (negative ? 2 * R + 2 : 0), v = ATLAS_CIRCLE[i][2];
    vita2d_draw_texture_tint_part_scale(g_atlas, x, y, u, v, R, R, s, s, color);
    vita2d_draw_texture_tint_part_scale(g_atlas, x + w - r, y, u + R, v, R, R, s, s, color);
    vita2d_draw_texture_tint_part_scale(g_atlas, x, y + h - r, u, v + R, R, R, s, s, color);
    vita2d_draw_texture_tint_part_scale(g_atlas, x + w - r, y + h - r, u + R, v + R, R, R, s, s, color);
}

void ui_rrect(int x, int y, int w, int h, int r, unsigned color)
{
    if (w <= 0 || h <= 0)
        return;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    if (w > 2 * r)
        vita2d_draw_rectangle(x + r, y, w - 2 * r, h, color);
    if (h > 2 * r && r > 0) {
        vita2d_draw_rectangle(x, y + r, r, h - 2 * r, color);
        vita2d_draw_rectangle(x + w - r, y + r, r, h - 2 * r, color);
    }
    corners(x, y, w, h, r, 0, color);
}

void ui_gradient(float x, float y, float w, float h, unsigned top, unsigned bottom)
{
    vita2d_color_vertex *v = vita2d_pool_memalign(4 * sizeof(*v), sizeof(*v));
    if (!v)
        return;
    v[0] = (vita2d_color_vertex){ x, y, 0.5f, top };
    v[1] = (vita2d_color_vertex){ x + w, y, 0.5f, top };
    v[2] = (vita2d_color_vertex){ x, y + h, 0.5f, bottom };
    v[3] = (vita2d_color_vertex){ x + w, y + h, 0.5f, bottom };
    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
}

void ui_icon(int icon, int cx, int cy, int size, unsigned color)
{
    float s = (float)size / ICON_PX;
    if (g_atlas)
        vita2d_draw_texture_tint_part_scale(g_atlas, cx - size / 2, cy - size / 2, ATLAS_ICON[icon][0],
                                            ATLAS_ICON[icon][1], ICON_PX, ICON_PX, s, s, color);
}

void ui_logo(int x, int y, int size)
{
    if (g_logo)
        vita2d_draw_texture_scale(g_logo, x, y, size / (float)vita2d_texture_get_width(g_logo),
                                  size / (float)vita2d_texture_get_height(g_logo));
}

void ui_image(vita2d_texture *t, int x, int y, int w, int h, int r, unsigned bg)
{
    float tw = (float)vita2d_texture_get_width(t), th = (float)vita2d_texture_get_height(t);
    if (tw <= 0 || th <= 0)
        return;
    vita2d_draw_texture_scale(t, x, y, (float)w / tw, (float)h / th);
    corners(x, y, w, h, r, 1, bg);
}

void ui_avatar(vita2d_texture *t, int cx, int cy, int r)
{
    enum { N = 48 };
    vita2d_texture_vertex *v = vita2d_pool_memalign((N + 2) * sizeof(*v), sizeof(*v));
    if (!v)
        return;
    for (int i = 0; i < N + 2; i++) {
        float a = (float)i / N * 6.2831853f, c = i ? cosf(a) : 0, s = i ? sinf(a) : 0;
        v[i].x = (float)cx + c * (float)r;
        v[i].y = (float)cy + s * (float)r;
        v[i].z = 0.5f;
        v[i].u = 0.5f + c * 0.5f;
        v[i].v = 0.5f + s * 0.5f;
    }
    vita2d_draw_array_textured(t, SCE_GXM_PRIMITIVE_TRIANGLE_FAN, v, N + 2, 0xFFFFFFFFu);
}

void ui_spinner(int cx, int cy, int r, unsigned color)
{
    int head = (int)(sceKernelGetProcessTimeWide() / 100000ULL % 8);
    int d = r / 5 < 2 ? 2 : r / 5;
    for (int i = 0; i < 8; i++) {
        float a = (float)i / 8.0f * 6.2831853f;
        unsigned alpha = (unsigned)(255 - (head - i + 8) % 8 * 30);
        ui_rrect((int)(cx + cosf(a) * r + 0.5f) - d, (int)(cy + sinf(a) * r + 0.5f) - d, 2 * d, 2 * d, d,
                 (color & 0x00FFFFFFu) | (alpha << 24));
    }
}

int ui_hint_icon(int x, int y, int icon, const char *label)
{
    ui_icon(icon, x + 10, y - 5, 20, C_GREY);
    ui_text(F_REG, 15, x + 25, y, C_GREY, label);
    return 25 + ui_text_w(F_REG, 15, label) + 20;
}

int ui_hint_key(int x, int y, const char *key, const char *label)
{
    int w = ui_text_w(F_BOLD, 12, key) + 14;
    ui_rrect(x, y - 14, w, 18, 6, C_PANEL2);
    ui_text(F_BOLD, 12, x + 7, y - 1, C_WHITE, key);
    ui_text(F_REG, 15, x + w + 6, y, C_GREY, label);
    return w + 6 + ui_text_w(F_REG, 15, label) + 20;
}

void ui_fmt_viewers(int v, char *out, size_t cap)
{
    if (v >= 1000000)
        snprintf(out, cap, "%.1f M", v / 1e6);
    else if (v >= 10000)
        snprintf(out, cap, "%.1f mil", v / 1e3);
    else if (v >= 1000)
        snprintf(out, cap, "%d.%03d", v / 1000, v % 1000);
    else
        snprintf(out, cap, "%d", v);
    /* coma decimal */
    for (char *p = out; *p; p++)
        if (*p == '.' && v >= 10000)
            *p = ',';
}

/* ------------------------------------------------------------- entrada */

#define DPAD (SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)
#define DRAG_START 14

void ui_input_poll(ui_input_t *in)
{
    SceCtrlData pad;
    unsigned long long now = sceKernelGetProcessTimeWide();
    memset(&pad, 0, sizeof(pad));
    pad.lx = pad.ly = 128;
    sceCtrlPeekBufferPositive(0, &pad, 1);

    /* left stick acts as a d-pad too */
    unsigned b = pad.buttons;
    if (pad.ly < 40) b |= SCE_CTRL_UP;
    if (pad.ly > 215) b |= SCE_CTRL_DOWN;
    if (pad.lx < 40) b |= SCE_CTRL_LEFT;
    if (pad.lx > 215) b |= SCE_CTRL_RIGHT;

    in->pressed = b & ~in->prev;
    if (in->pressed & DPAD) {
        in->repeat_at = now + 380000;
    } else if ((b & DPAD) && now >= in->repeat_at) {
        in->pressed |= b & DPAD;
        in->repeat_at = now + 90000;
    }
    in->held = b;
    in->prev = b;

    /* pantalla: el panel tiene el doble de resolucion que la imagen */
    SceTouchData t;
    memset(&t, 0, sizeof(t));
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1);
    in->tap = in->released = 0;
    in->dx = in->dy = 0;
    if (t.reportNum > 0) {
        int x = t.report[0].x / 2, y = t.report[0].y / 2;
        if (!in->touching) {
            in->touching = 1;
            in->dragging = in->cancelled = 0;
            in->sx = in->x = x;
            in->sy = in->y = y;
        }
        int mx = abs(x - in->sx), my = abs(y - in->sy);
        if (!in->dragging && (mx > DRAG_START || my > DRAG_START)) {
            in->dragging = mx > my ? 2 : 1;
            in->x = x; /* sin salto al empezar */
            in->y = y;
        }
        in->dx = x - in->x;
        in->dy = y - in->y;
        in->x = x;
        in->y = y;
    } else if (in->touching) {
        in->touching = 0;
        if (in->dragging) in->released = in->dragging;
        else if (!in->cancelled) in->tap = 1;
        in->dragging = 0;
    }
}

/* --------------------------------------------------------------- zonas */

static struct { int id, arg, x, y, w, h; } g_zone[96];
static int g_nzone;

void ui_zones_clear(void) { g_nzone = 0; }

void ui_zone(int id, int arg, int x, int y, int w, int h)
{
    if (g_nzone < (int)(sizeof(g_zone) / sizeof(g_zone[0]))) {
        g_zone[g_nzone].id = id;
        g_zone[g_nzone].arg = arg;
        g_zone[g_nzone].x = x;
        g_zone[g_nzone].y = y;
        g_zone[g_nzone].w = w;
        g_zone[g_nzone++].h = h;
    }
}

static int zone_at(int x, int y)
{
    for (int i = g_nzone - 1; i >= 0; i--)
        if (x >= g_zone[i].x && x < g_zone[i].x + g_zone[i].w && y >= g_zone[i].y && y < g_zone[i].y + g_zone[i].h)
            return i;
    return -1;
}

/* Al dibujar, las zonas del fotograma se estan rehaciendo: la pulsada se
 * decide aqui, con las del anterior. */
static int g_down_id, g_down_arg;

int ui_zone_hit(const ui_input_t *in, int *arg)
{
    int i = in->tap || (in->touching && !in->dragging && !in->cancelled) ? zone_at(in->sx, in->sy) : -1;
    g_down_id = i >= 0 && in->touching ? g_zone[i].id : 0;
    g_down_arg = i >= 0 ? g_zone[i].arg : 0;
    if (i < 0 || !in->tap)
        return 0;
    if (arg)
        *arg = g_zone[i].arg;
    return g_zone[i].id;
}

int ui_zone_down(const ui_input_t *in, int id, int arg)
{
    return in->touching && g_down_id == id && g_down_arg == arg;
}
