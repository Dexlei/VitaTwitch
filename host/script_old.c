#include "sim.h"
#include <psp2/ctrl.h>
void sim_script(void) {
    sim_run(5); sim_wait_images(); sim_shot("1_explorar");
    sim_press(SCE_CTRL_DOWN); sim_press(SCE_CTRL_RIGHT); sim_wait_images(); sim_shot("2_explorar_abajo");
    sim_press(SCE_CTRL_LTRIGGER); sim_run(20); sim_shot("3_siguiendo");
    sim_press(SCE_CTRL_RTRIGGER); sim_press(SCE_CTRL_RTRIGGER); sim_shot("4_buscar");
    sim_ime("ibai"); sim_press(SCE_CTRL_CROSS); sim_wait_images(); sim_shot("5_resultados");
    sim_press(SCE_CTRL_SELECT); sim_run(150); sim_shot("6_sesion"); sim_press(SCE_CTRL_CIRCLE);
    sim_press(SCE_CTRL_LTRIGGER); sim_press(SCE_CTRL_UP); sim_press(SCE_CTRL_CROSS); sim_run(250); sim_shot("7_calidad");
    sim_press(SCE_CTRL_CROSS); sim_run(200); sim_shot("8_directo_chat"); sim_press(SCE_CTRL_SQUARE); sim_run(5); sim_shot("9_directo");
}
