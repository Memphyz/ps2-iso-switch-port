#!/bin/sh
# build.sh <out> [-D...]; REG=<regions dir>
set -e
cd /c/Github/guitar-hero-nsp-port/build/gow2-test/vb
out=$1; shift; obj=obj-$out; mkdir -p $obj
CXX=$(ls -d ../../gow-pc/data/_tools/llvm-mingw*/bin)/clang++.exe
G=C:/gow2-build-clang; P=C:/Github/guitar-hero-nsp-port/build/gow2-pc/engine/runtime/PS2Recomp
F="-fno-strict-aliasing -fwrapv -fno-math-errno -fno-trapping-math -march=x86-64-v2 -O2 -DNDEBUG -std=gnu++20 -ffp-contract=off -DGRAPHICS_API_OPENGL_33 -DPLATFORM_DESKTOP -DPS2X_ENABLE_IOP_RPC_TRACE=0 -DPS2X_HAS_FFMPEG=0 -Irt/include -Irt/src/lib/vu -I$P/ps2xRuntime/src/lib -I$P/ps2xRuntime/src/lib/Kernel -I$G/_deps/xxhash-src -I$G/_deps/raylib-src/src -I$P/ps2xIOP/include $*"
GEN=../../gow2-vu1n
jobs=0
for f in main.cpp rt/src/lib/vu/ps2_vu1_core.cpp rt/src/lib/vu/ps2_vu1_upper.cpp rt/src/lib/vu/ps2_vu1_lower.cpp $GEN/vu1n_*.cpp $REG/vu1n_region*.cpp; do
  o=$obj/$(basename $f .cpp).o
  case $f in *vu1n_*) [ -f $o ] && [ $o -nt $f ] && [ $o -nt rt/include/runtime/ps2_vu1_native.h ] && [ $o -nt rt/src/lib/vu/ps2_vu1_native.inl ] && continue;; esac
  $CXX $F -c $f -o $o & jobs=$((jobs+1)); [ $((jobs%5)) = 0 ] && wait
done; wait
$CXX -static -o $out.exe $obj/*.o $G/ps2xRuntime/libps2_runtime.a $G/ps2xRuntime/librlImGui.a $G/ps2xRuntime/libimgui.a $G/ps2xRuntime/liblibmpeg2.a $G/ps2xIOP/libps2_iop.a $G/_deps/raylib-build/raylib/libraylib.a -lopengl32 -lglu32 -lwinmm -lpthread -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32 -lws2_32 -ldbghelp
