#!/bin/sh
# Cross-compiles CityScope for Windows x86 with clang-cl / lld-link, without the MSVC SDK or CRT.
set -e
cd "$(dirname "$0")"
VERSION=${VERSION:-1.1.0}
LLVM=${LLVM:-18}  # LLVM major version of clang-cl / lld-link / llvm-rc / llvm-dlltool (GitHub build: 20)
OUT=build
mkdir -p $OUT/obj $OUT/lib
for d in kernel32 user32 version shell32; do
  llvm-dlltool-$LLVM -m i386 -k -d tools/def/$d.def -l $OUT/lib/$d.lib
done
CFLAGS="--target=i686-pc-windows-msvc /O2 /GS- /GR- /EHs-c- /Zl /Gy /arch:SSE2 /W4 -Wno-unused-parameter -Wno-language-extension-token /std:c++17 -Xclang -ffreestanding -fno-builtin -Wno-unused-private-field -Wno-ignored-qualifiers -DPLUGIN_VERSION=\"$VERSION\""
clang-cl-$LLVM --target=i686-pc-windows-msvc /O2 /GS- /Zl /Gy -Xclang -ffreestanding -fno-builtin /I third_party/shim /c third_party/hde/hde32.c /Fo$OUT/obj/hde32.obj
clang-cl-$LLVM --target=i686-pc-windows-msvc /O2 /GS- /Zl /Gy -Xclang -ffreestanding -fno-builtin /I third_party/shim_stb -Wno-everything /c third_party/stb/stbiw_impl.c /Fo$OUT/obj/stbiw.obj
clang-cl-$LLVM --target=i686-pc-windows-msvc /O2 /GS- /Zl /Gy /arch:SSE2 -msse2 -Xclang -ffreestanding -fno-builtin /I third_party/shim_stb -Wno-everything /c third_party/stb/stbi_impl.c /Fo$OUT/obj/stbi.obj
python3 -I tools/embed_viewer.py viewer/viewer.html src/viewer_html.h
python3 -I tools/embed_viewer.py dist/CityScope.ini src/default_ini.h kDefaultIni
llvm-rc-$LLVM /FO $OUT/obj/version.res src/version.rc
objs=""
for f in main tiles layertile neighbours dxt fingerprint confirm loading menu common hook rt watchdog; do
  clang-cl-$LLVM $CFLAGS /c src/$f.cpp /Fo$OUT/obj/$f.obj
  objs="$objs $OUT/obj/$f.obj"
done
lld-link-$LLVM /DLL /NODEFAULTLIB /ENTRY:DllMain /SUBSYSTEM:WINDOWS /MACHINE:X86 /OPT:REF /OPT:ICF \
  /OUT:$OUT/CityScope.dll $objs $OUT/obj/hde32.obj $OUT/obj/stbiw.obj $OUT/obj/stbi.obj $OUT/obj/version.res $OUT/lib/kernel32.lib $OUT/lib/user32.lib $OUT/lib/version.lib $OUT/lib/shell32.lib
# 1.0.0: the bench build (Wine test harness, not published): main.cpp with CS_BENCH (TileCacheSlots read from the ini, for a tiny
# cache), never shipped
mkdir -p $OUT/bench
clang-cl-$LLVM $CFLAGS -DCS_BENCH /c src/main.cpp /Fo$OUT/obj/main_bench.obj
lld-link-$LLVM /DLL /NODEFAULTLIB /ENTRY:DllMain /SUBSYSTEM:WINDOWS /MACHINE:X86 /OPT:REF /OPT:ICF \
  /OUT:$OUT/bench/CityScope.dll $(echo $objs | sed "s#$OUT/obj/main.obj#$OUT/obj/main_bench.obj#") $OUT/obj/hde32.obj $OUT/obj/stbiw.obj $OUT/obj/stbi.obj $OUT/obj/version.res $OUT/lib/kernel32.lib $OUT/lib/user32.lib $OUT/lib/version.lib $OUT/lib/shell32.lib
ls -l $OUT/*.dll $OUT/bench/*.dll
