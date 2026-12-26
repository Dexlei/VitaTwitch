/* http.c en PC: WinHTTP en vez de libcurl. */
#include "http.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <winhttp.h>
static HINTERNET ses;
int http_global_init(void) { ses = WinHttpOpen(L"Mozilla/5.0", 0, 0, 0, 0); DWORD d = 3; WinHttpSetOption(ses, 118, &d, 4); return 0; }
void http_global_term(void) {}
CURL *http_new(void) { return (CURL *)malloc(1); }
void http_free(CURL *c) { free(c); }
struct curl_slist *curl_slist_append(struct curl_slist *l, const char *s) { struct curl_slist *n = malloc(sizeof *n), *e = l; n->data = strdup(s); n->next = NULL; if (!l) return n; while (e->next) e = e->next; e->next = n; return l; }
void curl_slist_free_all(struct curl_slist *l) { while (l) { struct curl_slist *n = l->next; free(l->data); free(l); l = n; } }
void curl_free(void *p) { free(p); }
char *curl_easy_escape(CURL *c, const char *s, int n) { (void)c; if (!n) n = (int)strlen(s); char *o = malloc((size_t)n * 3 + 1), *p = o; for (int i = 0; i < n; i++) p += sprintf(p, strchr("-_.~", s[i]) || (s[i] >= '0' && s[i] <= '9') || ((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z') ? "%c" : "%%%02X", (unsigned char)s[i]); *p = 0; return o; }
int http_request(CURL *c, const char *url, const char *body, struct curl_slist *h, buf_t *out, long *status, volatile int *ab) {
    (void)c; wchar_t host[256], *w = malloc(40000), path[16000]; static __thread char tmp[65536]; int r = -1;
    buf_reset(out); *status = 0; if (ab && *ab) { free(w); return -42; }
    MultiByteToWideChar(CP_UTF8, 0, url, -1, w, 20000);
    URL_COMPONENTS u = {.dwStructSize = sizeof u, .lpszHostName = host, .dwHostNameLength = 256, .lpszUrlPath = path, .dwUrlPathLength = 16000};
    if (!WinHttpCrackUrl(w, 0, 0, &u)) { free(w); return -3; }
    HINTERNET co = WinHttpConnect(ses, host, u.nPort, 0), rq = WinHttpOpenRequest(co, body ? L"POST" : L"GET", path, 0, 0, 0, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    for (; h; h = h->next) { MultiByteToWideChar(CP_UTF8, 0, h->data, -1, w, 20000); WinHttpAddRequestHeaders(rq, w, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE); }
    DWORD bl = body ? (DWORD)strlen(body) : 0, st = 0, sl = 4, n;
    if (WinHttpSendRequest(rq, 0, 0, (void *)body, bl, bl, 0) && WinHttpReceiveResponse(rq, 0)) {
        WinHttpQueryHeaders(rq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, 0, &st, &sl, 0); *status = (long)st; r = 0;
        while (WinHttpReadData(rq, tmp, sizeof tmp, &n) && n) buf_append(out, tmp, n);
    }
    if (!out->data) buf_append(out, "", 0);
    WinHttpCloseHandle(rq); WinHttpCloseHandle(co); free(w); return r;
}
