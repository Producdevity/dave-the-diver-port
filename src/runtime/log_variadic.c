#include <stdarg.h>

extern int bionic___android_log_vprint(int priority, const char *tag, const char *format, va_list args);

/* Zig 0.14 disables va_start on AArch64 because of known miscompilations. */
int bionic___android_log_print(int priority, const char *tag, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int result = bionic___android_log_vprint(priority, tag, format, args);
    va_end(args);
    return result;
}
