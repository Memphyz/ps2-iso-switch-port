#!/bin/sh
# Run from the devkitPro bash: builds bully_nx.nro against the separate prefix (Mesa 26).
cd "$(dirname "$0")"
export DEVKITPRO="$PWD/toolchain/opt/devkitpro"
export DEVKITA64="$DEVKITPRO/devkitA64" PATH="$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH"
M='-Wl,--start-group -lEGL -lGLESv2 -lglapi -lvulkan -lnvk -lnak -lnak_rs -lnil -lnir -lvtn -lcompiler -lcompiler_c_helpers -lvulkan_util -lnouveau_horizon -lnouveau_ws -lnouveau_mme -lnvidia_headers_c -lmesa_util_c11 -lblake3 -lmesa_util -lmesa_util_simd -lxmlconfig -lexpat -lxxhash -lzstd -lz -lstdc++ -lnx -lm -Wl,--end-group'
make -C bully_nx -j12 MESA_LIBS="$M" "$@"
