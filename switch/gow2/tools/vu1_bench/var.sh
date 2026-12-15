# var.sh <name> : build variant from obj-base reusing objects; REG must point at its regions
set -e; cd /c/Github/guitar-hero-nsp-port/build/gow2-test/vb
mkdir -p obj-$1; cp -p obj-base/*.o obj-$1/ 2>/dev/null || true; rm -f obj-$1/vu1n_region*.o obj-$1/main.o obj-$1/ps2_vu1_*.o
sh build.sh $1 > $1.build 2>&1 || { grep error $1.build | head; exit 1; }
