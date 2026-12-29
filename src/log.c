// The log: a text file the user can find and send. In the phone's Download folder when the app may write there, else in the app's own folders.
//   ROSCHEL_LOG=0       no file
//   ROSCHEL_LOG=<path>  that file
#include "roschel.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

#define LOG_MAX (4u << 20)
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int fd = -1, opened;
static size_t written, early_len;
static char early[16384];

static void put(const char *s, size_t n) {
    if (fd < 0 || written + n > LOG_MAX) return;
    ssize_t r = write(fd, s, n); if (r > 0) written += (size_t)r;
}

void log_line(const char *fmt, ...) {
    char b[2048]; struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
    struct tm tm; localtime_r(&t.tv_sec, &tm);
    size_t n = strftime(b, sizeof b, "%H:%M:%S", &tm);
    n += (size_t)snprintf(b + n, sizeof b - n, ".%03ld ", t.tv_nsec / 1000000);
    va_list a; va_start(a, fmt); int w = vsnprintf(b + n, sizeof b - n - 1, fmt, a); va_end(a);
    if (w < 0) return;
#ifdef __ANDROID__
    __android_log_write(ANDROID_LOG_INFO, "roschel", b + n);
#endif
    n += (size_t)w; if (n > sizeof b - 2) n = sizeof b - 2;
    b[n++] = '\n';
    pthread_mutex_lock(&mu);
    if (opened) put(b, n);
    else if (early_len + n <= sizeof early) { memcpy(early + early_len, b, n); early_len += n; }
    pthread_mutex_unlock(&mu);
}

static int try_open(const char *p) { return open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644); }

void log_open(void) {
    pthread_mutex_lock(&mu);
    if (!opened) {
        opened = 1;
        const char *e = getenv("ROSCHEL_LOG");
        char p[512] = "";
        if (e && *e) { if (strcmp(e, "0")) { snprintf(p, sizeof p, "%s", e); fd = try_open(p); } }
#ifdef __ANDROID__
        else {
            char app[128] = "app"; int c = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
            if (c >= 0) { ssize_t n = read(c, app, sizeof app - 1); if (n > 0) app[n] = 0; close(c); }
            char *colon = strchr(app, ':'); if (colon) *colon = 0;   // "package:process"
            for (char *q = app; *q; q++) if (*q == '/') *q = '_';
            char when[32]; time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm); strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
            const char *dir[] = {"/storage/emulated/0/Download", "/storage/emulated/0/Android/data/%s/files", "/data/data/%s/files"};
            for (unsigned i = 0; i < 3 && fd < 0; i++) {
                char d[256]; snprintf(d, sizeof d, dir[i], app);
                snprintf(p, sizeof p, "%s/roschel-%s-%s.log", d, app, when);
                fd = try_open(p);
            }
        }
        if (fd >= 0) __android_log_print(ANDROID_LOG_INFO, "roschel", "log file: %s", p);
#endif
        put(early, early_len);
    }
    pthread_mutex_unlock(&mu);
}
