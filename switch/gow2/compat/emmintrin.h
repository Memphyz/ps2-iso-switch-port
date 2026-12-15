#pragma once

// The runtime includes <emmintrin.h> directly in some files; on the Switch the SSE
// intrinsics come from sse2neon, as through USE_SSE2NEON elsewhere.
#include "sse2neon.h"

#include "nx_rdtsc.h"
