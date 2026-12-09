#pragma once

// glibc's backtrace API, which newlib on the Switch lacks. Upstream's crash
// handler (src/host/log.cpp) prints a backtrace with it. Implemented with the
// unwinder in switch/src/nx_backtrace.cpp; each frame is printed as an offset
// into the executable, for addr2line on the .elf.

#ifdef __cplusplus
extern "C" {
#endif

int backtrace(void **buffer, int size);
void backtrace_symbols_fd(void *const *buffer, int size, int fd);

#ifdef __cplusplus
}
#endif
