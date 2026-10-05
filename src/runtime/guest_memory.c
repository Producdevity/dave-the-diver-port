#define _GNU_SOURCE
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

extern int dave_heap_memory_operation(int, void *, size_t, int, int, int,
                                    int64_t, intptr_t *);
extern void dave_packed_metadata(void *, size_t, int);

void *guest_mmap(void *address, size_t length, int protection, int flags,
                 int fd, off_t offset) {
    intptr_t intercepted;
    void *result = dave_heap_memory_operation(SYS_mmap, address, length,
        protection, flags, fd, offset, &intercepted)
        ? (void *)intercepted : mmap(address, length, protection, flags, fd, offset);
    if (result != MAP_FAILED && fd >= 0 && offset == 0 && protection == PROT_READ)
        dave_packed_metadata(result, length, fd);
    return result;
}

int guest_madvise(void *address, size_t length, int advice) {
    intptr_t result;
    if (dave_heap_memory_operation(SYS_madvise, address, length, advice,
                                  0, -1, 0, &result)) return (int)result;
    return madvise(address, length, advice);
}

int guest_mprotect(void *address, size_t length, int protection) {
    intptr_t result;
    if (dave_heap_memory_operation(SYS_mprotect, address, length, protection,
                                  0, -1, 0, &result)) return (int)result;
    return mprotect(address, length, protection);
}

int guest_munmap(void *address, size_t length) {
    intptr_t result;
    if (dave_heap_memory_operation(SYS_munmap, address, length,
                                  0, 0, -1, 0, &result)) return (int)result;
    return munmap(address, length);
}

long guest_syscall(long number, long a, long b, long c, long d, long e, long f) {
    intptr_t result;
    if ((number == SYS_mmap || number == SYS_mprotect || number == SYS_madvise ||
         number == SYS_munmap) &&
        dave_heap_memory_operation(number, (void *)a, (size_t)b,
                                  (int)c, (int)d, (int)e, f, &result))
        return (long)result;
    return syscall(number, a, b, c, d, e, f);
}
