#pragma once
#include <signal.h>

namespace PageFaults {
// Rockchip's 5.10 kernel on the Miyoo Flip reports PROT_NONE accesses from multithreaded
// processes as SEGV_MAPERR; other supported kernels report SEGV_ACCERR.
inline bool protection(const siginfo_t* info) {
    return info->si_code == SEGV_ACCERR || info->si_code == SEGV_MAPERR;
}
}
