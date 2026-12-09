#pragma once

// Forced into every game-layer source on the Switch (-include). Upstream
// builds with clang everywhere; GCC (devkitA64) differs in two ways that
// upstream's files lean on:
//
// - <iostream> is not pulled in by the standard headers the way libc++ and
//   MSVC's do, so files using std::cerr without including it fail
//   (src/host/device_screen.cpp).
// - `struct R5900Context *` written inside namespace gh2 with no prior
//   declaration (src/render/native_environ.h) declares gh2::R5900Context.
//   Declared here first at global scope, the name finds ::R5900Context, the
//   runtime's.

#ifdef __cplusplus
#include <iostream>

struct R5900Context;
#endif
