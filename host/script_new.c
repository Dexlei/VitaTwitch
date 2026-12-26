/* Recorre la aplicacion tocando la pantalla y guarda un pantallazo de cada parte. */
#include "sim.h"
#include <psp2/ctrl.h>
#define TAB(n) sim_tap(42, 115 + (n) * 74)
void sim_script(void) {
    sim_run(5); sim_shot("00_cargando"); sim_run(120); sim_wait_images(); sim_shot("01_explorar");
    sim_drag(500, 480, 500, 200, 12); sim_run(90); sim_wait_images(); sim_shot("02_desplazado");
    for (int i = 0; i < 6; i++) { sim_drag(500, 480, 500, 140, 6); sim_run(100); }
    sim_wait_images(); sim_shot("03_mas_canales");
    sim_tap(170, 88); sim_run(5); sim_shot("04_idiomas");
    sim_tap(42, 300); sim_run(5);                      /* fuera: cierra */
    sim_press(SCE_CTRL_LEFT); sim_run(30); sim_shot("05_botones");
    TAB(2); sim_run(30); sim_wait_images(); sim_shot("06_categorias");
    sim_tap(310, 200); sim_run(150); sim_wait_images(); sim_shot("07_categoria");
    TAB(1); sim_run(20); sim_shot("08_siguiendo");
    TAB(3); sim_run(20); sim_shot("09_buscar");
    sim_ime("ibai"); sim_tap(400, 37); sim_run(150); sim_wait_images(); sim_shot("10_resultados");
    sim_tap(42, 500); sim_run(200); sim_shot("11_sesion");
    sim_press(SCE_CTRL_CIRCLE); sim_run(10);
    TAB(0); sim_run(60); TAB(0); sim_run(60); sim_wait_images();
    sim_tap(230, 200); sim_run(250); sim_shot("12_calidad");
    sim_tap(480, 262); sim_run(200); sim_shot("13_directo");
    sim_tap(400, 300); sim_run(5); sim_shot("14_sin_controles");
    sim_tap(400, 300); sim_run(5); sim_tap(595, 42); sim_run(5); sim_shot("15_sin_chat");
    sim_tap(42, 42); sim_run(100); sim_wait_images(); sim_shot("16_vuelta");
}
