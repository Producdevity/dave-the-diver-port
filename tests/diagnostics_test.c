#define _GNU_SOURCE
#include "diagnostics.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef NDEBUG
#error Assertions must be enabled
#endif

static _Thread_local volatile sig_atomic_t writing;
static _Thread_local volatile sig_atomic_t delivered;
static _Thread_local volatile sig_atomic_t delivered_while_writing;

static void suspended(int signal) {
    assert(signal == SIGUSR1);
    delivered_while_writing |= writing;
    ++delivered;
}

static ssize_t write_cookie(void *cookie, const char *bytes, size_t size) {
    assert(cookie != NULL && bytes != NULL);
    writing = 1;
    assert(raise(SIGUSR1) == 0);
    writing = 0;
    return (ssize_t)size;
}

static void *writer(void *argument) {
    FILE *stream = argument;
    for (int i = 0; i < 100; ++i) {
        sigset_t previous;
        assert(dave_diagnostic_begin(&previous) == 0);
        assert(fprintf(stream, "%d %.1f\n", i, 2.5) > 0);
        dave_diagnostic_end(&previous);
        assert(delivered_while_writing == 0);
    }
    return NULL;
}

int main(void) {
    struct sigaction action = {.sa_handler = suspended};
    sigemptyset(&action.sa_mask);
    assert(sigaction(SIGUSR1, &action, NULL) == 0);
    cookie_io_functions_t callbacks = {.write = write_cookie};
    int cookie;
    FILE *stream = fopencookie(&cookie, "w", callbacks);
    assert(stream != NULL);
    assert(setvbuf(stream, NULL, _IONBF, 0) == 0);
    assert(fprintf(stream, "unprotected\n") > 0);
    assert(delivered == 1 && delivered_while_writing == 1);
    delivered = delivered_while_writing = 0;

    sigset_t before, previous, nested, during, after;
    sigset_t original, held;
    sigemptyset(&held);
    sigaddset(&held, SIGUSR2);
    assert(pthread_sigmask(SIG_BLOCK, &held, &original) == 0);
    assert(pthread_sigmask(SIG_SETMASK, NULL, &before) == 0);
    errno = E2BIG;
    assert(dave_diagnostic_begin(&previous) == 0 && errno == E2BIG);
    assert(dave_diagnostic_begin(&nested) == 0);
    assert(pthread_sigmask(SIG_SETMASK, NULL, &during) == 0);
    assert(sigismember(&during, SIGUSR1) == 1);
    const int immediate[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP,
                             SIGABRT, SIGINT, SIGTERM};
    for (unsigned i = 0; i < sizeof(immediate) / sizeof(immediate[0]); ++i)
        assert(sigismember(&during, immediate[i]) == sigismember(&before, immediate[i]));
    assert(fprintf(stream, "protected %lld %.2f\n", 4886718345LL, 2.5) == (int)strlen("protected 4886718345 2.50\n"));
    assert(delivered == 0);
    dave_diagnostic_end(&nested);
    assert(delivered == 0);
    errno = E2BIG;
    dave_diagnostic_end(&previous);
    assert(errno == E2BIG && delivered == 1 && delivered_while_writing == 0);
    assert(pthread_sigmask(SIG_SETMASK, NULL, &after) == 0);
    for (int signal = 1; signal < NSIG; ++signal)
        assert(sigismember(&before, signal) == sigismember(&after, signal));
    pthread_t workers[4];
    for (unsigned i = 0; i < 4; ++i) assert(pthread_create(&workers[i], NULL, writer, stream) == 0);
    for (unsigned i = 0; i < 4; ++i) assert(pthread_join(workers[i], NULL) == 0);
    assert(delivered_while_writing == 0);
#ifdef DAVE_TEST_WRAPPERS
    FILE *saved_error = stderr, *saved_output = stdout;
    stderr = stdout = stream;
    assert(fprintf(stderr, "%s %d %.2f\n", "wrapped", 12, 2.5) == 16);
    assert(printf("%s\n", "wrapped") == 8);
    assert(fputs("wrapped", stderr) >= 0);
    assert(fputc('\n', stderr) == '\n');
    assert(fwrite("wrapped", 1, 7, stderr) == 7);
    assert(puts("wrapped") >= 0);
    assert(fflush(NULL) == 0);
    assert(delivered_while_writing == 0);
    stderr = saved_error;
    stdout = saved_output;
#endif
    assert(fclose(stream) == 0);
    assert(pthread_sigmask(SIG_SETMASK, &original, NULL) == 0);
    puts("diagnostic suspension, nested masks, faults, errno and concurrent writers: PASS");
    return 0;
}
