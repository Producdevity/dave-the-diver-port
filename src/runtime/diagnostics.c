#define _GNU_SOURCE
#include "diagnostics.h"
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>

int dave_diagnostic_begin(sigset_t *previous) {
    int saved_errno = errno;
    sigset_t blocked;
    sigfillset(&blocked);
    const int immediate[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGABRT,
                             SIGINT, SIGTERM};
    for (unsigned i = 0; i < sizeof(immediate) / sizeof(immediate[0]); ++i)
        sigdelset(&blocked, immediate[i]);
    /* A collector must not suspend a writer while it owns a libc FILE lock. */
    int result = pthread_sigmask(SIG_BLOCK, &blocked, previous);
    errno = saved_errno;
    return result;
}

void dave_diagnostic_end(const sigset_t *previous) {
    int saved_errno = errno;
    pthread_sigmask(SIG_SETMASK, previous, NULL);
    errno = saved_errno;
}

#ifdef DAVE_WRAP_DIAGNOSTICS
int __real_vfprintf(FILE *, const char *, va_list);
int __real_fputs(const char *, FILE *);
int __real_fputc(int, FILE *);
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
int __real_fflush(FILE *);

static int begin_stream(FILE *stream, sigset_t *previous) {
    return (stream == stderr || stream == stdout) &&
           dave_diagnostic_begin(previous) == 0;
}

int __wrap_vfprintf(FILE *stream, const char *format, va_list args) {
    sigset_t previous;
    int guarded = begin_stream(stream, &previous);
    int result = __real_vfprintf(stream, format, args);
    if (guarded) dave_diagnostic_end(&previous);
    return result;
}

int __wrap_fprintf(FILE *stream, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int result = __wrap_vfprintf(stream, format, args);
    va_end(args);
    return result;
}

int __wrap_printf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    int result = __wrap_vfprintf(stdout, format, args);
    va_end(args);
    return result;
}

int __wrap_fputs(const char *text, FILE *stream) {
    sigset_t previous;
    int guarded = begin_stream(stream, &previous);
    int result = __real_fputs(text, stream);
    if (guarded) dave_diagnostic_end(&previous);
    return result;
}

int __wrap_fputc(int value, FILE *stream) {
    sigset_t previous;
    int guarded = begin_stream(stream, &previous);
    int result = __real_fputc(value, stream);
    if (guarded) dave_diagnostic_end(&previous);
    return result;
}

size_t __wrap_fwrite(const void *data, size_t size, size_t count, FILE *stream) {
    sigset_t previous;
    int guarded = begin_stream(stream, &previous);
    size_t result = __real_fwrite(data, size, count, stream);
    if (guarded) dave_diagnostic_end(&previous);
    return result;
}

int __wrap_fflush(FILE *stream) {
    sigset_t previous;
    int guarded = (stream == NULL || stream == stderr || stream == stdout) &&
                  dave_diagnostic_begin(&previous) == 0;
    int result = __real_fflush(stream);
    if (guarded) dave_diagnostic_end(&previous);
    return result;
}

int __wrap_puts(const char *text) {
    sigset_t previous;
    int guarded = begin_stream(stdout, &previous);
    flockfile(stdout);
    int result = __real_fputs(text, stdout);
    if (result >= 0) result = __real_fputc('\n', stdout);
    funlockfile(stdout);
    if (guarded) dave_diagnostic_end(&previous);
    return result;
}
#endif
