/* Reproductor en PC: dibujo real de player.c sobre una imagen fija; chat de muestra. */
#define player_run player_run_vita
#include "../src/player.c"
#undef player_run
#include "chat.h"
#include <stdlib.h>
#ifdef VT_OLD
#define SRC_INPUT(v, pp) old_input(v, pp)
static int old_input(view_t *v, const player_params_t *pp) { static unsigned prev; SceCtrlData p; sceCtrlPeekBufferPositive(0, &p, 1); unsigned d = p.buttons & ~prev; prev = p.buttons; if (d & SCE_CTRL_TRIANGLE) v->osd = !v->osd; if (d & SCE_CTRL_SQUARE) *pp->chat_on = !*pp->chat_on; return d & pp->btn_back; }
#endif
int player_run(const player_params_t *pp, char *err, int n) {
    view_t v = {0}; vslot_t s = {0}; (void)err; (void)n;
    s.tex = vita2d_create_empty_texture_format(1280, 720, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR); s.w = 1280; s.h = 720;
    pthread_mutex_init(&g_pl.clock.lock, NULL); pq_init(&g_pl.vq, 900, 1 << 20);
    v.pp = pp; v.osd = 1; player_params_t p2 = *pp; p2.width = 1280; p2.height = 720; v.pp = &p2;
#ifdef VT_OLD
    while (!old_input(&v, pp)) draw_view(&s, &v);
#else
    view_open(&v); while (!view_input(&v, sceKernelGetProcessTimeWide())) draw_view(&s, &v);
#endif
    return 0;
}
static chat_msg_t msgs[24]; static int nm;
static const char *const L[] = {
"@display-name=marta_g;color=#FF69B4;emotes= :marta_g!m@x PRIVMSG #c :hola a todos, feliz navidad",
"@display-name=Kevin97;color=#1E90FF;emotes=25:0-4 :kevin!m@x PRIVMSG #c :Kappa eso no se lo cree nadie",
"@display-name=lucia_plays;color=#00FF7F;emotes= :l!m@x PRIVMSG #c :qué buena jugada la de antes",
"@display-name=Andres;color=#FF4500;emotes=425618:0-2 :a!m@x PRIVMSG #c :LUL no puede ser",
"@display-name=NoaTV;color=#DAA520;emotes= :n!m@x PRIVMSG #c :saludos desde Colombia",
"@display-name=pixel_rojo;color=#B22222;emotes=305954156:8-15 :p!m@x PRIVMSG #c :vamooos PogChamp",
"@display-name=SofiaM;color=#8A2BE2;emotes= :s!m@x PRIVMSG #c :¿hasta qué hora hay directo hoy?",
"@display-name=dani_ok;color=#5F9EA0;emotes= :d!m@x PRIVMSG #c :sube un poco el volumen del juego porfa",
"@display-name=marta_g;color=#FF69B4;emotes= :marta_g!m@x PRIVMSG #c :jajajaja",
"@display-name=Leo;color=#2E8B57;emotes=30259:0-6 :l!m@x PRIVMSG #c :HeyGuys buenas noches gente" };
void chat_start(const char *l) { (void)l; static irc_line_t x; nm = 0; for (int i = 0; i < 10; i++) { irc_parse(L[i], &x); if (!chat_build_msg(&x, &msgs[nm])) nm++; } }
void chat_stop(void) {} int chat_running(void) { return nm > 0; } void chat_lock(void) {} void chat_unlock(void) {} int chat_count(void) { if (!nm) chat_start(""); return nm; } unsigned chat_version(void) { return 1; }
chat_msg_t *chat_recent(int k) { return &msgs[nm - 1 - k]; } void chat_status(char *o, size_t c) { snprintf(o, c, "7TV: 812 emotes"); }
