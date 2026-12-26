/* Filtros de idioma y categoria (sin red):
 *   gcc -DVT_NO_NET -Isrc tests/filters_test.c src/json.c src/twitch.c src/m3u8.c src/log.c -o filters_test
 */
#include <stdio.h>
#include <string.h>
#include "json.h"
#include "twitch.h"
static int bad;
#define OK(c) do { if (!(c)) { bad++; printf("FALLA linea %d: %s\n", __LINE__, #c); } } while (0)

static void body_ok(const char *b) { json_t *j = json_parse(b); OK(j && json_str(j, "query", NULL)); json_free(j); }

int main(void)
{
    char b[2048], cur[64], err[160];
    twitch_stream_t s[2];
    twitch_game_t g[4];

    OK(twitch_build_streams_body("ES", "", "", b, sizeof(b)) > 0);
    body_ok(b); OK(strstr(b, "broadcasterLanguages: [ES]")); OK(!strstr(b, "game(name")); OK(strstr(b, "\"a\":null"));
    OK(twitch_build_streams_body("", "Tom \"Q\" \\ Ñ", "abc=", b, sizeof(b)) > 0);
    body_ok(b); OK(!strstr(b, "broadcasterLanguages")); OK(strstr(b, "game(name: $g)")); OK(strstr(b, "\"a\":\"abc=\""));
    json_t *j = json_parse(b); OK(!strcmp(json_str(j, "variables.g", ""), "Tom \"Q\" \\ Ñ")); json_free(j);
    OK(twitch_build_streams_body("ES] }", "", "", b, sizeof(b)) > 0); OK(strstr(b, "[ES]"));
    OK(twitch_build_streams_body("ES", "x", "", b, 40) == -1);
    OK(twitch_build_games_body("", b, sizeof(b)) > 0); body_ok(b);

#define ST(l) "{\"cursor\":\"c-" l "\",\"node\":{\"title\":\"hola\",\"viewersCount\":12,\"game\":null,\"broadcaster\":{\"login\":\"" l "\",\"displayName\":\"" l "\",\"broadcastSettings\":{\"language\":\"ES\"}}}}"
    int n = twitch_parse_streams("{\"data\":{\"streams\":{\"edges\":[" ST("uno") ",{\"cursor\":\"x\",\"node\":null}," ST("dos") "," ST("tres")
        "],\"pageInfo\":{\"hasNextPage\":true}}}}", s, 2, cur, sizeof(cur), err, sizeof(err));
    OK(n == 2); OK(!strcmp(s[0].lang, "ES")); OK(s[0].viewers == 12); OK(s[0].live); OK(!strcmp(s[1].login, "dos")); OK(!strcmp(cur, "c-tres"));
    n = twitch_parse_streams("{\"data\":{\"game\":{\"streams\":{\"edges\":[" ST("uno") "],\"pageInfo\":{\"hasNextPage\":false}}}}}", s, 2, cur, sizeof(cur), err, sizeof(err));
    OK(n == 1); OK(!cur[0]);
    /* respuestas rotas: error, nunca un cierre */
    static const char *const BAD[] = { "", "{", "null", "[]", "{\"data\":null}", "{\"data\":{\"game\":null}}", "{\"data\":{\"streams\":{}}}", "{\"errors\":[{\"message\":\"x\"}]}" };
    for (int i = 0; i < 8; i++) {
        n = twitch_parse_streams(BAD[i], s, 2, cur, sizeof(cur), err, sizeof(err)); OK(n <= 0);
        n = twitch_parse_games(BAD[i], g, 4, cur, sizeof(cur), err, sizeof(err)); OK(n <= 0);
    }
    n = twitch_parse_games("{\"data\":{\"games\":{\"edges\":[{\"cursor\":\"a\",\"node\":{\"name\":\"Chess\",\"displayName\":\"Ajedrez\",\"viewersCount\":7,\"boxArtURL\":\"u\"}}],\"pageInfo\":{\"hasNextPage\":true}}}}", g, 4, cur, sizeof(cur), err, sizeof(err));
    OK(n == 1); OK(!strcmp(g[0].display, "Ajedrez")); OK(g[0].viewers == 7); OK(!strcmp(cur, "a"));
    printf(bad ? "%d fallos\n" : "todo bien\n", bad);
    return bad != 0;
}
