// backtrace() for switch/compat/execinfo.h, and what an uncaught exception
// was: on the Switch abort() leaves only "signal 6" in the log.

#include <execinfo.h>

#include <switch.h>
#include <unwind.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <typeinfo>
#include <unistd.h>
#include <cxxabi.h>

namespace
{
    struct Walk
    {
        void **buffer;
        int size;
        int count;
    };

    _Unwind_Reason_Code step(_Unwind_Context *context, void *arg)
    {
        Walk &walk = *static_cast<Walk *>(arg);
        if (walk.count >= walk.size)
            return _URC_END_OF_STACK;
        const uintptr_t pc = _Unwind_GetIP(context);
        if (pc == 0)
            return _URC_END_OF_STACK;
        walk.buffer[walk.count++] = reinterpret_cast<void *>(pc);
        return _URC_NO_REASON;
    }

    // Where the executable's code was loaded: the start of the mapping that
    // holds this function.
    uintptr_t moduleBase()
    {
        MemoryInfo info{};
        u32 page = 0;
        if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&moduleBase))))
            return 0;
        return info.addr;
    }

    void say(int fd, const char *text)
    {
        ::write(fd, text, std::strlen(text));
    }

    void onTerminate()
    {
        char line[512];
        const char *type = "none";
        const char *what = "";
        if (std::exception_ptr current = std::current_exception())
        {
            if (const std::type_info *info = abi::__cxa_current_exception_type())
                type = info->name();
            try
            {
                std::rethrow_exception(current);
            }
            catch (const std::exception &e)
            {
                std::snprintf(line, sizeof line, "[crash] uncaught %s: %s\n", type, e.what());
                say(STDERR_FILENO, line);
                what = nullptr;
            }
            catch (...)
            {
            }
        }
        if (what)
        {
            std::snprintf(line, sizeof line, "[crash] std::terminate, exception %s\n", type);
            say(STDERR_FILENO, line);
        }
        void *frames[48];
        const int n = backtrace(frames, 48);
        backtrace_symbols_fd(frames, n, STDERR_FILENO);
        std::abort();
    }

    const bool s_installed = (std::set_terminate(onTerminate), true);
}

extern "C" int backtrace(void **buffer, int size)
{
    Walk walk{buffer, size, 0};
    _Unwind_Backtrace(step, &walk);
    return walk.count;
}

extern "C" void backtrace_symbols_fd(void *const *buffer, int size, int fd)
{
    const uintptr_t base = moduleBase();
    char line[96];
    for (int i = 0; i < size; ++i)
    {
        const uintptr_t pc = reinterpret_cast<uintptr_t>(buffer[i]);
        std::snprintf(line, sizeof line, "  #%02d ghclassic.elf+0x%lx\n", i, static_cast<unsigned long>(pc - base));
        say(fd, line);
    }
}
