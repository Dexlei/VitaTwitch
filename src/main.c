/*
 * Vita Twitch
 * Explorar / Siguiendo / Categorias / Buscar con filtro de idioma, inicio de
 * sesion con codigo y directos con los decodificadores por hardware. Todo se
 * maneja igual con botones que con la pantalla tactil.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <psp2/touch.h>
#include <vita2d.h>

#include "auth.h"
#include "http.h"
#include "images.h"
#include "log.h"
#include "player.h"
#include "task.h"
#include "twitch.h"
#include "ui.h"

int _newlib_heap_size_user = 96 * 1024 * 1024;

#define DATA_DIR      "ux0:data/VitaTwitch"
#define AUTH_FILE     DATA_DIR "/auth.txt"
#define SETTINGS_FILE DATA_DIR "/settings.txt"
#define LOG_FILE      DATA_DIR "/log.txt"
#define LOG_PREV_FILE DATA_DIR "/log_prev.txt"
#ifndef APP_VERSION
#define APP_VERSION   "?"
#endif

#define MAX_ITEMS 240
#define MAX_PAGE  100
#define MAX_GAMES 192
#define RECENTS   6

/* --- medidas --- */
#define RAIL_W    84
#define CX        104                 /* zona de contenido */
#define CW        836
#define BAR_Y     70
#define BAR_H     36
#define GRID_Y    122
#define CARD_W    268
#define THUMB_H   151
#define BOX_W     126
#define BOX_H     168

static unsigned g_btn_ok = SCE_CTRL_CROSS, g_btn_back = SCE_CTRL_CIRCLE;
static int g_ic_ok = IC_CROSS, g_ic_back = IC_CIRCLE;

static auth_t g_auth;
static int g_logged;
static task_t g_auth_task;
static int g_auth_checking;
static char g_pref_quality[32];
static char g_search[64];
static char g_recent[RECENTS][64];
static int g_chat_on = 1;

static ui_input_t g_in;
static int g_touch_mode;              /* lo ultimo que se uso fue la pantalla: sin marco de seleccion */
static char g_toast[160];
static unsigned long long g_toast_until;

/* ------------------------------------------------------------ idiomas */

static const struct { const char *code, *name; } LANGS[] = {
    { "", "Todos" },       { "ES", "Español" },  { "EN", "Inglés" },
    { "PT", "Portugués" }, { "FR", "Francés" },  { "DE", "Alemán" },
    { "IT", "Italiano" },  { "CA", "Catalán" },  { "JA", "Japonés" },
    { "KO", "Coreano" },   { "ZH", "Chino" },    { "RU", "Ruso" },
};
#define NLANGS ((int)(sizeof(LANGS) / sizeof(LANGS[0])))

static int lang_index(const char *code)
{
    for (int i = 0; i < NLANGS; i++)
        if (!strcmp(LANGS[i].code, code))
            return i;
    return 0;
}

/* ------------------------------------------------------------- listas */

enum { T_EXPLORE, T_FOLLOWED, T_CATS, T_SEARCH, T_COUNT };
static const struct { const char *name; int icon; } TABS[T_COUNT] = {
    { "Explorar", IC_EXPLORE }, { "Siguiendo", IC_HEART }, { "Categorías", IC_GRID }, { "Buscar", IC_SEARCH },
};
enum { L_EXPLORE, L_FOLLOWED, L_GAME, L_SEARCH, L_COUNT };
static const char *const LIST_NAME[L_COUNT] = { "Explorar", "Siguiendo", "Categoria", "Buscar" };

typedef enum { LS_EMPTY, LS_LOADING, LS_READY, LS_ERROR } list_state_t;

/* cuadricula: seleccion con botones y desplazamiento con el dedo */
typedef struct {
    int sel;
    float scroll, vel;
    int follow;         /* mover el desplazamiento hasta la seleccion */
} grid_t;

typedef struct {
    int list;
    char lang[8], game[96], query[64], oauth[64];
    char cursor[256];
    twitch_stream_t out[MAX_PAGE];
    int n;
    char err[160];
} list_job_t;

typedef struct {
    list_state_t state;
    twitch_stream_t items[MAX_ITEMS];
    int count;
    short vis[MAX_ITEMS]; /* los que pasan el filtro */
    int nvis;
    grid_t g;
    int lang;           /* indice en LANGS */
    char game[96], game_name[96]; /* categoria (vacio = todas) */
    char cursor[256];   /* pagina siguiente, vacio = no hay mas */
    char err[160];
    int need_login;
    list_job_t job;
    task_t task;
    int busy, append, restart;
} list_t;

static list_t g_list[L_COUNT];
static int g_tab = T_EXPLORE;
static int g_game_open;               /* Categorias: dentro de una */
static int g_live_only;               /* Buscar: solo en directo */

typedef struct {
    char cursor[256];
    twitch_game_t out[48];
    int n;
    char err[160];
} games_job_t;
static struct {
    list_state_t state;
    twitch_game_t items[MAX_GAMES];
    int count;
    grid_t g;
    char cursor[256], err[160];
    games_job_t job;
    task_t task;
    int busy, append;
} g_games;

/* foco con botones: cuadricula, fila de filtros o campo de busqueda */
enum { FO_GRID, FO_BAR, FO_FIELD };
static struct { int zone, bar; float bar_scroll; } g_focus[T_COUNT];

enum {
    Z_NONE, Z_TAB, Z_ACCOUNT, Z_REFRESH, Z_CARD, Z_GAME, Z_BAR, Z_FIELD, Z_EMPTY_BTN, Z_GAME_BACK,
    Z_BLOCK, Z_ROW, Z_OK, Z_CANCEL, Z_ALT
};

static list_t *cur_list(void)
{
    switch (g_tab) {
    case T_EXPLORE:  return &g_list[L_EXPLORE];
    case T_FOLLOWED: return &g_list[L_FOLLOWED];
    case T_SEARCH:   return &g_list[L_SEARCH];
    default:         return g_game_open ? &g_list[L_GAME] : NULL;
    }
}

/* ---------------------------------------------------------- helpers */

static unsigned long long now_us(void) { return sceKernelGetProcessTimeWide(); }

static void toast(const char *msg)
{
    LOGI("aviso: %s", msg);
    snprintf(g_toast, sizeof(g_toast), "%s", msg);
    g_toast_until = now_us() + 3000000ULL;
}

static int net_connected(void)
{
    int st = 0;
    if (sceNetCtlInetGetState(&st) < 0)
        return 1; /* unknown: let the request decide */
    return st == SCE_NETCTL_STATE_CONNECTED;
}

static void ensure_data_dir(void)
{
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(DATA_DIR, 0777);
}

static void settings_load(void)
{
    char line[160];
    int nrec = 0;
    /* por defecto Explorar sale en espanol; Siguiendo y Buscar, sin filtro */
    g_list[L_EXPLORE].lang = lang_index("ES");
    FILE *f = fopen(SETTINGS_FILE, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
                line[--n] = 0;
            char *v = strchr(line, '=');
            if (!v)
                continue;
            *v++ = 0;
            if (!strcmp(line, "quality")) snprintf(g_pref_quality, sizeof(g_pref_quality), "%s", v);
            else if (!strcmp(line, "search")) snprintf(g_search, sizeof(g_search), "%.63s", v);
            else if (!strcmp(line, "chat")) g_chat_on = atoi(v) != 0;
            else if (!strcmp(line, "live_only")) g_live_only = atoi(v) != 0;
            else if (!strcmp(line, "lang_explore")) g_list[L_EXPLORE].lang = lang_index(v);
            else if (!strcmp(line, "lang_followed")) g_list[L_FOLLOWED].lang = lang_index(v);
            else if (!strcmp(line, "lang_search")) g_list[L_SEARCH].lang = lang_index(v);
            else if (!strcmp(line, "recent") && nrec < RECENTS && v[0]) snprintf(g_recent[nrec++], 64, "%.63s", v);
        }
        fclose(f);
    }
    g_list[L_GAME].lang = g_list[L_EXPLORE].lang;
}

static void settings_save(void)
{
    ensure_data_dir();
    FILE *f = fopen(SETTINGS_FILE, "w");
    if (!f)
        return;
    fprintf(f, "quality=%s\nsearch=%s\nchat=%d\nlive_only=%d\nlang_explore=%s\nlang_followed=%s\nlang_search=%s\n",
            g_pref_quality, g_search, g_chat_on, g_live_only, LANGS[g_list[L_EXPLORE].lang].code,
            LANGS[g_list[L_FOLLOWED].lang].code, LANGS[g_list[L_SEARCH].lang].code);
    for (int i = 0; i < RECENTS; i++)
        if (g_recent[i][0])
            fprintf(f, "recent=%s\n", g_recent[i]);
    fclose(f);
}

static void frame_begin(void)
{
    img_frame();
    ui_zones_clear();
    vita2d_start_drawing();
    vita2d_clear_screen();
}

static void frame_end(void)
{
    vita2d_end_drawing();
    vita2d_common_dialog_update();
    vita2d_swap_buffers();
}

/* ------------------------------------------------------- list loads */

static int list_job_run(void *arg, volatile int *abort_flag)
{
    list_job_t *j = arg;
    j->err[0] = 0;
    if (j->list == L_EXPLORE || j->list == L_GAME) {
        j->n = twitch_fetch_streams(j->lang, j->game, j->cursor, sizeof(j->cursor), j->oauth, j->out, MAX_PAGE,
                                    j->err, sizeof(j->err), abort_flag);
    } else {
        j->cursor[0] = 0;
        j->n = twitch_fetch_list(j->list == L_FOLLOWED ? TW_LIST_FOLLOWED : TW_LIST_SEARCH, j->query, j->oauth,
                                 j->out, MAX_PAGE, j->err, sizeof(j->err), abort_flag);
    }
    return j->n;
}

/* Explorar y las categorias llegan filtradas de Twitch; Siguiendo y Buscar se filtran aqui. */
static void list_filter(int l)
{
    list_t *t = &g_list[l];
    int local = l == L_FOLLOWED || l == L_SEARCH;
    const char *code = LANGS[t->lang].code;
    char cur[32] = "";
    if (t->g.sel < t->nvis)
        snprintf(cur, sizeof(cur), "%s", t->items[t->vis[t->g.sel]].login);
    t->nvis = 0;
    for (int i = 0; i < t->count; i++) {
        const twitch_stream_t *s = &t->items[i];
        if (local && code[0] && strcmp(s->lang, code))
            continue;
        if (l == L_SEARCH && g_live_only && !s->live)
            continue;
        t->vis[t->nvis++] = (short)i;
    }
    int sel = 0;
    for (int i = 0; i < t->nvis && cur[0]; i++) /* sigue en el mismo canal si aun esta */
        if (!strcmp(t->items[t->vis[i]].login, cur))
            sel = i;
    t->g.sel = sel;
}

static void list_load(int l, int append)
{
    list_t *t = &g_list[l];
    if (t->busy)
        return;
    t->need_login = 0;
    if (l == L_FOLLOWED && !g_logged) {
        t->state = LS_READY;
        t->count = t->nvis = 0;
        t->need_login = 1;
        return;
    }
    if (l == L_FOLLOWED && g_auth_checking) {
        t->state = LS_LOADING; /* started once the session check finishes */
        return;
    }
    if (l == L_SEARCH && !g_search[0]) {
        t->state = LS_EMPTY;
        t->count = t->nvis = 0;
        return;
    }
    if (!net_connected()) {
        if (append)
            return;
        t->state = LS_ERROR;
        t->count = t->nvis = 0;
        snprintf(t->err, sizeof(t->err), "Conecta la Vita a una red Wi-Fi e inténtalo de nuevo.");
        LOGW("%s: sin Wi-Fi", LIST_NAME[l]);
        return;
    }
    list_job_t *j = &t->job;
    j->list = l;
    snprintf(j->lang, sizeof(j->lang), "%s", LANGS[t->lang].code);
    snprintf(j->game, sizeof(j->game), "%s", t->game);
    snprintf(j->query, sizeof(j->query), "%s", g_search);
    snprintf(j->oauth, sizeof(j->oauth), "%s", g_logged ? g_auth.access : "");
    snprintf(j->cursor, sizeof(j->cursor), "%s", append ? t->cursor : "");
    t->append = append;
    if (task_start(&t->task, list_job_run, j) == 0) {
        t->busy = 1;
        if (t->state != LS_READY)
            t->state = LS_LOADING;
    } else if (!append && t->state != LS_READY) {
        t->state = LS_ERROR;
        snprintf(t->err, sizeof(t->err), "No se pudo iniciar la petición.");
    }
}

/* Vacia la lista y la pide otra vez (cambio de filtro o de busqueda). */
static void list_reset(int l)
{
    list_t *t = &g_list[l];
    t->count = t->nvis = 0;
    memset(&t->g, 0, sizeof(t->g));
    t->cursor[0] = 0;
    t->state = LS_LOADING;
    if (t->busy) {
        task_cancel(&t->task);
        t->restart = 1;
    } else {
        list_load(l, 0);
    }
}

static void lists_update(void)
{
    for (int l = 0; l < L_COUNT; l++) {
        list_t *t = &g_list[l];
        list_job_t *j = &t->job;
        if (!t->busy || !task_done(&t->task))
            continue;
        t->busy = 0;
        if (t->restart) {
            t->restart = 0;
            t->state = LS_LOADING;
            list_load(l, 0);
            continue;
        }
        if (j->n >= 0) {
            LOGI("%s: %d canales%s (idioma %s)", LIST_NAME[l], j->n, t->append ? " mas" : "", j->lang[0] ? j->lang : "todos");
            int first = t->append ? t->count : 0;
            int n = first;
            for (int i = 0; i < j->n && n < MAX_ITEMS; i++) {
                int dup = 0; /* los espectadores cambian entre paginas: algunos se repiten */
                for (int k = 0; k < n && !dup; k++)
                    dup = !strcmp(t->items[k].login, j->out[i].login);
                if (!dup)
                    t->items[n++] = j->out[i];
            }
            t->count = n;
            snprintf(t->cursor, sizeof(t->cursor), "%s", n < MAX_ITEMS && (n > first || !t->append) ? j->cursor : "");
            list_filter(l);
            t->state = LS_READY;
        } else if (j->n == -2) {
            LOGI("%s: hace falta iniciar sesion", LIST_NAME[l]);
            t->state = LS_READY;
            t->count = t->nvis = 0;
            t->need_login = 1;
        } else {
            if (!t->task.abort_flag)
                LOGE("%s: %s", LIST_NAME[l], j->err);
            snprintf(t->err, sizeof(t->err), "%s", j->err);
            if (t->append)
                t->cursor[0] = 0; /* no insistir; Actualizar empieza de nuevo */
            if (t->state == LS_READY && t->count > 0)
                toast(t->err); /* keep showing the old list */
            else
                t->state = LS_ERROR;
        }
    }
}

static int games_job_run(void *arg, volatile int *abort_flag)
{
    games_job_t *j = arg;
    j->err[0] = 0;
    return j->n = twitch_fetch_games(j->cursor, sizeof(j->cursor), j->out, 48, j->err, sizeof(j->err), abort_flag);
}

static void games_load(int append)
{
    if (g_games.busy)
        return;
    if (!net_connected()) {
        if (!append && !g_games.count) {
            g_games.state = LS_ERROR;
            snprintf(g_games.err, sizeof(g_games.err), "Conecta la Vita a una red Wi-Fi e inténtalo de nuevo.");
        }
        return;
    }
    snprintf(g_games.job.cursor, sizeof(g_games.job.cursor), "%s", append ? g_games.cursor : "");
    g_games.append = append;
    if (task_start(&g_games.task, games_job_run, &g_games.job) == 0) {
        g_games.busy = 1;
        if (!g_games.count)
            g_games.state = LS_LOADING;
    }
}

static void games_update(void)
{
    games_job_t *j = &g_games.job;
    if (!g_games.busy || !task_done(&g_games.task))
        return;
    g_games.busy = 0;
    if (j->n < 0) {
        LOGE("Categorias: %s", j->err);
        snprintf(g_games.err, sizeof(g_games.err), "%s", j->err);
        g_games.cursor[0] = 0;
        if (!g_games.count)
            g_games.state = LS_ERROR;
        return;
    }
    int first = g_games.append ? g_games.count : 0, n = first;
    for (int i = 0; i < j->n && n < MAX_GAMES; i++) {
        int dup = 0;
        for (int k = 0; k < first && !dup; k++)
            dup = !strcmp(g_games.items[k].name, j->out[i].name);
        if (!dup)
            g_games.items[n++] = j->out[i];
    }
    g_games.count = n;
    if (g_games.g.sel >= n)
        g_games.g.sel = 0;
    snprintf(g_games.cursor, sizeof(g_games.cursor), "%s", n < MAX_GAMES && n > first ? j->cursor : "");
    g_games.state = LS_READY;
    LOGI("Categorias: %d", n);
}

/* ----------------------------------------------------- auth checking */

typedef struct {
    auth_t a;
    char err[160];
} auth_job_t;
static auth_job_t g_auth_job;

static int auth_check_run(void *arg, volatile int *abort_flag)
{
    auth_job_t *j = arg;
    return auth_ensure_valid(&j->a, j->err, sizeof(j->err), abort_flag);
}

static void auth_update(void)
{
    if (!g_auth_checking || !task_done(&g_auth_task))
        return;
    g_auth_checking = 0;
    int r = g_auth_task.result;
    if (r == 0)
        LOGI("sesion valida: @%s", g_auth_job.a.login);
    else
        LOGE("comprobacion de sesion fallida (%d): %s", r, g_auth_job.err);
    if (r == 0) {
        g_auth = g_auth_job.a;
        auth_save(&g_auth, AUTH_FILE);
    } else if (r == -1) {
        g_logged = 0;
        memset(&g_auth, 0, sizeof(g_auth));
        sceIoRemove(AUTH_FILE);
        toast(g_auth_job.err);
    }
    if (g_list[L_FOLLOWED].state == LS_LOADING || g_tab == T_FOLLOWED)
        list_load(L_FOLLOWED, 0);
}

/* ----------------------------------------------------- cuadriculas */

typedef struct { int cols, w, h, gap, pitch, n; grid_t *g; int more; } grid_info_t;

/* Las categorias no llevan fila de filtros: empiezan mas arriba. */
static int grid_top(void) { return cur_list() ? GRID_Y : 80; }

static grid_info_t grid_info(void)
{
    list_t *l = cur_list();
    if (l)
        return (grid_info_t){ 3, CARD_W, THUMB_H + 62, 16, THUMB_H + 76, l->state == LS_READY ? l->nvis : 0, &l->g,
                              l->cursor[0] && l->state == LS_READY };
    return (grid_info_t){ 6, BOX_W, BOX_H + 48, 16, BOX_H + 60, g_games.state == LS_READY ? g_games.count : 0,
                          &g_games.g, g_games.cursor[0] != 0 };
}

static float grid_max_scroll(const grid_info_t *i)
{
    float h = (float)((i->n + i->cols - 1) / i->cols * i->pitch + (i->more ? 50 : 24));
    float m = h - (SCREEN_H - grid_top());
    return m > 0 ? m : 0;
}

/* Arrastre con inercia, rebote en los extremos y seguimiento de la seleccion.
 * Devuelve 1 si se solto tirando hacia abajo (actualizar). */
static int grid_physics(void)
{
    grid_info_t gi = grid_info();
    grid_t *g = gi.g;
    float max = grid_max_scroll(&gi);
    int refresh = 0;
    if (g_in.dragging == 1 && g_in.sx > RAIL_W && g_in.sy > grid_top() - 14) {
        float d = (float)-g_in.dy;
        if (g->scroll < 0 || g->scroll > max)
            d *= 0.45f;
        g->scroll += d;
        g->vel = g->vel * 0.5f + (float)-g_in.dy * 0.5f;
        g->follow = 0;
        return 0;
    }
    if (g_in.released == 1 && g->scroll < -56)
        refresh = 1;
    if (g_in.touching)
        g->vel = 0; /* un toque frena la lista */
    if (g->follow) {
        int row = gi.n ? g->sel / gi.cols : 0;
        float y = (float)(row * gi.pitch), view = (float)(SCREEN_H - grid_top() - 40), t = g->scroll;
        if (y < t) t = y;
        if (y + gi.h > t + view) t = y + gi.h - view;
        if (t > max) t = max;
        g->scroll += (t - g->scroll) * 0.28f;
        if (t - g->scroll < 0.6f && g->scroll - t < 0.6f)
            g->scroll = t;
        g->vel = 0;
    } else {
        g->scroll += g->vel;
        g->vel *= 0.95f;
        if (g->vel < 0.3f && g->vel > -0.3f) g->vel = 0;
        if (g->scroll < 0) { g->scroll *= 0.75f; g->vel = 0; if (g->scroll > -0.6f) g->scroll = 0; }
        if (g->scroll > max) { g->scroll += (max - g->scroll) * 0.25f; g->vel = 0; if (g->scroll < max + 0.6f) g->scroll = max; }
    }
    return refresh;
}

/* pide otra pagina cuando queda poco por ver */
static void grid_more(void)
{
    grid_info_t gi = grid_info();
    if (!gi.more || gi.g->scroll < grid_max_scroll(&gi) - 2 * gi.pitch)
        return;
    if (cur_list())
        list_load((int)(cur_list() - g_list), 1);
    else
        games_load(1);
}

/* ---------------------------------------------------------- dibujo */

static void draw_avatar(const char *url, const char *name, int x, int y, int size, unsigned bg)
{
    vita2d_texture *t = img_get(url);
    if (t) {
        ui_image(t, x, y, size, size, size / 2, bg);
        return;
    }
    ui_rrect(x, y, size, size, size / 2, C_PURPLE_D);
    char ini[2] = { name && name[0] > 32 && name[0] < 127 ? (char)(name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0]) : '?', 0 };
    int fs = size > 50 ? 30 : 16;
    ui_text_center(F_BOLD, fs, x + size / 2, y + size / 2 + fs * 35 / 100, C_WHITE, ini);
}

static int sel_visible(void) { return !g_touch_mode && g_focus[g_tab].zone == FO_GRID; }

static void draw_card(const twitch_stream_t *s, int i, int x, int y, int selected, int tag_lang)
{
    char line[256], v[32];
    int down = ui_zone_down(&g_in, Z_CARD, i);
    unsigned back = selected ? C_PURPLE : down ? C_PANEL2 : C_BG;

    if (back != C_BG)
        ui_rrect(x - 4, y - 4, CARD_W + 8, THUMB_H + 8, 14, back);

    vita2d_texture *tex = s->live ? img_get(s->preview) : NULL;
    if (tex) {
        ui_image(tex, x, y, CARD_W, THUMB_H, 10, back);
    } else {
        ui_rrect(x, y, CARD_W, THUMB_H, 10, C_PANEL);
        if (!s->live) {
            draw_avatar(s->avatar, s->display, x + CARD_W / 2 - 36, y + 24, 72, C_PANEL);
            ui_text_center(F_REG, 15, x + CARD_W / 2, y + THUMB_H - 24, C_GREY, "Desconectado");
        } else {
            ui_icon(IC_SIGNAL, x + CARD_W / 2, y + THUMB_H / 2, 28, C_DIM);
        }
    }
    if (s->live) {
        ui_fmt_viewers(s->viewers, v, sizeof(v));
        int w = ui_text_w(F_BOLD, 14, v);
        ui_rrect(x + 8, y + THUMB_H - 32, w + 32, 24, 12, C_SHADE);
        ui_rrect(x + 17, y + THUMB_H - 24, 8, 8, 4, C_RED);
        ui_text(F_BOLD, 14, x + 31, y + THUMB_H - 15, C_WHITE, v);
        if (tag_lang && s->lang[0]) {
            w = ui_text_w(F_BOLD, 12, s->lang);
            ui_rrect(x + CARD_W - w - 24, y + 8, w + 16, 20, 10, C_SHADE);
            ui_text(F_BOLD, 12, x + CARD_W - w - 16, y + 22, C_WHITE, s->lang);
        }
    }

    int ty = y + THUMB_H + 10, tx = x;
    if (s->live) {
        draw_avatar(s->avatar, s->display, x, ty, 38, C_BG);
        tx += 48;
    }
    ui_clean_text(s->live && s->title[0] ? s->title : s->display, line, sizeof(line));
    ui_text_fit(F_BOLD, 16, tx, ty + 14, x + CARD_W - tx, C_WHITE, line);
    ui_clean_text(s->live ? s->display : s->login, line, sizeof(line));
    ui_text_fit(F_REG, 14, tx, ty + 32, x + CARD_W - tx, C_LILAC, line);
    if (s->live && s->game[0]) {
        ui_clean_text(s->game, line, sizeof(line));
        ui_text_fit(F_REG, 13, tx, ty + 48, x + CARD_W - tx, C_DIM, line);
    }
    ui_zone(Z_CARD, i, x, y, CARD_W, THUMB_H + 62);
}

static void draw_game(const twitch_game_t *g, int i, int x, int y, int selected)
{
    char line[160], v[32];
    unsigned back = selected ? C_PURPLE : ui_zone_down(&g_in, Z_GAME, i) ? C_PANEL2 : C_BG;
    if (back != C_BG)
        ui_rrect(x - 4, y - 4, BOX_W + 8, BOX_H + 8, 14, back);
    vita2d_texture *t = img_get(g->box);
    if (t) {
        ui_image(t, x, y, BOX_W, BOX_H, 10, back);
    } else {
        ui_rrect(x, y, BOX_W, BOX_H, 10, C_PANEL);
        ui_icon(IC_GRID, x + BOX_W / 2, y + BOX_H / 2, 28, C_DIM);
    }
    ui_clean_text(g->display, line, sizeof(line));
    ui_text_fit(F_BOLD, 15, x, y + BOX_H + 20, BOX_W, C_WHITE, line);
    ui_fmt_viewers(g->viewers, v, sizeof(v));
    ui_rrect(x, y + BOX_H + 30, 8, 8, 4, C_RED);
    ui_text(F_REG, 14, x + 14, y + BOX_H + 39, C_GREY, v);
    ui_zone(Z_GAME, i, x, y, BOX_W, BOX_H + 46);
}

/* --- fila de filtros --- */

enum { B_LANG, B_ALL, B_GAME, B_LIVE, B_EXACT, B_RECENT };
typedef struct { int act, arg, icon, chevron, on; char label[64]; int x, w; } bar_item_t;
static bar_item_t g_bar[24];
static int g_nbar;

static void bar_add(int act, int arg, int icon, int chevron, int on, const char *label)
{
    if (g_nbar >= (int)(sizeof(g_bar) / sizeof(g_bar[0])))
        return;
    bar_item_t *b = &g_bar[g_nbar];
    b->act = act;
    b->arg = arg;
    b->icon = icon;
    b->chevron = chevron;
    b->on = on;
    ui_clean_text(label, b->label, 40);
    b->x = g_nbar ? b[-1].x + b[-1].w + 8 : 0;
    b->w = ui_text_w(F_BOLD, 15, b->label) + 30 + (icon >= 0 ? 24 : 0) + (chevron ? 20 : 0);
    g_nbar++;
}

static void bar_build(void)
{
    list_t *l = cur_list();
    char s[96];
    g_nbar = 0;
    if (!l)
        return;
    if (!(l == &g_list[L_FOLLOWED] && l->need_login)) {
        snprintf(s, sizeof(s), "%s", l->lang ? LANGS[l->lang].name : "Todos los idiomas");
        bar_add(B_LANG, 0, IC_GLOBE, 1, l->lang != 0, s);
    }
    if (l == &g_list[L_EXPLORE] && g_games.count) {
        int shown = !l->game[0];
        bar_add(B_ALL, 0, -1, 0, !l->game[0], "Todo");
        for (int i = 0; i < g_games.count && i < 14; i++) {
            int on = !strcmp(g_games.items[i].name, l->game);
            shown |= on;
            bar_add(B_GAME, i, -1, 0, on, g_games.items[i].display);
        }
        if (!shown) /* la categoria elegida ya no esta entre las primeras */
            bar_add(B_GAME, -1, -1, 0, 1, l->game_name);
    }
    if (l == &g_list[L_SEARCH]) {
        bar_add(B_LIVE, 0, g_live_only ? IC_CHECK : IC_SIGNAL, 0, g_live_only, "Solo en directo");
        char login[32];
        if (g_search[0] && twitch_sanitize_login(g_search, login, sizeof(login)) >= 3) {
            snprintf(s, sizeof(s), "Abrir %s", login);
            bar_add(B_EXACT, 0, IC_AT, 0, 0, s);
        }
        for (int i = 0; i < RECENTS; i++)
            if (g_recent[i][0] && strcmp(g_recent[i], g_search))
                bar_add(B_RECENT, i, IC_RECENT, 0, 0, g_recent[i]);
    }
    if (g_focus[g_tab].bar >= g_nbar)
        g_focus[g_tab].bar = g_nbar ? g_nbar - 1 : 0;
}

static void bar_physics(void)
{
    if (!g_nbar)
        return;
    float *s = &g_focus[g_tab].bar_scroll;
    float max = (float)(g_bar[g_nbar - 1].x + g_bar[g_nbar - 1].w - CW);
    if (max < 0) max = 0;
    if (g_in.dragging == 2 && g_in.sy > BAR_Y - 12 && g_in.sy < BAR_Y + BAR_H + 12 && g_in.sx > RAIL_W)
        *s -= (float)g_in.dx;
    if (!g_touch_mode && g_focus[g_tab].zone == FO_BAR) {
        bar_item_t *b = &g_bar[g_focus[g_tab].bar];
        float t = *s;
        if (b->x - 40 < t) t = (float)b->x - 40;
        if (b->x + b->w + 40 > t + CW) t = (float)(b->x + b->w + 40 - CW);
        *s += (t - *s) * 0.3f;
    }
    if (*s > max) *s = max;
    if (*s < 0) *s = 0;
}

static void draw_bar(void)
{
    int focus = !g_touch_mode && g_focus[g_tab].zone == FO_BAR;
    float sc = g_focus[g_tab].bar_scroll;
    for (int i = 0; i < g_nbar; i++) {
        bar_item_t *b = &g_bar[i];
        int x = CX + b->x - (int)sc;
        if (x + b->w < RAIL_W || x > SCREEN_W)
            continue;
        int sel = focus && i == g_focus[g_tab].bar;
        unsigned bg = b->on ? C_WHITE : ui_zone_down(&g_in, Z_BAR, i) ? C_PANEL2 : C_PANEL;
        unsigned fg = b->on ? C_BG : C_WHITE;
        if (b->act == B_LANG && b->on) { bg = C_PURPLE; fg = C_WHITE; }
        if (sel) {
            ui_rrect(x - 4, BAR_Y - 4, b->w + 8, BAR_H + 8, 22, C_LILAC);
            ui_rrect(x - 2, BAR_Y - 2, b->w + 4, BAR_H + 4, 19, C_BG);
        }
        ui_rrect(x, BAR_Y, b->w, BAR_H, 18, bg);
        int tx = x + 15;
        if (b->icon >= 0) {
            ui_icon(b->icon, x + 23, BAR_Y + BAR_H / 2, 20, fg);
            tx += 24;
        }
        ui_text(F_BOLD, 15, tx, BAR_Y + 23, fg, b->label);
        if (b->chevron)
            ui_icon(IC_DOWN, x + b->w - 20, BAR_Y + BAR_H / 2 + 1, 16, fg);
        ui_zone(Z_BAR, i, x, BAR_Y - 8, b->w, BAR_H + 16);
    }
    /* el borde derecho se desvanece: hay mas filtros */
    if (g_nbar && g_bar[g_nbar - 1].x + g_bar[g_nbar - 1].w - (int)sc > CW + 20)
        for (int i = 0; i < 6; i++)
            vita2d_draw_rectangle(SCREEN_W - 48 + i * 8, BAR_Y - 5, 8, BAR_H + 10, (C_BG & 0x00FFFFFFu) | (unsigned)(30 + i * 42) << 24);
}

/* --- marco: menu lateral y cabecera --- */

static void draw_rail(void)
{
    vita2d_draw_rectangle(0, 0, RAIL_W, SCREEN_H, C_SURFACE);
    ui_zone(Z_BLOCK, 0, 0, 0, RAIL_W, SCREEN_H);
    ui_rrect(18, 14, 48, 48, 14, C_PURPLE);
    ui_logo(24, 20, 36);
    for (int t = 0; t < T_COUNT; t++) {
        int y = 82 + t * 74, on = t == g_tab;
        if (on || ui_zone_down(&g_in, Z_TAB, t))
            ui_rrect(6, y, RAIL_W - 12, 66, 16, on ? RGBA8(62, 40, 100, 255) : C_PANEL);
        ui_icon(TABS[t].icon, RAIL_W / 2, y + 25, 28, on ? C_WHITE : C_GREY);
        ui_text_center(on ? F_BOLD : F_REG, 12, RAIL_W / 2, y + 55, on ? C_WHITE : C_GREY, TABS[t].name);
        ui_zone(Z_TAB, t, 0, y - 4, RAIL_W, 74);
    }
    int y = 458;
    if (ui_zone_down(&g_in, Z_ACCOUNT, 0))
        ui_rrect(6, y, RAIL_W - 12, 78, 16, C_PANEL);
    if (g_logged) {
        draw_avatar(g_auth.avatar, g_auth.display, RAIL_W / 2 - 22, y + 6, 44, ui_zone_down(&g_in, Z_ACCOUNT, 0) ? C_PANEL : C_SURFACE);
        if (g_auth_checking)
            ui_spinner(RAIL_W / 2, y + 28, 12, C_WHITE);
    } else {
        ui_rrect(RAIL_W / 2 - 22, y + 6, 44, 44, 22, C_PANEL);
        ui_icon(IC_USER, RAIL_W / 2, y + 28, 26, C_WHITE);
    }
    ui_text_center(F_REG, 12, RAIL_W / 2, y + 67, C_GREY, g_logged ? "Cuenta" : "Entrar");
    ui_zone(Z_ACCOUNT, 0, 0, y - 6, RAIL_W, 92);
}

static void draw_status(void)
{
    static SceDateTime dt;
    static int bat = -1;
    static unsigned long long next;
    if (now_us() >= next) {
        sceRtcGetCurrentClockLocalTime(&dt);
        bat = scePowerGetBatteryLifePercent();
        next = now_us() + 5000000ULL;
    }
    list_t *l = cur_list();
    int busy = l ? l->busy && !l->append && l->count : g_games.busy && !g_games.append && g_games.count;
    ui_rrect(902, 18, 38, 38, 19, ui_zone_down(&g_in, Z_REFRESH, 0) ? C_PANEL2 : C_PANEL);
    if (busy) ui_spinner(921, 37, 10, C_WHITE);
    else ui_icon(IC_REFRESH, 921, 36, 20, C_WHITE);
    ui_zone(Z_REFRESH, 0, 892, 6, 68, 58);
    if (g_tab == T_SEARCH)
        return;
    char s[16];
    if (bat >= 0) {
        ui_rrect(860, 30, 26, 14, 4, C_DIM);
        ui_rrect(886, 34, 3, 6, 1, C_DIM);
        vita2d_draw_rectangle(862, 32, 22, 10, C_BG);
        vita2d_draw_rectangle(863, 33, 20.0f * (bat > 100 ? 100 : bat) / 100, 8, bat <= 15 ? C_RED : C_GREY);
    }
    snprintf(s, sizeof(s), "%d:%02d", dt.hour, dt.minute);
    ui_text(F_BOLD, 16, 850 - ui_text_w(F_BOLD, 16, s), 43, C_GREY, s);
}

static void draw_field(void)
{
    int focus = !g_touch_mode && g_focus[T_SEARCH].zone == FO_FIELD, w = 780;
    if (focus)
        ui_rrect(CX - 3, 12, w + 6, 50, 25, C_PURPLE);
    ui_rrect(CX, 15, w, 44, 22, ui_zone_down(&g_in, Z_FIELD, 0) ? C_PANEL2 : C_PANEL);
    ui_icon(IC_SEARCH, CX + 26, 37, 22, C_GREY);
    if (g_search[0]) ui_text_fit(F_BOLD, 18, CX + 50, 43, w - 80, C_WHITE, g_search);
    else ui_text(F_REG, 18, CX + 50, 43, C_DIM, "Busca un canal por nombre");
    ui_zone(Z_FIELD, 0, CX, 6, w, 58);
}

static void draw_hints(void)
{
    if (g_touch_mode)
        return;
    unsigned bg = C_BG & 0x00FFFFFFu;
    ui_gradient(RAIL_W, SCREEN_H - 62, SCREEN_W - RAIL_W, 32, bg, C_BG);
    vita2d_draw_rectangle(RAIL_W, SCREEN_H - 30, SCREEN_W - RAIL_W, 30, C_BG);
    int x = CX, y = SCREEN_H - 10, z = g_focus[g_tab].zone;
    x += ui_hint_icon(x, y, g_ic_ok, z == FO_FIELD ? "Escribir" : z == FO_BAR ? "Elegir" : cur_list() ? "Ver" : "Abrir");
    if (g_tab == T_CATS && g_game_open)
        x += ui_hint_icon(x, y, g_ic_back, "Volver");
    if (cur_list())
        x += ui_hint_icon(x, y, IC_SQUARE, "Idioma");
    x += ui_hint_icon(x, y, IC_TRIANGLE, "Actualizar");
    x += ui_hint_key(x, y, "L / R", "Sección");
    x += ui_hint_key(x, y, "SELECT", "Cuenta");
    ui_hint_key(x, y, "START", "Salir");
}

/* Pantalla sin contenido: icono, texto y, si hace falta, un boton. */
static void draw_empty(int icon, const char *title, const char *msg, const char *button)
{
    int cx = CX + CW / 2, y = 176;
    ui_rrect(cx - 36, y, 72, 72, 36, C_PANEL);
    ui_icon(icon, cx, y + 36, 34, C_LILAC);
    ui_text_center(F_BOLD, 24, cx, y + 114, C_WHITE, title);
    int n = msg ? ui_text_wrap(F_REG, 17, cx, y + 144, 560, 24, 3, 1, C_GREY, msg) : 0;
    if (button) {
        int w = ui_text_w(F_BOLD, 18, button) + 56, by = y + 138 + n * 24;
        if (!g_touch_mode && g_focus[g_tab].zone == FO_GRID) {
            ui_rrect(cx - w / 2 - 4, by - 4, w + 8, 56, 28, C_LILAC);
            ui_rrect(cx - w / 2 - 2, by - 2, w + 4, 52, 26, C_BG);
        }
        ui_rrect(cx - w / 2, by, w, 48, 24, ui_zone_down(&g_in, Z_EMPTY_BTN, 0) ? C_PURPLE_D : C_PURPLE);
        ui_text_center(F_BOLD, 18, cx, by + 30, C_WHITE, button);
        ui_zone(Z_EMPTY_BTN, 0, cx - w / 2 - 10, by - 8, w + 20, 64);
    }
}

static void draw_skeleton(const grid_info_t *gi)
{
    int t = (int)(now_us() / 20000ULL % 100), k = t < 50 ? t : 100 - t; /* latido suave */
    unsigned c = RGBA8(26 + k / 4, 26 + k / 4, 31 + k / 4, 255);
    for (int i = 0; i < gi->cols * 2; i++) {
        int x = CX + i % gi->cols * (gi->w + gi->gap), y = grid_top() + i / gi->cols * gi->pitch;
        if (gi->cols == 3) {
            ui_rrect(x, y, CARD_W, THUMB_H, 10, c);
            ui_rrect(x, y + THUMB_H + 10, 38, 38, 19, c);
            ui_rrect(x + 48, y + THUMB_H + 13, 190, 12, 6, c);
            ui_rrect(x + 48, y + THUMB_H + 34, 110, 10, 4, c);
        } else {
            ui_rrect(x, y, BOX_W, BOX_H, 10, c);
            ui_rrect(x, y + BOX_H + 12, 90, 12, 6, c);
        }
    }
}

static void draw_content(void)
{
    list_t *l = cur_list();
    grid_info_t gi = grid_info();
    int state = l ? (int)l->state : (int)g_games.state;
    char buf[200];

    if (gi.n > 0) {
        int sc = (int)gi.g->scroll;
        for (int i = 0; i < gi.n; i++) {
            int x = CX + i % gi.cols * (gi.w + gi.gap), y = grid_top() + i / gi.cols * gi.pitch - sc;
            const twitch_stream_t *s = l ? &l->items[l->vis[i]] : NULL;
            if (y + gi.h < 60 || y > SCREEN_H) {
                /* off screen: preload the next rows (and one above) */
                if (y + gi.h >= 60 - gi.pitch && y <= SCREEN_H + 2 * gi.pitch) {
                    if (s && s->live) img_prefetch(s->preview);
                    img_prefetch(s ? s->avatar : g_games.items[i].box);
                }
                continue;
            }
            int sel = sel_visible() && i == gi.g->sel;
            if (s) draw_card(s, i, x, y, sel, l->lang == 0);
            else draw_game(&g_games.items[i], i, x, y, sel);
        }
        if (gi.more)
            ui_spinner(CX + CW / 2, grid_top() + (gi.n + gi.cols - 1) / gi.cols * gi.pitch - sc + 14, 11, C_LILAC);
        if (sc < -8) { /* tirar para actualizar */
            ui_icon(IC_REFRESH, CX + CW / 2 - 60, grid_top() - 14 - sc / 2, 20, sc < -56 ? C_LILAC : C_DIM);
            ui_text(F_REG, 15, CX + CW / 2 - 42, grid_top() - 9 - sc / 2, sc < -56 ? C_WHITE : C_DIM, sc < -56 ? "Suelta para actualizar" : "Tira para actualizar");
        }
        return;
    }
    if (l && l->need_login)
        draw_empty(IC_HEART, "Tus canales, aquí", "Inicia sesión para ver quién está en directo. No hace falta escribir la contraseña en la Vita.", "Iniciar sesión");
    else if (state == LS_LOADING)
        draw_skeleton(&gi);
    else if (state == LS_ERROR)
        draw_empty(IC_SIGNAL, "No se pudo cargar", l ? l->err : g_games.err, "Reintentar");
    else if (g_tab == T_SEARCH && !g_search[0])
        draw_empty(IC_SEARCH, "¿A quién quieres ver?", "Escribe el nombre de un canal. Puedes filtrar por idioma o dejar solo los que están en directo.", "Escribir");
    else if (state == LS_READY) {
        if (l && l->count > 0) { /* hay canales, pero el filtro los quita todos */
            snprintf(buf, sizeof(buf), "Hay %d canales, pero ninguno pasa el filtro%s%s.", l->count, l->lang ? " de idioma: " : "", l->lang ? LANGS[l->lang].name : "");
            draw_empty(IC_GLOBE, "Nada con ese filtro", buf, "Quitar filtros");
        } else if (g_tab == T_FOLLOWED)
            draw_empty(IC_HEART, "Nadie en directo ahora mismo", "Ninguno de los canales que sigues está emitiendo.", "Explorar directos");
        else if (g_tab == T_SEARCH)
            draw_empty(IC_SEARCH, "Sin resultados", "Prueba con otro nombre.", "Escribir");
        else
            draw_empty(IC_SIGNAL, "No hay directos aquí", l && l->lang ? "Nadie emite ahora en ese idioma." : NULL, l && l->lang ? "Ver todos los idiomas" : "Reintentar");
    }
}

static void draw_home(void)
{
    list_t *l = cur_list();
    char s[128];
    vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, C_BG);
    bar_build();
    draw_content();

    /* cabecera, por encima de la cuadricula */
    int hh = g_nbar ? GRID_Y - 10 : 66;
    vita2d_draw_rectangle(RAIL_W, 0, SCREEN_W - RAIL_W, hh, C_BG);
    ui_gradient(RAIL_W, hh, SCREEN_W - RAIL_W, 10, C_BG, C_BG & 0x00FFFFFFu);
    ui_zone(Z_BLOCK, 0, RAIL_W, 0, SCREEN_W - RAIL_W, hh);
    if (g_tab == T_SEARCH) {
        draw_field();
    } else if (g_tab == T_CATS && g_game_open) {
        ui_rrect(CX, 18, 38, 38, 19, ui_zone_down(&g_in, Z_GAME_BACK, 0) ? C_PANEL2 : C_PANEL);
        ui_icon(IC_BACK, CX + 18, 37, 22, C_WHITE);
        ui_zone(Z_GAME_BACK, 0, RAIL_W, 4, 72, 62);
        ui_clean_text(l->game_name, s, sizeof(s));
        ui_text_fit(F_BOLD, 28, CX + 52, 47, 600, C_WHITE, s);
    } else {
        ui_text(F_BOLD, 28, CX, 47, C_WHITE, TABS[g_tab].name);
        if (g_tab == T_FOLLOWED && l->nvis > 0) {
            snprintf(s, sizeof(s), "%d en directo", l->nvis);
            ui_text(F_REG, 16, CX + ui_text_w(F_BOLD, 28, TABS[g_tab].name) + 14, 46, C_DIM, s);
        } else if (g_tab == T_EXPLORE && l->game[0]) {
            ui_clean_text(l->game_name, s, sizeof(s));
            ui_text_fit(F_REG, 18, CX + ui_text_w(F_BOLD, 28, TABS[g_tab].name) + 14, 46, 480, C_LILAC, s);
        }
    }
    draw_bar();
    draw_status();
    draw_hints();
    draw_rail();

    if (g_toast[0] && now_us() < g_toast_until) {
        int w = ui_text_w(F_BOLD, 16, g_toast) + 44;
        if (w > CW) w = CW;
        ui_rrect(CX + (CW - w) / 2, SCREEN_H - 92, w, 44, 22, C_PANEL2);
        ui_text_fit(F_BOLD, 16, CX + (CW - w) / 2 + 22, SCREEN_H - 64, w - 44, C_WHITE, g_toast);
    }
}

/* ---------------------------------------------------------- ventanas */

static void input_step(void)
{
    ui_input_poll(&g_in);
    if (g_in.touching || g_in.tap) g_touch_mode = 1;
    else if (g_in.pressed) g_touch_mode = 0;
}

/* Un paso de una ventana: Z_OK / Z_CANCEL / Z_ALT con botones, o la zona tocada. */
static int modal_event(int *arg)
{
    input_step();
    int id = ui_zone_hit(&g_in, arg);
    if (g_in.pressed & g_btn_ok) id = Z_OK;
    if (g_in.pressed & g_btn_back) id = Z_CANCEL;
    if (g_in.pressed & SCE_CTRL_TRIANGLE) id = Z_ALT;
    return id;
}

/* Oscurece el fondo y dibuja la caja centrada. Tocar fuera cierra. */
static void draw_modal_box(int w, int h, int *ox, int *oy)
{
    vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, C_SCRIM);
    int x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    ui_zones_clear();
    ui_zone(Z_CANCEL, 0, 0, 0, SCREEN_W, SCREEN_H);
    ui_zone(Z_BLOCK, 0, x, y, w, h);
    ui_rrect(x, y, w, h, 22, C_SURFACE);
    *ox = x;
    *oy = y;
}

static void modal_close_button(int x, int y, int w)
{
    ui_rrect(x + w - 58, y + 18, 38, 38, 19, ui_zone_down(&g_in, Z_CANCEL, 1) ? C_PANEL2 : C_PANEL);
    ui_icon(IC_CLOSE, x + w - 39, y + 37, 20, C_WHITE);
    ui_zone(Z_CANCEL, 1, x + w - 74, y, 74, 70);
}

/* Boton ancho; icono del boton fisico cuando se usa el mando. */
static void modal_button(int id, int x, int y, int w, int icon, int main_btn, const char *label)
{
    unsigned c = main_btn ? (ui_zone_down(&g_in, id, 0) ? C_PURPLE_D : C_PURPLE) : ui_zone_down(&g_in, id, 0) ? C_PANEL2 : C_PANEL;
    int tw = ui_text_w(F_BOLD, 17, label), ic = g_touch_mode ? 0 : 28;
    ui_rrect(x, y, w, 48, 24, c);
    if (ic) ui_icon(icon, x + (w - tw - ic) / 2 + 10, y + 24, 22, C_WHITE);
    ui_text(F_BOLD, 17, x + (w - tw - ic) / 2 + ic, y + 30, C_WHITE, label);
    ui_zone(id, 0, x - 6, y - 8, w + 12, 64);
}

static void modal_message(const char *title, const char *msg)
{
    LOGE("mensaje en pantalla: %s: %s", title, msg);
    ui_zones_clear();
    for (;;) {
        int id = modal_event(NULL);
        if (id == Z_OK || id == Z_CANCEL)
            return;
        frame_begin();
        draw_home();
        int x, y;
        draw_modal_box(540, 236, &x, &y);
        ui_text_fit(F_BOLD, 24, x + 30, y + 52, 480, C_WHITE, title);
        ui_text_wrap(F_REG, 17, x + 30, y + 86, 480, 24, 3, 0, C_GREY, msg);
        modal_button(Z_OK, x + 30, y + 166, 480, g_ic_ok, 1, "Aceptar");
        frame_end();
    }
}

/* Runs a task while showing a spinner over the home screen.
 * Returns 0 when it finished, -1 if the user cancelled. */
static int run_with_spinner(task_t *t, task_fn fn, void *arg, const char *msg)
{
    if (task_start(t, fn, arg) < 0)
        return -1;
    ui_zones_clear();
    for (;;) {
        if (modal_event(NULL) == Z_CANCEL) {
            task_cancel(t);
            /* keep drawing while the worker notices the cancellation */
            while (!task_done(t)) {
                frame_begin(); draw_home(); frame_end();
            }
            return -1;
        }
        if (task_done(t))
            return 0;
        lists_update();
        games_update();
        frame_begin();
        draw_home();
        int x, y;
        draw_modal_box(420, 176, &x, &y);
        ui_spinner(x + 50, y + 56, 15, C_LILAC);
        ui_text_fit(F_BOLD, 19, x + 86, y + 63, 310, C_WHITE, msg);
        modal_button(Z_CANCEL, x + 30, y + 106, 360, g_ic_back, 0, "Cancelar");
        frame_end();
    }
}

/* Cuadricula de idiomas. Devuelve el indice o -1. */
static int lang_modal(int cur)
{
    const int cols = 3, bw = 196, bh = 52, w = 660, h = 348;
    int sel = cur, arg = 0;
    ui_zones_clear();
    for (;;) {
        int id = modal_event(&arg);
        if (g_in.pressed & SCE_CTRL_LEFT && sel % cols > 0) sel--;
        if (g_in.pressed & SCE_CTRL_RIGHT && sel % cols < cols - 1 && sel + 1 < NLANGS) sel++;
        if (g_in.pressed & SCE_CTRL_UP && sel >= cols) sel -= cols;
        if (g_in.pressed & SCE_CTRL_DOWN && sel + cols < NLANGS) sel += cols;
        if (id == Z_ROW) return arg;
        if (id == Z_OK) return sel;
        if (id == Z_CANCEL || g_in.pressed & SCE_CTRL_SQUARE) return -1;
        lists_update();
        games_update();
        frame_begin();
        draw_home();
        int x, y;
        draw_modal_box(w, h, &x, &y);
        ui_text(F_BOLD, 24, x + 28, y + 46, C_WHITE, "Idioma de los canales");
        modal_close_button(x, y, w);
        for (int i = 0; i < NLANGS; i++) {
            int bx = x + 24 + i % cols * (bw + 12), by = y + 78 + i / cols * (bh + 10);
            if (!g_touch_mode && i == sel) {
                ui_rrect(bx - 4, by - 4, bw + 8, bh + 8, 18, C_LILAC);
                ui_rrect(bx - 2, by - 2, bw + 4, bh + 4, 16, C_SURFACE);
            }
            ui_rrect(bx, by, bw, bh, 14, i == cur ? C_PURPLE : ui_zone_down(&g_in, Z_ROW, i) ? C_PANEL2 : C_PANEL);
            if (i == 0) ui_icon(IC_GLOBE, bx + 28, by + bh / 2, 20, C_WHITE);
            else ui_text_center(F_BOLD, 14, bx + 28, by + 31, i == cur ? C_WHITE : C_LILAC, LANGS[i].code);
            ui_text(F_BOLD, 17, bx + 54, by + 32, C_WHITE, LANGS[i].name);
            if (i == cur) ui_icon(IC_CHECK, bx + bw - 22, by + bh / 2, 18, C_WHITE);
            ui_zone(Z_ROW, i, bx, by - 5, bw + 12, bh + 10);
        }
        frame_end();
    }
}

/* ----------------------------------------------------------- teclado */

static void to_utf16(const char *s, SceWChar16 *o, int cap)
{
    int n = 0;
    while (*s && n < cap - 1) {
        unsigned c = (unsigned char)*s++;
        if (c >= 0xE0 && c < 0xF0 && s[0] && s[1]) { c = (c & 15) << 12 | (s[0] & 63) << 6 | (s[1] & 63); s += 2; }
        else if (c >= 0xC0 && c < 0xE0 && s[0]) { c = (c & 31) << 6 | (s[0] & 63); s++; }
        o[n++] = (SceWChar16)c;
    }
    o[n] = 0;
}

static void from_utf16(const SceWChar16 *s, char *o, size_t cap)
{
    size_t n = 0;
    for (; *s && n + 4 < cap; s++) {
        unsigned c = *s;
        if (c < 0x80) o[n++] = (char)c;
        else if (c < 0x800) { o[n++] = (char)(0xC0 | c >> 6); o[n++] = (char)(0x80 | (c & 63)); }
        else if (c < 0xD800 || c > 0xDFFF) { o[n++] = (char)(0xE0 | c >> 12); o[n++] = (char)(0x80 | (c >> 6 & 63)); o[n++] = (char)(0x80 | (c & 63)); }
    }
    o[n] = 0;
}

static int ime_input(const char *title, const char *initial, char *out, size_t cap, int max_len)
{
    static SceWChar16 title16[64], init16[128], buf16[128];

    to_utf16(title, title16, 64);
    to_utf16(initial, init16, 128);
    memset(buf16, 0, sizeof(buf16));

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = SCE_IME_LANGUAGE_ENGLISH | SCE_IME_LANGUAGE_SPANISH;
    param.languagesForced = SCE_FALSE;
    param.type = SCE_IME_TYPE_BASIC_LATIN;
    param.option = SCE_IME_OPTION_NO_AUTO_CAPITALIZATION | SCE_IME_OPTION_NO_ASSISTANCE;
    param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    param.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    param.title = title16;
    param.maxTextLength = (SceUInt32)max_len;
    param.initialText = init16;
    param.inputTextBuffer = buf16;

    if (sceImeDialogInit(&param) < 0)
        return 0;

    for (;;) {
        frame_begin();
        draw_home();
        frame_end();
        if (sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_FINISHED)
            break;
    }

    SceImeDialogResult res;
    memset(&res, 0, sizeof(res));
    sceImeDialogGetResult(&res);
    sceImeDialogTerm();
    ui_input_poll(&g_in); /* swallow the button or finger that closed the dialog */
    g_in.pressed = 0;
    g_in.tap = 0;
    g_in.cancelled = 1;

    if (res.button != SCE_IME_DIALOG_BUTTON_ENTER)
        return 0;
    from_utf16(buf16, out, cap);
    /* trim */
    size_t n = strlen(out), s = 0;
    while (n && out[n - 1] == ' ')
        out[--n] = 0;
    while (out[s] == ' ')
        s++;
    memmove(out, out + s, n - s + 1);
    return 1;
}

/* ---------------------------------------------------------- quality */

static int quality_modal(const char *display, m3u8_variant_t **list, int n, int fallback)
{
    int sel = -1, arg = 0;
    for (int i = 0; i < n && sel < 0; i++)
        if (g_pref_quality[0] && !strcmp(list[i]->name, g_pref_quality))
            sel = i;
    for (int i = 0; i < n && sel < 0; i++)
        if (list[i]->height == 720 && list[i]->fps < 40)
            sel = i;
    if (sel < 0)
        sel = 0;

    const int row_h = 62, w = 540;
    int vis = n < 5 ? n : 5, top = 0;
    char name[80];
    ui_clean_text(display, name, sizeof(name));

    ui_zones_clear();
    for (;;) {
        int id = modal_event(&arg);
        if (g_in.pressed & SCE_CTRL_UP) sel = (sel + n - 1) % n;
        if (g_in.pressed & SCE_CTRL_DOWN) sel = (sel + 1) % n;
        if (id == Z_ROW) return arg;
        if (id == Z_OK) return sel;
        if (id == Z_CANCEL) return -1;
        if (sel < top) top = sel;
        if (sel >= top + vis) top = sel - vis + 1;

        frame_begin();
        draw_home();
        int h = 104 + vis * row_h + 14 + (fallback ? 24 : 0), x, y;
        draw_modal_box(w, h, &x, &y);
        ui_text_fit(F_BOLD, 24, x + 28, y + 46, w - 110, C_WHITE, name);
        ui_text(F_REG, 16, x + 28, y + 74, C_GREY, "Elige la calidad");
        modal_close_button(x, y, w);
        int ly = y + 96;
        if (fallback) {
            ui_text(F_REG, 14, x + 28, ly + 8, C_DIM, "Este canal no ofrece 480p ni 720p; estas son las que hay.");
            ly += 24;
        }
        for (int k = 0; k < vis; k++) {
            int i = top + k, ry = ly + k * row_h;
            char info[96], fps[16];
            unsigned bg = i == sel ? C_PURPLE : ui_zone_down(&g_in, Z_ROW, i) ? C_PANEL2 : C_PANEL;
            ui_rrect(x + 20, ry, w - 40, row_h - 8, 16, bg);
            ui_icon(IC_PLAY, x + 48, ry + 27, 20, C_WHITE);
            snprintf(info, sizeof(info), "%dp", list[i]->height);
            ui_text(F_BOLD, 20, x + 72, ry + 34, C_WHITE, info);
            int fw = ui_text_w(F_BOLD, 20, info);
            if (list[i]->fps >= 40) {
                snprintf(fps, sizeof(fps), "%.0f fps", list[i]->fps);
                int bw = ui_text_w(F_BOLD, 13, fps) + 16;
                ui_rrect(x + 82 + fw, ry + 17, bw, 22, 10, i == sel ? C_PURPLE_D : C_PANEL2);
                ui_text(F_BOLD, 13, x + 90 + fw, ry + 32, C_WHITE, fps);
            }
            snprintf(info, sizeof(info), "%.1f Mbps", list[i]->bandwidth / 1e6);
            for (char *p = info; *p; p++) if (*p == '.') *p = ',';
            ui_text(F_REG, 15, x + w - 40 - ui_text_w(F_REG, 15, info), ry + 33, i == sel ? C_WHITE : C_GREY, info);
            ui_zone(Z_ROW, i, x + 10, ry - 4, w - 20, row_h);
        }
        frame_end();
    }
}

/* ------------------------------------------------------------- play */

typedef struct {
    char login[32];
    char oauth[64];
    m3u8_variant_t v[M3U8_MAX_VARIANTS];
    int n;
    char err[256];
} variants_job_t;

static int variants_run(void *arg, volatile int *abort_flag)
{
    variants_job_t *j = arg;
    j->err[0] = 0;
    j->n = twitch_get_variants(j->login, j->oauth, j->v, M3U8_MAX_VARIANTS, j->err, sizeof(j->err), abort_flag);
    return j->n;
}

static void play_channel(const char *login, const char *display, const char *title, const char *avatar)
{
    static variants_job_t job;
    static task_t task;
    static char err[256];
    char msg[128], clean_title[200], clean_name[80];

    if (!net_connected()) {
        modal_message("Sin conexión", "Conecta la Vita a una red Wi-Fi e inténtalo de nuevo.");
        return;
    }
    memset(&job, 0, sizeof(job));
    snprintf(job.login, sizeof(job.login), "%s", login);
    snprintf(job.oauth, sizeof(job.oauth), "%s", g_logged ? g_auth.access : "");
    ui_clean_text(display && display[0] ? display : login, clean_name, sizeof(clean_name));
    snprintf(msg, sizeof(msg), "Abriendo %s...", clean_name);
    LOGI("abrir canal %s (%s)", login, g_logged ? "con sesion" : "anonimo");
    if (run_with_spinner(&task, variants_run, &job, msg) < 0) {
        LOGI("cancelado por el usuario");
        return;
    }
    for (int i = 0; i < job.n; i++)
        LOGI("  calidad %s %dx%d %.0f fps %.2f Mbps%s", job.v[i].name, job.v[i].width, job.v[i].height,
             job.v[i].fps, job.v[i].bandwidth / 1e6, job.v[i].audio_only ? " (solo audio)" : "");
    if (job.n <= 0) {
        modal_message("No se pudo abrir el canal", job.err);
        return;
    }

    m3u8_variant_t *list[M3U8_MAX_VARIANTS];
    int count = 0, fallback = 0;
    for (int i = 0; i < job.n; i++)
        if (!job.v[i].audio_only && (job.v[i].height == 480 || job.v[i].height == 720))
            list[count++] = &job.v[i];
    if (count == 0) {
        fallback = 1;
        for (int i = 0; i < job.n; i++)
            if (!job.v[i].audio_only && job.v[i].height > 0 && job.v[i].height <= 1080)
                list[count++] = &job.v[i];
    }
    if (count == 0) {
        modal_message("Sin vídeo", "El directo no tiene calidades de vídeo compatibles.");
        return;
    }

    int sel = quality_modal(clean_name, list, count, fallback);
    if (sel < 0)
        return;
    snprintf(g_pref_quality, sizeof(g_pref_quality), "%s", list[sel]->name);
    settings_save();

    ui_clean_text(title ? title : "", clean_title, sizeof(clean_title));
    player_params_t pp;
    memset(&pp, 0, sizeof(pp));
    pp.url = list[sel]->url;
    pp.channel = clean_name;
    pp.title = clean_title;
    pp.quality = list[sel]->name;
    pp.avatar = avatar;
    pp.width = list[sel]->width;
    pp.height = list[sel]->height;
    pp.fps = (float)list[sel]->fps;
    pp.font = ui_font;
    pp.btn_back = g_btn_back;
    pp.login = job.login;
    pp.chat_on = &g_chat_on;
    int chat_before = g_chat_on;
    {
        char u[160];
        LOGI("reproducir %s en %s: %s", login, pp.quality, log_url(pp.url, u, sizeof(u)));
    }
    int r = player_run(&pp, err, sizeof(err));
    if (g_chat_on != chat_before)
        settings_save();
    ui_zones_clear();
    ui_input_poll(&g_in);
    g_in.pressed = 0;
    g_in.tap = 0;
    g_in.cancelled = 1;
    if (r < 0)
        modal_message("El directo se ha detenido", err);
    /* viewer counts / thumbnails are stale after watching */
    list_t *l = cur_list();
    if (l && l->g.scroll < THUMB_H) /* mas abajo se perderian las paginas ya cargadas */
        list_load((int)(l - g_list), 0);
}

/* ---------------------------------------------------------- account */

typedef struct {
    auth_device_t dev;
    auth_t a;
    char err[160];
} login_job_t;

static int login_start_run(void *arg, volatile int *abort_flag)
{
    login_job_t *j = arg;
    return auth_device_start(&j->dev, j->err, sizeof(j->err), abort_flag);
}

static int login_poll_run(void *arg, volatile int *abort_flag)
{
    login_job_t *j = arg;
    int r = auth_device_poll(&j->dev, &j->a, j->err, sizeof(j->err), abort_flag);
    if (r == AUTH_OK) {
        /* fill login / display name / avatar */
        if (auth_ensure_valid(&j->a, j->err, sizeof(j->err), abort_flag) != 0)
            return -1;
    }
    return r;
}

static void account_logged_in(void)
{
    char name[80], at[48];
    ui_clean_text(g_auth.display[0] ? g_auth.display : g_auth.login, name, sizeof(name));
    snprintf(at, sizeof(at), "@%s", g_auth.login);
    ui_zones_clear();
    for (;;) {
        int id = modal_event(NULL);
        if (id == Z_CANCEL)
            return;
        if (id == Z_ALT) {
            LOGI("sesion cerrada por el usuario");
            g_logged = 0;
            memset(&g_auth, 0, sizeof(g_auth));
            sceIoRemove(AUTH_FILE);
            list_reset(L_FOLLOWED);
            toast("Has cerrado sesión");
            return;
        }
        frame_begin();
        draw_home();
        int x, y;
        draw_modal_box(500, 262, &x, &y);
        modal_close_button(x, y, 500);
        draw_avatar(g_auth.avatar, name, x + 30, y + 32, 72, C_SURFACE);
        ui_text_fit(F_BOLD, 24, x + 120, y + 64, 300, C_WHITE, name);
        ui_text(F_REG, 16, x + 120, y + 90, C_LILAC, at);
        ui_text(F_REG, 15, x + 30, y + 142, C_GREY, "Sesión iniciada. Vita Twitch " APP_VERSION);
        modal_button(Z_ALT, x + 30, y + 186, 440, IC_TRIANGLE, 0, "Cerrar sesión");
        frame_end();
    }
}

static void account_login(void)
{
    static login_job_t job;
    static task_t task;

    if (!net_connected()) {
        modal_message("Sin conexión", "Conecta la Vita a una red Wi-Fi para iniciar sesión.");
        return;
    }
    memset(&job, 0, sizeof(job));
    LOGI("login: pidiendo codigo de dispositivo");
    if (run_with_spinner(&task, login_start_run, &job, "Pidiendo un código...") < 0)
        return;
    if (task.result >= 0)
        LOGI("login: codigo recibido, caduca en %d s, consulta cada %d s", job.dev.expires_in, job.dev.interval);
    if (task.result < 0) {
        modal_message("No se pudo iniciar sesión", job.err);
        return;
    }

    unsigned long long now = now_us();
    unsigned long long expires = now + (unsigned long long)job.dev.expires_in * 1000000ULL;
    unsigned long long next_poll = now + (unsigned long long)job.dev.interval * 1000000ULL;
    int polling = 0;

    /* show the code with spaced letters: "ABCD EFGH" */
    char code[32];
    size_t cl = strlen(job.dev.user_code);
    snprintf(code, sizeof(code), "%.*s %s", (int)(cl / 2), job.dev.user_code, job.dev.user_code + cl / 2);

    ui_zones_clear();
    for (;;) {
        int id = modal_event(NULL);
        now = now_us();
        if (id == Z_CANCEL) {
            if (polling) {
                task_cancel(&task);
                task_wait(&task);
            }
            return;
        }
        if (polling && task_done(&task)) {
            polling = 0;
            int r = task.result;
            if (r == AUTH_SLOW_DOWN)
                LOGW("login: Twitch pide consultar mas despacio");
            if (r == AUTH_OK) {
                LOGI("login: completado como @%s", job.a.login);
                g_auth = job.a;
                g_logged = 1;
                ensure_data_dir();
                auth_save(&g_auth, AUTH_FILE);
                char hi[96], name[80];
                ui_clean_text(g_auth.display, name, sizeof(name));
                snprintf(hi, sizeof(hi), "Hola, %s", name);
                toast(hi);
                g_tab = T_FOLLOWED;
                list_reset(L_FOLLOWED);
                return;
            }
            if (r < 0) {
                modal_message("No se pudo iniciar sesión", job.err);
                return;
            }
            if (r == AUTH_SLOW_DOWN)
                job.dev.interval += 5;
            next_poll = now + (unsigned long long)job.dev.interval * 1000000ULL;
        }
        if (!polling && now >= next_poll) {
            if (now >= expires) {
                modal_message("Código caducado", "El código ha caducado. Vuelve a entrar para pedir otro.");
                return;
            }
            if (task_start(&task, login_poll_run, &job) == 0)
                polling = 1;
        }

        frame_begin();
        draw_home();
        int x, y, w = 620, h = 386;
        draw_modal_box(w, h, &x, &y);
        modal_close_button(x, y, w);
        ui_text(F_BOLD, 26, x + 32, y + 50, C_WHITE, "Iniciar sesión");
        ui_rrect(x + 32, y + 78, 30, 30, 14, C_PURPLE);
        ui_text_center(F_BOLD, 16, x + 47, y + 99, C_WHITE, "1");
        ui_text(F_REG, 17, x + 76, y + 99, C_GREY, "En tu móvil o PC abre");
        ui_text(F_BOLD, 26, x + 76, y + 132, C_LILAC, "twitch.tv/activate");
        ui_rrect(x + 32, y + 158, 30, 30, 14, C_PURPLE);
        ui_text_center(F_BOLD, 16, x + 47, y + 179, C_WHITE, "2");
        ui_text(F_REG, 17, x + 76, y + 179, C_GREY, "Entra con tu cuenta y escribe este código");
        ui_rrect(x + 76, y + 198, w - 108, 84, 18, C_PANEL);
        ui_text_center(F_BOLD, 48, x + 76 + (w - 108) / 2, y + 257, C_WHITE, code);
        unsigned long long left = expires > now ? (expires - now) / 1000000ULL : 0;
        char t[80];
        snprintf(t, sizeof(t), "Esperando... el código caduca en %llu:%02llu", left / 60, left % 60);
        ui_spinner(x + 88, y + 334, 10, C_LILAC);
        ui_text(F_REG, 16, x + 110, y + 340, C_GREY, t);
        frame_end();
    }
}

static void account_screen(void)
{
    if (g_logged)
        account_logged_in();
    else
        account_login();
}

/* ------------------------------------------------------------- init */

static void log_header(void)
{
    SceDateTime dt;
    memset(&dt, 0, sizeof(dt));
    sceRtcGetCurrentClockLocalTime(&dt);
    SceKernelFwInfo fw;
    memset(&fw, 0, sizeof(fw));
    fw.size = sizeof(fw);
    sceKernelGetSystemSwVersion(&fw);
    LOGI("VitaTwitch %s - %04d-%02d-%02d %02d:%02d:%02d - firmware %s", APP_VERSION, dt.year, dt.month, dt.day,
         dt.hour, dt.minute, dt.second, fw.versionString);
}

static void init_system(void)
{
    ensure_data_dir();
    log_open(LOG_FILE, LOG_PREV_FILE);
    log_header();

    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    /* main thread (H.264 decode + drawing) gets core 0; downloads use cores 1-2 */
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0);

    /* (the H.264 decoder needs no sysmodule: SceVideodec is linked directly;
     *  loading SCE_SYSMODULE_AVCDEC only returned an error) */
    int r1 = sceSysmoduleLoadModule(SCE_SYSMODULE_NET), r2;
    if (r1 < 0)
        LOGE("init: carga del modulo NET 0x%08X", (unsigned)r1);

    static char net_mem[1 * 1024 * 1024];
    SceNetInitParam np;
    np.memory = net_mem;
    np.size = sizeof(net_mem);
    np.flags = 0;
    r1 = sceNetInit(&np);
    r2 = sceNetCtlInit();
    if (r1 < 0 || r2 < 0)
        LOGE("init: sceNetInit 0x%08X, sceNetCtlInit 0x%08X", (unsigned)r1, (unsigned)r2);

    SceAppUtilInitParam ai;
    SceAppUtilBootParam bi;
    memset(&ai, 0, sizeof(ai));
    memset(&bi, 0, sizeof(bi));
    sceAppUtilInit(&ai, &bi);

    SceCommonDialogConfigParam cfg;
    sceCommonDialogConfigParamInit(&cfg);
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, (int *)&cfg.language);
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, (int *)&cfg.enterButtonAssign);
    sceCommonDialogSetConfigParam(&cfg);
    if (cfg.enterButtonAssign == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE) {
        g_btn_ok = SCE_CTRL_CIRCLE;
        g_btn_back = SCE_CTRL_CROSS;
        g_ic_ok = IC_CIRCLE;
        g_ic_back = IC_CROSS;
    }

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    SceRtcTick tick;
    sceRtcGetCurrentTick(&tick);
    srand((unsigned)tick.tick);

    if (http_global_init() < 0)
        LOGE("init: curl_global_init fallo");

    vita2d_init();
    vita2d_set_clear_color(C_BG);
    ui_init();
    img_init();

    int st = 0;
    sceNetCtlInetGetState(&st);
    LOGI("init: listo, boton aceptar %s, Wi-Fi %s", g_ic_ok == IC_CROSS ? "X" : "O", st == SCE_NETCTL_STATE_CONNECTED ? "conectado" : "desconectado");
}

/* ----------------------------------------------------------- acciones */

static void remember_search(void)
{
    int at = RECENTS - 1;
    for (int i = 0; i < RECENTS; i++)
        if (!g_recent[i][0] || !strcmp(g_recent[i], g_search)) { at = i; break; }
    memmove(g_recent[1], g_recent[0], sizeof(g_recent[0]) * (size_t)at);
    snprintf(g_recent[0], sizeof(g_recent[0]), "%s", g_search);
}

static void do_search(const char *q)
{
    snprintf(g_search, sizeof(g_search), "%s", q);
    remember_search();
    settings_save();
    g_focus[T_SEARCH].zone = FO_GRID;
    g_focus[T_SEARCH].bar = 0;
    g_focus[T_SEARCH].bar_scroll = 0;
    list_reset(L_SEARCH);
}

static void ask_search(void)
{
    char q[64];
    if (ime_input("Buscar canal", g_search, q, sizeof(q), 40) && q[0])
        do_search(q);
}

static void set_lang(void)
{
    list_t *l = cur_list();
    if (!l || l->need_login)
        return;
    int v = lang_modal(l->lang);
    if (v < 0 || v == l->lang)
        return;
    l->lang = v;
    LOGI("idioma de %s: %s", LIST_NAME[l - g_list], LANGS[v].name);
    if (l == &g_list[L_FOLLOWED] || l == &g_list[L_SEARCH]) {
        list_filter((int)(l - g_list));
        l->g.scroll = l->g.vel = 0;
        l->g.sel = 0;
    } else { /* Explorar y las categorias comparten idioma */
        list_t *o = &g_list[l == &g_list[L_EXPLORE] ? L_GAME : L_EXPLORE];
        o->lang = v;
        list_reset((int)(l - g_list));
        if (o == &g_list[L_EXPLORE])
            list_reset(L_EXPLORE);
    }
    settings_save();
}

static void set_tab(int t)
{
    if (t == g_tab && t == T_CATS)
        g_game_open = 0; /* tocar la seccion otra vez vuelve al principio */
    if (t == g_tab) {
        grid_info().g->sel = 0;
        grid_info().g->follow = 1;
    }
    g_tab = t;
    if (t == T_SEARCH && !g_search[0])
        g_focus[t].zone = FO_FIELD;
    list_t *l = cur_list();
    if (l && (l->state == LS_EMPTY || l->state == LS_ERROR))
        list_load((int)(l - g_list), 0);
    if (!g_games.count && !g_games.busy)
        games_load(0);
}

static void refresh(void)
{
    list_t *l = cur_list();
    img_clear(); /* thumbnails are refreshed by Twitch every few minutes */
    if (l) {
        l->g.scroll = l->g.vel = 0;
        l->g.sel = 0;
        if (l->state == LS_ERROR) l->state = LS_LOADING;
        if (l->busy && l->append) { list_reset((int)(l - g_list)); return; }
        list_load((int)(l - g_list), 0);
    } else {
        g_games.g.scroll = 0;
        games_load(0);
    }
}

static void open_game(int i)
{
    list_t *l = &g_list[L_GAME];
    if (i < 0 || i >= g_games.count)
        return;
    snprintf(l->game, sizeof(l->game), "%s", g_games.items[i].name);
    snprintf(l->game_name, sizeof(l->game_name), "%s", g_games.items[i].display);
    g_game_open = 1;
    g_focus[T_CATS].zone = FO_GRID;
    list_reset(L_GAME);
}

static void open_card(int i)
{
    list_t *l = cur_list();
    if (!l) {
        open_game(i);
        return;
    }
    if (l->state != LS_READY || i < 0 || i >= l->nvis)
        return;
    static twitch_stream_t s;
    s = l->items[l->vis[i]]; /* copy: the list may refresh meanwhile */
    play_channel(s.login, s.display, s.title, s.avatar);
}

static void open_bar(int i)
{
    if (i < 0 || i >= g_nbar)
        return;
    bar_item_t b = g_bar[i];
    list_t *l = cur_list();
    char login[32], q[64];
    switch (b.act) {
    case B_LANG:
        set_lang();
        break;
    case B_ALL:
    case B_GAME:
        if (b.on)
            break;
        if (b.act == B_GAME && (b.arg < 0 || b.arg >= g_games.count))
            break;
        snprintf(l->game, sizeof(l->game), "%s", b.act == B_ALL ? "" : g_games.items[b.arg].name);
        snprintf(l->game_name, sizeof(l->game_name), "%s", b.act == B_ALL ? "" : g_games.items[b.arg].display);
        list_reset(L_EXPLORE);
        break;
    case B_LIVE:
        g_live_only = !g_live_only;
        list_filter(L_SEARCH);
        l->g.scroll = 0;
        settings_save();
        break;
    case B_EXACT:
        twitch_sanitize_login(g_search, login, sizeof(login));
        play_channel(login, login, NULL, NULL);
        break;
    case B_RECENT:
        snprintf(q, sizeof(q), "%s", g_recent[b.arg]);
        do_search(q);
        break;
    }
}

/* El boton de una pantalla vacia (los mismos casos que draw_content). */
static void empty_action(void)
{
    list_t *l = cur_list();
    int state = l ? (int)l->state : (int)g_games.state;
    if (state == LS_LOADING)
        return;
    if (l && l->need_login) {
        account_screen();
    } else if (state == LS_ERROR) {
        refresh();
    } else if (g_tab == T_SEARCH && !l->count) {
        ask_search();
    } else if (l && l->count) {
        l->lang = 0;
        if (g_tab == T_SEARCH) g_live_only = 0;
        list_filter((int)(l - g_list));
        settings_save();
    } else if (g_tab == T_FOLLOWED) {
        set_tab(T_EXPLORE);
    } else if (l && l->lang) {
        l->lang = 0;
        list_reset((int)(l - g_list));
    } else {
        refresh();
    }
}

static void buttons(unsigned p)
{
    grid_info_t gi = grid_info();
    grid_t *g = gi.g;
    int *zone = &g_focus[g_tab].zone, *bar = &g_focus[g_tab].bar;

    if (p & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) {
        set_tab((g_tab + (p & SCE_CTRL_RTRIGGER ? 1 : T_COUNT - 1)) % T_COUNT);
        return;
    }
    if (p & SCE_CTRL_SELECT) { account_screen(); return; }
    if (p & SCE_CTRL_TRIANGLE) { refresh(); return; }
    if (p & SCE_CTRL_SQUARE) { set_lang(); return; }
    if ((p & g_btn_back) && g_tab == T_CATS && g_game_open) {
        g_game_open = 0;
        *zone = FO_GRID;
        return;
    }
    if (p & g_btn_ok) {
        if (*zone == FO_FIELD) ask_search();
        else if (*zone == FO_BAR) open_bar(*bar);
        else if (gi.n) open_card(g->sel);
        else empty_action();
        return;
    }
    if (!(p & (SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)))
        return;

    if (*zone == FO_FIELD) {
        if (p & SCE_CTRL_DOWN) *zone = g_nbar ? FO_BAR : FO_GRID;
        return;
    }
    if (*zone == FO_BAR) {
        if (p & SCE_CTRL_LEFT && *bar > 0) (*bar)--;
        if (p & SCE_CTRL_RIGHT && *bar + 1 < g_nbar) (*bar)++;
        if (p & SCE_CTRL_UP && g_tab == T_SEARCH) *zone = FO_FIELD;
        if (p & SCE_CTRL_DOWN) *zone = FO_GRID;
        return;
    }
    /* tras mover la lista con el dedo, la seleccion empieza en lo que se ve */
    if (gi.n && !g->follow) {
        int y = g->sel / gi.cols * gi.pitch - (int)g->scroll;
        g->follow = 1;
        if (y < -20 || y + gi.h > SCREEN_H - grid_top() + 60) {
            g->sel = ((int)g->scroll + gi.pitch / 2) / gi.pitch * gi.cols;
            if (g->sel >= gi.n) g->sel = gi.n - 1;
            return;
        }
    }
    if (p & SCE_CTRL_UP) {
        if (gi.n && g->sel >= gi.cols) g->sel -= gi.cols;
        else if (g_nbar) *zone = FO_BAR;
        else if (g_tab == T_SEARCH) *zone = FO_FIELD;
    }
    if (p & SCE_CTRL_DOWN) {
        if (g->sel + gi.cols < gi.n) g->sel += gi.cols;
        else if (gi.n && g->sel / gi.cols < (gi.n - 1) / gi.cols) g->sel = gi.n - 1;
    }
    if (p & SCE_CTRL_RIGHT && g->sel + 1 < gi.n) g->sel++;
    if (p & SCE_CTRL_LEFT && g->sel > 0) g->sel--;
    g->follow = 1;
}

static void touched(int id, int arg)
{
    switch (id) {
    case Z_TAB:       set_tab(arg); break;
    case Z_ACCOUNT:   account_screen(); break;
    case Z_REFRESH:   refresh(); break;
    case Z_CARD:
    case Z_GAME:
        grid_info().g->sel = arg;
        g_focus[g_tab].zone = FO_GRID;
        open_card(arg);
        break;
    case Z_BAR:
        g_focus[g_tab].bar = arg;
        open_bar(arg);
        break;
    case Z_FIELD:     ask_search(); break;
    case Z_EMPTY_BTN: empty_action(); break;
    case Z_GAME_BACK: g_game_open = 0; break;
    }
}

/* ------------------------------------------------------------- main */

int main(void)
{
    init_system();
    settings_load();

    if (auth_load(&g_auth, AUTH_FILE) == 0) {
        LOGI("sesion guardada de @%s, comprobando", g_auth.login);
        g_logged = 1;
        g_tab = T_FOLLOWED;
        g_auth_job.a = g_auth;
        if (net_connected() && task_start(&g_auth_task, auth_check_run, &g_auth_job) == 0)
            g_auth_checking = 1;
    }
    list_load(L_EXPLORE, 0);
    list_load(L_FOLLOWED, 0);
    games_load(0);
    if (g_search[0])
        list_load(L_SEARCH, 0);

    unsigned long long last_tick = 0;
    for (;;) {
        int arg = 0;
        input_step();
        auth_update();
        lists_update();
        games_update();

        if (g_in.pressed & SCE_CTRL_START)
            break;
        int id = ui_zone_hit(&g_in, &arg);
        if (id)
            touched(id, arg);
        else if (g_in.pressed)
            buttons(g_in.pressed);

        bar_physics();
        if (grid_physics())
            refresh();
        grid_more();

        unsigned long long now = now_us();
        if (now - last_tick > 1000000ULL) {
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
            last_tick = now;
        }

        frame_begin();
        draw_home();
        frame_end();
    }

    for (int l = 0; l < L_COUNT; l++)
        if (g_list[l].busy) {
            task_cancel(&g_list[l].task);
            task_wait(&g_list[l].task);
        }
    if (g_games.busy) {
        task_cancel(&g_games.task);
        task_wait(&g_games.task);
    }
    if (g_auth_checking) {
        task_cancel(&g_auth_task);
        task_wait(&g_auth_task);
    }
    img_shutdown();
    vita2d_fini();
    vita2d_free_pgf(ui_font);
    http_global_term();
    sceNetCtlTerm();
    sceNetTerm();
    LOGI("salida normal");
    log_close();
    sceKernelExitProcess(0);
    return 0;
}
