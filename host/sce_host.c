/* Resto de llamadas al sistema, con los tipos reales del SDK. */
#include <string.h>
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <time.h>
void sim_ime_target(unsigned short *b); int sim_ime_result(void);
int sceNetCtlInetGetState(int *s) { *s = SCE_NETCTL_STATE_CONNECTED; return 0; }
int sceImeDialogInit(const SceImeDialogParam *p) { sim_ime_target((unsigned short *)p->inputTextBuffer); return 0; }
int sceImeDialogGetResult(SceImeDialogResult *r) { r->button = sim_ime_result() ? SCE_IME_DIALOG_BUTTON_ENTER : SCE_IME_DIALOG_BUTTON_CLOSE; return 0; }
int sceImeDialogTerm(void) { return 0; }
int sceAppUtilSystemParamGetInt(SceSystemParamId id, int *v) { *v = id == SCE_SYSTEM_PARAM_ID_LANG ? SCE_SYSTEM_PARAM_LANG_SPANISH : SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS; return 0; }
int sceRtcGetCurrentClockLocalTime(SceDateTime *t) { t->hour = 21; t->minute = 7; t->year = 2026; t->month = 12; t->day = 26; return 0; }
int sceRtcGetCurrentTick(SceRtcTick *t) { t->tick = (SceUInt64)time(0); return 0; }
int scePowerGetBatteryLifePercent(void) { return 72; }
int sceKernelGetSystemSwVersion(SceKernelFwInfo *f) { strcpy(f->versionString, "3.65"); return 0; }
#define Z(name) int name() { return 0; }
