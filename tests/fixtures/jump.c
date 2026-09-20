#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <pthread.h>

typedef unsigned long buffer[32];
extern int bionic_setjmp(buffer) __attribute__((returns_twice));
extern int bionic__setjmp(buffer) __attribute__((returns_twice));
extern int bionic_sigsetjmp(buffer, int) __attribute__((returns_twice));
extern void bionic_longjmp(buffer, int) __attribute__((noreturn));
extern void bionic__longjmp(buffer, int) __attribute__((noreturn));
extern void bionic_siglongjmp(buffer, int) __attribute__((noreturn));
extern int jump_register_test(void);
static void *wrong_thread(void *env) {
    bionic_longjmp(env,1);
}

__attribute__((noinline,noreturn)) static void deeper(buffer env, int value) {
    volatile char scratch[128];
    scratch[0]=1;
    __asm__ volatile("" : : "r"(scratch) : "memory");
    bionic_longjmp(env,value);
}

static int values(void) {
    struct { unsigned long before; buffer env; unsigned long after; } guarded;
    for(int i=0;i<3;i++) {
        int requested=i==0 ? 0 : i==1 ? 42 : -7;
        memset(&guarded,0xa5,sizeof(guarded));
        int value=bionic_setjmp(guarded.env);
        if(value==0) deeper(guarded.env,requested);
        if(value!=(requested==0 ? 1 : requested)) return 1;
        if(guarded.before!=0xa5a5a5a5a5a5a5a5UL || guarded.after!=0xa5a5a5a5a5a5a5a5UL) return 2;
        for(unsigned j=25;j<32;j++) if(guarded.env[j]!=0xa5a5a5a5a5a5a5a5UL) return 3;
    }
    return 0;
}

static int masks(int mode) {
    sigset_t original, blocked, current;
    if(sigprocmask(SIG_SETMASK,NULL,&original)) return 4;
    blocked=original;
    sigaddset(&blocked,SIGUSR1);
    if(sigprocmask(SIG_SETMASK,&blocked,NULL)) return 5;
    buffer env;
    int value;
    if(mode==0) value=bionic_setjmp(env);
    else if(mode==1) value=bionic__setjmp(env);
    else value=bionic_sigsetjmp(env,mode==2 ? 0 : -1);
    if(value==0) {
        sigdelset(&blocked,SIGUSR1);
        if(sigprocmask(SIG_SETMASK,&blocked,NULL)) _exit(90);
        if(mode==1) bionic__longjmp(env,23);
        bionic_siglongjmp(env,23);
    }
    int result=0;
    if(value!=23 || sigprocmask(SIG_SETMASK,NULL,&current)) result=6;
    else if(sigismember(&current,SIGUSR1)!=(mode==0 || mode==3)) result=7;
    if(sigprocmask(SIG_SETMASK,&original,NULL)) result=8;
    return result;
}

int run_jump_tests(void) {
    int result=values();
    if(result) return result;
    for(int mode=0;mode<4;mode++) if((result=masks(mode))) return result;
    if(jump_register_test()) return 9;
    for(int mode=0;mode<2;mode++) {
        pid_t child=fork();
        if(child<0) return 10;
        if(child==0) {
            buffer env;
            if(bionic_setjmp(env)!=0) _exit(99);
            if(mode==0) {
                env[8]^=1;
                bionic_longjmp(env,1);
            }
            pthread_t worker;
            if(pthread_create(&worker,NULL,wrong_thread,env)) _exit(98);
            pthread_join(worker,NULL);
            _exit(97);
        }
        int status;
        if(waitpid(child,&status,0)!=child || !WIFSIGNALED(status) || WTERMSIG(status)!=SIGABRT) return 11;
    }
    return 0;
}
