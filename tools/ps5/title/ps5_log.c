// tools/ps5/title/ps5_log.c: what the program prints, written to its log by a thread of its own. On the console a write to a file
// takes about 0.7 ms and waits for the disk when something else reads it (0.7 s at worst), so a line printed by the thread that
// draws stopped the picture. link.sh gives the C library's printing functions these names (--wrap): what goes to stdout and stderr
// is put in memory, in the order it was printed, and the thread writes it ten times a second; the rest goes on to the library.
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

int __real_vfprintf(FILE *f, const char *format, va_list args);
size_t __real_fwrite(const void *p, size_t size, size_t n, FILE *f);
int __real_fputs(const char *s, FILE *f);
int __real_fputc(int c, FILE *f);

enum { kRoom = 256 * 1024 };
static char g_text[2][kRoom];
static size_t g_used, g_lost;
static int g_now;  // (the one being filled)
static int g_fd = -1;
static volatile int g_writing;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER, g_write_lock = PTHREAD_MUTEX_INITIALIZER;

static int ours(FILE *f) { return g_fd >= 0 && (f == stderr || f == stdout); }

static void put(const char *s, size_t n)
{
    pthread_mutex_lock(&g_lock);
    if (n > kRoom - g_used) {
        g_lost += n;
    } else {
        memcpy(g_text[g_now] + g_used, s, n);
        g_used += n;
    }
    pthread_mutex_unlock(&g_lock);
}

static void write_all(const char *s, size_t n)
{
    while (n > 0) {
        const ssize_t w = write(g_fd, s, n);
        if (w <= 0) return;
        s += w, n -= (size_t)w;
    }
}

// (g_lock held at the call, given back here)
static void write_out(void)
{
    const char *const text = g_text[g_now];
    const size_t n = g_used, lost = g_lost;
    g_now ^= 1;
    g_used = g_lost = 0;
    g_writing = 1;
    pthread_mutex_unlock(&g_lock);
    write_all(text, n);
    if (lost > 0) {
        char s[64];
        write_all(s, (size_t)snprintf(s, sizeof s, "\n[log] %zu characters not kept\n", lost));
    }
    g_writing = 0;
}

void rac_ps5_log_flush(void)
{
    if (g_fd < 0) return;
    pthread_mutex_lock(&g_write_lock);
    pthread_mutex_lock(&g_lock);
    write_out();
    pthread_mutex_unlock(&g_write_lock);
}

// From a signal's handler: whoever holds the locks may be the thread that stopped, so they are only tried.
void rac_ps5_log_crash(void)
{
    if (g_fd < 0) return;
    for (int i = 0; i < 1000 && g_writing; ++i) usleep(1000);
    for (int i = 0; i < 100; ++i) {
        if (pthread_mutex_trylock(&g_lock) == 0) {
            write_out();
            return;
        }
        usleep(1000);
    }
    write_all(g_text[g_now], g_used);
}

static void *writer(void *unused)
{
    for (;;) {
        usleep(100 * 1000);
        if (g_used > 0 || g_lost > 0) rac_ps5_log_flush();
    }
    return unused;
}

void rac_ps5_log_start(int fd)
{
    pthread_t t;
    g_fd = fd;
    if (pthread_create(&t, NULL, writer, NULL) == 0) pthread_detach(t);
    else g_fd = -1;
}

int __wrap_vfprintf(FILE *f, const char *format, va_list args)
{
    if (!ours(f)) return __real_vfprintf(f, format, args);
    char s[2048];
    va_list again;
    va_copy(again, args);
    const int n = vsnprintf(s, sizeof s, format, args);
    if (n >= (int)sizeof s) {
        char *const big = malloc((size_t)n + 1);
        if (big != NULL) {
            vsnprintf(big, (size_t)n + 1, format, again);
            put(big, (size_t)n);
            free(big);
        }
    } else if (n > 0) {
        put(s, (size_t)n);
    }
    va_end(again);
    return n;
}
int __wrap_fprintf(FILE *f, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    const int n = __wrap_vfprintf(f, format, args);
    va_end(args);
    return n;
}
int __wrap_vprintf(const char *format, va_list args) { return __wrap_vfprintf(stdout, format, args); }
int __wrap_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    const int n = __wrap_vfprintf(stdout, format, args);
    va_end(args);
    return n;
}
size_t __wrap_fwrite(const void *p, size_t size, size_t n, FILE *f)
{
    if (!ours(f)) return __real_fwrite(p, size, n, f);
    put(p, size * n);
    return n;
}
int __wrap_fputs(const char *s, FILE *f)
{
    if (!ours(f)) return __real_fputs(s, f);
    put(s, strlen(s));
    return 0;
}
int __wrap_fputc(int c, FILE *f)
{
    if (!ours(f)) return __real_fputc(c, f);
    const char one = (char)c;
    put(&one, 1);
    return (unsigned char)c;
}
int __wrap_putc(int c, FILE *f) { return __wrap_fputc(c, f); }
int __wrap_putchar(int c) { return __wrap_fputc(c, stdout); }
int __wrap_puts(const char *s) { return __wrap_fprintf(stdout, "%s\n", s) < 0 ? EOF : 0; }
void __wrap_perror(const char *s)
{
    const int e = errno;
    __wrap_fprintf(stderr, "%s: %s\n", s != NULL ? s : "", strerror(e));
}
