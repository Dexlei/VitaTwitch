// La libc de VitaSDK no protege estas funciones entre hilos: __sfp_lock_acquire esta vacia (dos
// fopen simultaneos pueden recibir el mismo FILE, y cerrarlo dos veces dana la memoria) y
// gethostbyname guarda su respuesta en una variable global. El enlazador (--wrap) manda aqui
// todas las llamadas, tambien las de curl y OpenSSL.
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>

static pthread_mutex_t files = PTHREAD_MUTEX_INITIALIZER, names = PTHREAD_MUTEX_INITIALIZER;
FILE *__real_fopen(const char *, const char *);
int __real_fclose(FILE *);
int __real_getaddrinfo(const char *, const char *, const struct addrinfo *, struct addrinfo **);

FILE *__wrap_fopen(const char *p, const char *m) {
    pthread_mutex_lock(&files);
    FILE *f = __real_fopen(p, m);
    pthread_mutex_unlock(&files);
    return f;
}
int __wrap_fclose(FILE *f) {
    pthread_mutex_lock(&files);
    int r = __real_fclose(f);
    pthread_mutex_unlock(&files);
    return r;
}
int __wrap_getaddrinfo(const char *h, const char *s, const struct addrinfo *a, struct addrinfo **r) {
    pthread_mutex_lock(&names);
    int e = __real_getaddrinfo(h, s, a, r);
    pthread_mutex_unlock(&names);
    return e;
}
