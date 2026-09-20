#include <stdarg.h>
#include <stdio.h>

extern FILE *bionic_native_file(void *stream);
extern int bionic_vfprintf(void *stream, const char *format, va_list args);
extern int bionic_vprintf(const char *format, va_list args);

/* Zig 0.14 disables va_start on AArch64 because of known miscompilations. */
int bionic_fprintf(void *stream, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int result = bionic_vfprintf(stream, format, args);
    va_end(args);
    return result;
}

int bionic_fscanf(void *stream, const char *format, ...) {
    va_list args;
    va_start(args, format);
    int result = vfscanf(bionic_native_file(stream), format, args);
    va_end(args);
    return result;
}

int bionic_printf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    int result = bionic_vprintf(format, args);
    va_end(args);
    return result;
}
