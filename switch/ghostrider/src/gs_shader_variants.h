// Light versions of the GS fragment shader (gs_shader_variants.cpp).
#pragma once

#include <string>

constexpr int kGsVariants = 5 * 4;

void gow_gs_variant_source(const std::string &text); // the GS shaders' final text (glfw_egl.cpp)
unsigned gow_gs_variant_build(int index);            // a linked program, or 0
