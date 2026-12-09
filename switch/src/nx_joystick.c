// Every pad SDL's Switch driver lists (it lists all eight npads, plugged in
// or not) has the same name, the same GUID and no path, so upstream, which
// tells controllers apart by GUID and path (host/device_id.h), took all
// eight for one controller and seated one with nothing plugged into it: no
// button played. Each gets the npad it reads as its path ("npad 1" for the
// handheld or first controller); SDL's instance IDs run 1 to 8 in npad
// order (SDL_sysjoystick.c, instance_id - 1 is the npad index).
#include <SDL3/SDL.h>
#include <stdio.h>

const char *__real_SDL_GetJoystickPath(SDL_Joystick *joystick);

const char *__wrap_SDL_GetJoystickPath(SDL_Joystick *joystick)
{
    static char paths[8][16];
    const char *real = __real_SDL_GetJoystickPath(joystick);
    if (real)
        return real;
    const SDL_JoystickID id = SDL_GetJoystickID(joystick);
    if (id < 1 || id > 8)
        return NULL;
    char *path = paths[id - 1];
    snprintf(path, sizeof paths[0], "npad %u", (unsigned)id);
    return path;
}

// SDL names a Switch controller's face buttons by where they sit, so its
// south button (what GH Classic's menus confirm with, the Xbox 360's A) is
// the Switch's B. With a and b, and x and y, exchanged in its mapping, each
// does what its letter does on the 360, as the game's on-screen glyphs show
// it: A confirms, B backs out. Joystick buttons 0 to 3 are A, B, X, Y
// (pad_mapping_default in SDL_sysjoystick.c).
#include <string.h>

bool __real_SDL_InitSubSystem(SDL_InitFlags flags);

// The value of one "name:value" field of a mapping string, or NULL.
static const char *field(const char *mapping, const char *name, size_t *length)
{
    const size_t n = strlen(name);
    const char *at = mapping;
    while (at && *at)
    {
        if (strncmp(at, name, n) == 0 && at[n] == ':')
        {
            const char *value = at + n + 1;
            const char *stop = strchr(value, ',');
            *length = stop ? (size_t)(stop - value) : strlen(value);
            return value;
        }
        at = strchr(at, ',');
        if (at)
            ++at;
    }
    return NULL;
}

static void swapFace(void)
{
    int count = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&count);
    const bool any = ids && count > 0;
    SDL_GUID guid;
    SDL_zero(guid);
    if (any)
        guid = SDL_GetJoystickGUIDForID(ids[0]);
    SDL_free(ids);
    if (!any)
        return;
    char *before = SDL_GetGamepadMappingForGUID(guid);
    if (!before)
    {
        fprintf(stderr, "[input] Switch controller: no mapping to change\n");
        return;
    }
    // Rebuilt field by field, a and b, x and y each given the other's.
    static const char *const names[4] = {"a", "b", "x", "y"};
    static const int other[4] = {1, 0, 3, 2};
    char mapping[1024] = "";
    size_t used = 0;
    const char *at = before;
    while (*at && used < sizeof mapping - 1)
    {
        const char *stop = strchr(at, ',');
        const size_t length = stop ? (size_t)(stop - at) : strlen(at);
        int swapped = -1;
        for (int i = 0; i < 4; ++i)
            if (at[0] == names[i][0] && at[1] == ':')
                swapped = i;
        size_t valueLength = 0;
        const char *value = swapped >= 0 ? field(before, names[other[swapped]], &valueLength) : NULL;
        if (value)
            used += (size_t)snprintf(mapping + used, sizeof mapping - used, "%s:%.*s,", names[swapped],
                                     (int)valueLength, value);
        else if (length)
            used += (size_t)snprintf(mapping + used, sizeof mapping - used, "%.*s,", (int)length, at);
        if (!stop)
            break;
        at = stop + 1;
    }
    const int added = SDL_AddGamepadMapping(mapping);
    fprintf(stderr, "[input] Switch face buttons as the 360's: %s\n[input]   was %s\n[input]   now %s\n",
            added < 0 ? SDL_GetError() : "mapped", before, mapping);
    SDL_free(before);
}

bool __wrap_SDL_InitSubSystem(SDL_InitFlags flags)
{
    const bool ok = __real_SDL_InitSubSystem(flags);
    static bool done = false;
    if (ok && !done && (flags & SDL_INIT_GAMEPAD))
    {
        done = true;
        swapFace();
    }
    return ok;
}

// One GHClassic runs on a console, so the controllers are always its own.
// Upstream finds out by opening and statting a file under tmp/ every half
// second on the main thread (host/owner.cpp, for two windows on one
// desktop); on the SD that took up to 35 ms a look, a hitch of its own.
// Linked with -Wl,--wrap=_ZN3gh25input15ownsControllersEv.
bool __wrap__ZN3gh25input15ownsControllersEv(void)
{
    return true;
}
