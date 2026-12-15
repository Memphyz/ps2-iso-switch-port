#include "runtime/ps2_vu1.h"
#include "runtime/ps2_vu1_native.h"
#include <cstdlib>
#include <cstring>
int main(int argc, char **argv) // <tasks.bin> <reps> [exact]
{
    return VU1NativeAccess::replayTasks(argv[1], unsigned(std::atoi(argv[2])), argc > 3 && !std::strcmp(argv[3], "exact"));
}
