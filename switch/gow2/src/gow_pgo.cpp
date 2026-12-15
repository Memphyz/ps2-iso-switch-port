// The instrumented build's side of profile-guided optimisation (GOW_PGO=generate,
// switch/gow/CMakeLists.txt). The game never exits on its own (HOME closes it),
// so libgcov's exit-time dump never runs: a thread dumps once GOW_PGO_DUMP_SECS
// (env.txt, default 240) have passed since start-up. libgcov names each counter
// file "sdmc:/gow2pgo\<mangled object path>.gcda", with the Windows host's
// separator, which FAT refuses: the fopen wrapper makes it '/'.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <thread>
#include <chrono>

extern "C" void __gcov_dump(void);
extern "C" FILE *__real_fopen(const char *path, const char *mode);

extern "C" FILE *__wrap_fopen(const char *path, const char *mode)
{
    static const char prefix[] = "sdmc:/gow2pgo\\";
    if (path && std::strncmp(path, prefix, sizeof(prefix) - 2) == 0)
    {
        char fixed[512];
        std::snprintf(fixed, sizeof(fixed), "%s", path);
        for (char *c = fixed; *c; ++c)
            if (*c == '\\')
                *c = '/';
        return __real_fopen(fixed, mode);
    }
    return __real_fopen(path, mode);
}

// Called at the end of userAppInit (gow_nx_startup.cpp), after env.txt: a
// thread started from a global constructor hung the instrumented build.
extern "C" void gow_pgo_start(void)
{
    std::thread([] {
        const char *v = std::getenv("GOW_PGO_DUMP_SECS");
        const int secs = v ? std::atoi(v) : 240;
        std::printf("[pgo] counters go to sdmc:/gow2pgo in %d s\n", secs);
        std::this_thread::sleep_for(std::chrono::seconds(secs));
        mkdir("sdmc:/gow2pgo", 0777);
        std::printf("[pgo] dumping counters to sdmc:/gow2pgo\n");
        __gcov_dump();
        std::printf("[pgo] dump done\n");
    }).detach();
}
