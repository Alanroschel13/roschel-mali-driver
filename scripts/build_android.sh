#!/bin/sh
# Builds the driver for 64-bit Android and packs it as the zip an emulator installs.   ANDROID_NDK_HOME=<ndk> scripts/build_android.sh
set -eu
cd "$(dirname "$0")/.."
V=$(cat VERSION); B=build/android; T=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin; SO=libvulkan_roschel.so
rm -rf "$B"; mkdir -p "$B"
"$T/aarch64-linux-android29-clang" -std=gnu11 -DVK_NO_PROTOTYPES -DROSCHEL_VERSION="\"$V\"" -Wall -Wextra -Werror -O2 -fPIC -shared -fvisibility=hidden \
    -Wl,-Bsymbolic -Wl,--version-script=src/exports.map -Wl,-z,defs -Wl,-z,nodelete -Wl,-z,max-page-size=16384 -Wl,-soname,$SO -o "$B/$SO" src/*.c -ldl -llog
"$T/llvm-strip" --strip-unneeded "$B/$SO"
"$T/llvm-readelf" -W --dyn-syms "$B/$SO" | grep -Eq ' 248 OBJECT +GLOBAL DEFAULT +[0-9]+ HMI$' || { echo "FAIL: no HMI of the right size"; exit 1; }
"$T/llvm-readelf" -W -d "$B/$SO" | grep NEEDED
"$T/llvm-readelf" -W -d "$B/$SO" | grep NEEDED | grep -Ev '\[(libc|libm|libdl|liblog)\.so\]' && { echo "FAIL: needs another library"; exit 1; }
"$T/llvm-readelf" -W -l "$B/$SO" | awk '$1 == "LOAD" && $NF != "0x4000" { bad = 1 } END { exit bad }' || { echo "FAIL: not aligned for 16 KiB pages"; exit 1; }
cat > "$B/meta.json" <<J
{
  "schemaVersion": 1,
  "name": "Roschel Mali Driver $V",
  "description": "For Arm Mali GPUs, made on the POCO X6 Pro (Mali-G615). Runs on top of the phone's own Arm driver.",
  "author": "Alan Roschel",
  "packageVersion": "1",
  "vendor": "ARM",
  "driverVersion": "$V",
  "minApi": 29,
  "libraryName": "$SO"
}
J
python3 -m json.tool "$B/meta.json" > /dev/null
(cd "$B" && zip -q -X "roschel-mali-driver-$V.zip" meta.json $SO && sha256sum "roschel-mali-driver-$V.zip" && unzip -l "roschel-mali-driver-$V.zip")
