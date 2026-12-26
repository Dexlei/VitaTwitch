/* Toques, arrastres y botones al azar: no debe colgarse ni cerrarse. */
#include "sim.h"
#include <psp2/ctrl.h>
#include <stdlib.h>
void sim_script(void) {
    static const unsigned B[] = { SCE_CTRL_UP, SCE_CTRL_DOWN, SCE_CTRL_LEFT, SCE_CTRL_RIGHT, SCE_CTRL_DOWN, SCE_CTRL_RIGHT, SCE_CTRL_CROSS,
        SCE_CTRL_CIRCLE, SCE_CTRL_SQUARE, SCE_CTRL_LTRIGGER, SCE_CTRL_RTRIGGER };
    srand(getenv("SEMILLA") ? (unsigned)atoi(getenv("SEMILLA")) : 1);
    sim_run(100);
    for (int i = 0; i < 1500; i++) {
        int k = rand() % 10, x = rand() % 960, y = rand() % 544;
        if (x < 84 && y > 440) continue; /* la cuenta pide codigos reales a Twitch */
        if (k < 4) sim_tap(x, y);
        else if (k < 6) sim_drag(x, y, rand() % 960, rand() % 544, 3 + rand() % 8);
        else sim_press(B[rand() % 11]);
        sim_run(rand() % 6);
        if (i % 250 == 0) fprintf(stderr, "paso %d\n", i);
    }
}
