#ifndef VT_UI_H
#define VT_UI_H

#include <stddef.h>
#include <vita2d.h>
#include "atlas.h"

#define SCREEN_W 960
#define SCREEN_H 544

#define C_BG       RGBA8(14, 14, 16, 255)
#define C_SURFACE  RGBA8(24, 24, 28, 255)
#define C_PANEL    RGBA8(38, 38, 44, 255)
#define C_PANEL2   RGBA8(56, 56, 65, 255)
#define C_PURPLE   RGBA8(145, 70, 255, 255)
#define C_PURPLE_D RGBA8(112, 44, 214, 255)
#define C_LILAC    RGBA8(191, 148, 255, 255)
#define C_WHITE    RGBA8(245, 245, 248, 255)
#define C_GREY     RGBA8(178, 178, 190, 255)
#define C_DIM      RGBA8(134, 134, 147, 255)
#define C_RED      RGBA8(255, 56, 76, 255)
#define C_SHADE    RGBA8(0, 0, 0, 190)
#define C_SCRIM    RGBA8(6, 5, 10, 205)

enum { F_REG, F_BOLD };

extern vita2d_pgf *ui_font;   /* fuente del sistema: chat y caracteres que Nunito no tiene */

int  ui_init(void);           /* despues de vita2d_init; 0 si todo cargo */

/* --- texto (y = linea base, size en pixeles) --- */
/* Quita los caracteres que ninguna fuente dibuja (emoji...). */
void ui_clean_text(const char *in, char *out, size_t cap);
int  ui_text_w(int font, int size, const char *s);
void ui_text(int font, int size, int x, int y, unsigned color, const char *s);
/* Corta con "..." para que quepa en max_w. */
void ui_text_fit(int font, int size, int x, int y, int max_w, unsigned color, const char *s);
void ui_text_center(int font, int size, int cx, int y, unsigned color, const char *s);
/* Varias lineas centradas en cx (o desde x si !center). Devuelve cuantas dibujo. */
int  ui_text_wrap(int font, int size, int x, int y, int max_w, int line_h, int max_lines, int center, unsigned color, const char *s);

/* --- formas con bordes suaves --- */
void ui_rrect(int x, int y, int w, int h, int r, unsigned color);
void ui_gradient(float x, float y, float w, float h, unsigned top, unsigned bottom);
void ui_icon(int icon, int cx, int cy, int size, unsigned color);
void ui_logo(int x, int y, int size);
/* Imagen con esquinas redondeadas; bg es el color que tiene detras. */
void ui_image(vita2d_texture *t, int x, int y, int w, int h, int r, unsigned bg);
/* Foto redonda sobre cualquier fondo (sin taparle las esquinas). */
void ui_avatar(vita2d_texture *t, int cx, int cy, int r);
void ui_spinner(int cx, int cy, int r, unsigned color);
/* Glifo de boton + etiqueta; devuelve el ancho usado. */
int  ui_hint_icon(int x, int y, int icon, const char *label);
int  ui_hint_key(int x, int y, const char *key, const char *label);

/* "1.234" / "12,3 mil" */
void ui_fmt_viewers(int v, char *out, size_t cap);

/* --- entrada: botones con repeticion y pantalla tactil --- */
typedef struct {
    unsigned held, pressed, prev;
    unsigned long long repeat_at;

    int touching;         /* dedo en la pantalla */
    int tap;              /* toque corto terminado en este fotograma */
    int dragging;         /* 0, 1 = vertical, 2 = horizontal */
    int released;         /* acaba de soltar un arrastre */
    int x, y, sx, sy;     /* posicion actual y donde empezo */
    int dx, dy;           /* movimiento de este fotograma */
    int cancelled;        /* hasta levantar el dedo no cuenta */
} ui_input_t;
void ui_input_poll(ui_input_t *in);

/* --- zonas tactiles: se registran al dibujar y se consultan en el fotograma siguiente --- */
void ui_zones_clear(void);
void ui_zone(int id, int arg, int x, int y, int w, int h);
/* Zona tocada (la que se dibujo encima de las demas), 0 si ninguna. */
int  ui_zone_hit(const ui_input_t *in, int *arg);
/* El dedo esta pulsando esa zona ahora mismo (para resaltarla). */
int  ui_zone_down(const ui_input_t *in, int id, int arg);

#endif
