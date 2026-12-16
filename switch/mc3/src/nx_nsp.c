/* What an installed title lacks next to an NRO: the handle to its own process,
 * which hbloader gives an NRO and the runtime needs to map the console's memory
 * a second time. Atmosphere's kernel gives it as well. */
#include <switch.h>

#define CURRENT_PROCESS 65001 /* InfoType_MesosphereCurrentProcess */

Handle __real_envGetOwnProcessHandle(void);
Handle __wrap_envGetOwnProcessHandle(void);
Handle __wrap_envGetOwnProcessHandle(void)
{
    static Handle own = INVALID_HANDLE;
    Handle given = __real_envGetOwnProcessHandle();
    u64 value = 0;
    if (given != INVALID_HANDLE)
        return given;
    if (own == INVALID_HANDLE && R_SUCCEEDED(svcGetInfo(&value, CURRENT_PROCESS, INVALID_HANDLE, 0)) && value)
        own = (Handle)value;
    return own;
}
