#include <stdint.h>
#include <string.h>
#include <sys/auxv.h>

// Android ARM64 reserves eight TCB slots before the executable's static TLS.
static _Thread_local unsigned char initialized __attribute__((aligned(64)));

int guest_tls_initialize(void) {
    uintptr_t *slots = __builtin_thread_pointer();
    if ((uintptr_t)&initialized - (uintptr_t)slots < 64) return 0;
    if (!initialized) {
        const void *random = (const void *)getauxval(AT_RANDOM);
        if (!random) return 0;
        uintptr_t guard;
        memcpy(&guard, random, sizeof guard);
        guard &= ~(uintptr_t)255;
        if (!guard) return 0;
        slots[5] = guard;
        initialized = 1;
    }
    return 1;
}
