#!/bin/sh
# Builds the driver for this computer and runs it in front of Mesa's software Vulkan driver: the picture must be the same with and without it.
#   scripts/test.sh [folder with the Vulkan headers]
set -eu
cd "$(dirname "$0")/.."
B=build/host; mkdir -p "$B"; INC=${1:+-I$1}
LVP=${LVP:-$(ls /usr/lib/*/libvulkan_lvp.so | head -1)}
W="-std=gnu11 -DVK_NO_PROTOTYPES -Wall -Wextra -Werror -O1 -g $INC -DROSCHEL_VERSION=\"$(cat VERSION)\""
glslangValidator -V --vn tri_vert -o "$B/tri_vert.h" tests/tri.vert > /dev/null
glslangValidator -V --vn tri_frag -o "$B/tri_frag.h" tests/tri.frag > /dev/null
cc $W -fPIC -shared -fvisibility=hidden -Wl,-Bsymbolic -Wl,--version-script=src/exports.map -Wl,-z,defs -o "$B/libvulkan_roschel.so" src/*.c -ldl -lpthread
cc $W -Wno-missing-field-initializers -I"$B" -o "$B/t_draw" tests/t_draw.c -ldl
A=$("$B/t_draw" "$LVP")
rm -f "$B/log.txt"
R=$(ROSCHEL_STOCK="$LVP" ROSCHEL_LOG="$B/log.txt" "$B/t_draw" "$B/libvulkan_roschel.so" 360)
cat "$B/log.txt"
[ "$A" = "$R" ] || { echo "FAIL: picture $R, without the driver $A"; exit 1; }
for want in "app: t_draw" "GPU: llvmpipe" "render target 64x64" " fps, " "draws 2.0" "passes 2.0" "loading 1.0" "joinable 1.0"; do
    grep -q "$want" "$B/log.txt" || { echo "FAIL: the log has no \"$want\""; exit 1; }
done
if ROSCHEL_STOCK=/nowhere.so ROSCHEL_LOG=0 "$B/t_draw" "$B/libvulkan_roschel.so" 2> /dev/null; then echo "FAIL: opened without a stock driver"; exit 1; fi
echo "PASS: same picture ($A)"
