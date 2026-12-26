/* Simulador en PC: ejecuta el codigo real de la interfaz y guarda pantallazos. */
#pragma once
#include <stdio.h>
extern FILE *sim_out;                    /* lista de dibujo del fotograma actual */
void sim_frame_done(void);               /* lo llama vita2d_swap_buffers */
void sim_run(int n);                     /* n fotogramas */
void sim_press(unsigned buttons);
void sim_tap(int x, int y);
void sim_drag(int x0, int y0, int x1, int y1, int frames);
void sim_hold(int x, int y, int on);
void sim_wait_images(void);
void sim_shot(const char *name);
void sim_ime(const char *text);          /* respuesta del proximo teclado */
void sim_script(void);                   /* guion (script_*.c) */
int app_main(void);
