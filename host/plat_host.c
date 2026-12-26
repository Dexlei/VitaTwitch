/* Funciones del sistema de la Vita que usa la interfaz, hechas para Windows. */
#include "sim.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>
#undef CreateWindow
typedef int SceUID_; typedef unsigned SceSize_;

/* --- hilos y tiempo --- */
unsigned long long sceKernelGetProcessTimeWide(void) { static LARGE_INTEGER f, z; LARGE_INTEGER n; if (!f.QuadPart) { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&z); } QueryPerformanceCounter(&n); return (unsigned long long)((n.QuadPart - z.QuadPart) * 1000000.0 / f.QuadPart) + 1000000; }
typedef int (*th_fn)(unsigned, void *);
static struct { th_fn fn; void *arg; unsigned n; } th[4096]; static int nth = 1;
static void *th_run(void *p) { int i = (int)(intptr_t)p; th[i].fn(th[i].n, th[i].arg); return NULL; }
int sceKernelCreateThread(const char *n, th_fn fn, int pr, unsigned st, unsigned a, int c, const void *o) { (void)n; (void)pr; (void)st; (void)a; (void)c; (void)o; th[nth].fn = fn; return nth++; }
int sceKernelStartThread(int id, unsigned n, void *arg) { pthread_t t; th[id].n = n; th[id].arg = malloc(n + 1); if (n) memcpy(th[id].arg, arg, n); return pthread_create(&t, NULL, th_run, (void *)(intptr_t)id) ? -1 : (pthread_detach(t), 0); }
int sceKernelExitDeleteThread(int s) { return s; }
int sceKernelDelayThread(unsigned us) { Sleep(us < 1000 ? 1 : us / 1000); return 0; }
int sceKernelGetThreadId(void) { return 1; }
int sceKernelExitProcess(int c) { fflush(NULL); exit(c); }

/* --- botones, tactil --- */
static volatile unsigned pad; static volatile int tx, ty, touching;
typedef struct { unsigned long long ts; unsigned buttons; unsigned char lx, ly, rx, ry; } Pad;
int sceCtrlPeekBufferPositive(int p, Pad *d, int n) { (void)p; (void)n; d->buttons = pad; d->lx = d->ly = d->rx = d->ry = 128; return 1; }
typedef struct { unsigned char id, force; short x, y; unsigned char r[8]; unsigned short info; } TRep;
typedef struct { unsigned long long ts; unsigned status, num; TRep rep[8]; } TData;
int sceTouchPeek(unsigned p, TData *d, unsigned n) { (void)n; memset(d, 0, 24); if (p == 0 && touching) { d->num = 1; d->rep[0].id = 1; d->rep[0].x = (short)(tx * 2); d->rep[0].y = (short)(ty * 2); } return 1; }

/* --- teclado del sistema --- */
static char ime_text[128]; static unsigned short *ime_buf; static int ime_age;
void sim_ime(const char *t) { snprintf(ime_text, sizeof ime_text, "%s", t); }
void sim_ime_target(unsigned short *b) { ime_buf = b; ime_age = 0; }
int sceImeDialogGetStatus(void) { return ime_age++ < 3 ? 1 : 2; }
int sim_ime_result(void) { if (!ime_text[0]) return 0; int i = 0; for (; ime_text[i]; i++) ime_buf[i] = (unsigned char)ime_text[i]; ime_buf[i] = 0; ime_text[0] = 0; return 1; }

/* --- archivos: ux0:data -> build-host/data --- */
static const char *map(const char *p, char *b) { const char *s = strstr(p, "VitaTwitch"); snprintf(b, 260, "build-host/data%s", s ? s + 10 : "/x"); return b; }
int sceIoMkdir(const char *p, int m) { (void)m; char b[260]; CreateDirectoryA(map(p, b), NULL); return 0; }
int sceIoRemove(const char *p) { char b[260]; return remove(map(p, b)); }
int sceIoRename(const char *a, const char *b) { char x[260], y[260]; return rename(map(a, x), map(b, y)); }
#undef fopen
FILE *sim_fopen(const char *p, const char *m) { char b[260]; char mm[8]; if (!strncmp(p, "app0:", 5)) snprintf(b, 260, "%s", p + 5); else if (!strncmp(p, "ux0:", 4)) map(p, b); else snprintf(b, 260, "%s", p); snprintf(mm, 8, "%s%s", m, strchr(m, 'b') ? "" : "b"); return fopen(b, mm); }

/* --- guion en paralelo, un fotograma cada vez --- */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int allowed, shown; FILE *sim_out;
void sim_frame_done(void) {
    pthread_mutex_lock(&mu);
    if (sim_out) fclose(sim_out);
    sim_out = NULL; shown++; pthread_cond_broadcast(&cv);
    while (shown >= allowed) pthread_cond_wait(&cv, &mu);
    sim_out = fopen("build-host/frame.txt", "wb");
    pthread_mutex_unlock(&mu); Sleep(8);
}
void sim_run(int n) { pthread_mutex_lock(&mu); allowed = shown + n; pthread_cond_broadcast(&cv); while (shown < allowed) pthread_cond_wait(&cv, &mu); pthread_mutex_unlock(&mu); }
void sim_press(unsigned b) { pad = b; sim_run(2); pad = 0; sim_run(14); }
void sim_tap(int x, int y) { tx = x; ty = y; touching = 1; sim_run(3); touching = 0; sim_run(14); }
void sim_hold(int x, int y, int on) { tx = x; ty = y; touching = on; sim_run(3); }
void sim_drag(int x0, int y0, int x1, int y1, int n) { for (int i = 0; i <= n; i++) { tx = x0 + (x1 - x0) * i / n; ty = y0 + (y1 - y0) * i / n; touching = 1; sim_run(1); } touching = 0; sim_run(40); }
void sim_wait_images(void) { for (int i = 0; i < 330; i++) sim_run(1); }
void sim_shot(const char *n) { char p[200]; sim_run(1); snprintf(p, 200, "%s/%s.txt", getenv("SHOTS") ? getenv("SHOTS") : "shots", n); if (!CopyFileA("build-host/frame.txt", p, FALSE)) printf("no se pudo copiar %s\n", p); printf("captura %s\n", n); fflush(stdout); }
static void *script(void *a) { (void)a; sim_script(); printf("guion terminado\n"); fflush(NULL); _exit(0); }
int main(void) { SetConsoleOutputCP(65001); pthread_t t; sim_out = fopen("build-host/frame.txt", "wb"); pthread_create(&t, NULL, script, NULL); return app_main(); }
void *sceClibMemset(void *d, int c, unsigned n) { return memset(d, c, n); }
