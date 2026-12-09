// POSIX calls on the Switch that newlib lacks or that behave unlike the
// desktops upstream runs on. The wrapped ones are linked with
// -Wl,--wrap=<name>: every call goes to __wrap_<name>, which reaches the
// original as __real_<name>.

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// sysconf: newlib declares it, libnx does not provide it. Upstream's log
// (src/host/log.cpp) asks for the page size; Horizon's pages are 4 KB.
long sysconf(int name)
{
    switch (name)
    {
    case _SC_PAGESIZE:
        return 4096;
    case _SC_NPROCESSORS_ONLN:
    case _SC_NPROCESSORS_CONF:
        return 3;
    default:
        errno = EINVAL;
        return -1;
    }
}

// getcwd: libnx answers "sdmc:/switch/ghclassic". std::filesystem takes only
// a leading '/' as absolute, so absolute() puts the working directory in
// front of every sdmc: path again ("sdmc:/a/sdmc:/a/b"); SDL's pref path, and
// so every path upstream makes, start from getcwd. Without the default
// device's name the same directory reads "/switch/ghclassic", which libnx
// opens on sdmc and std::filesystem sees as absolute.
char *__real_getcwd(char *buf, size_t size);

char *__wrap_getcwd(char *buf, size_t size)
{
    char *got = __real_getcwd(buf, size);
    if (got && strncmp(got, "sdmc:/", 6) == 0)
        memmove(got, got + 5, strlen(got + 5) + 1);
    return got;
}

// rename: on the SD's FAT, renaming onto a file that exists fails, where
// POSIX replaces it. Upstream writes files to a .tmp and renames it over the
// old one (input.ini, settings.ini, save.bin).
int __real_rename(const char *from, const char *to);

int __wrap_rename(const char *from, const char *to)
{
    if (__real_rename(from, to) == 0)
        return 0;
    struct stat st;
    if (stat(to, &st) == 0 && !S_ISDIR(st.st_mode) && unlink(to) == 0)
        return __real_rename(from, to);
    return -1;
}

// pthread_detach: libnx's pthreads lack it (ENOSYS), so std::thread::detach()
// throws and the game aborts (src/game.cpp detaches its song scan). A
// detached thread here is just never joined: its stack and handle stay until
// the process exits, which for the few the game detaches is nothing.
#include <pthread.h>

int __real_pthread_detach(pthread_t thread);

int __wrap_pthread_detach(pthread_t thread)
{
    const int result = __real_pthread_detach(thread);
    return result == ENOSYS ? 0 : result;
}
