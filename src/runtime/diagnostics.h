#ifndef DAVE_DIAGNOSTICS_H
#define DAVE_DIAGNOSTICS_H

#include <signal.h>

#ifdef __cplusplus
extern "C" {
#endif
int dave_diagnostic_begin(sigset_t *previous);
void dave_diagnostic_end(const sigset_t *previous);
#ifdef __cplusplus
}
#endif

#endif
