/* Capturas para la ficha de la tienda. */
#include "sim.h"
#include <psp2/ctrl.h>
#define TAB(n) sim_tap(42, 115 + (n) * 74)
void sim_script(void) {
    sim_run(120); sim_wait_images(); sim_shot("explorar");
    sim_drag(500, 480, 500, 250, 12); sim_run(90); sim_wait_images(); sim_shot("explorar2");
    sim_drag(500, 480, 500, 250, 12); sim_run(90); sim_wait_images(); sim_shot("explorar3");
    sim_tap(170, 88); sim_run(5); sim_shot("idioma"); sim_tap(42, 300); sim_run(5);
    TAB(2); sim_run(30); sim_wait_images(); sim_shot("categorias");
    for (int i = 0; i < 6; i++) {
        char n[32];
        sim_tap(167 + i * 142, 160); sim_run(150); sim_wait_images(); snprintf(n, 32, "juego%d", i); sim_shot(n);
        TAB(2); sim_run(30);
    }
}
