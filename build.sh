#!/bin/sh
# Builds Plume.exe (single static exe) with MinGW-w64
# Linux: sh build.sh   Windows (MinGW-w64 g++ on PATH, e.g. WinLibs or MSYS2): CXX=g++ WINDRES=windres sh build.sh
set -e
cd "$(dirname "$0")"
# Dear ImGui is downloaded on the first build
[ -d third_party/imgui ] || git clone -q --depth 1 --branch v1.91.9 https://github.com/ocornut/imgui.git third_party/imgui
CXX=${CXX:-x86_64-w64-mingw32-g++-posix}
mkdir -p build/obj build/gen
# the changelog is built into the app ("What's new" window)
{ echo 'R"PLUMECL('; cat CHANGELOG.md; echo ')PLUMECL"'; } > build/gen/changelog.inc.tmp
cmp -s build/gen/changelog.inc.tmp build/gen/changelog.inc 2>/dev/null && rm build/gen/changelog.inc.tmp || mv build/gen/changelog.inc.tmp build/gen/changelog.inc
IM=third_party/imgui
FLAGS="-std=c++17 -O2 -DNDEBUG -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 \
 -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD -DIMGUI_DISABLE_DEMO_WINDOWS -DIMGUI_DISABLE_DEBUG_TOOLS \
 -I$IM -I$IM/backends -Ibuild/gen -ffunction-sections -fdata-sections -Wall -Wno-unused-function -Wno-missing-field-initializers"
SRCS="src/main.cpp src/app.cpp src/config.cpp src/devicedb.cpp src/hidpp.cpp src/device.cpp src/lighting.cpp src/keyboards.cpp src/wheels.cpp \
 src/actions.cpp src/hooks.cpp src/ui.cpp src/art.cpp src/trayicon.cpp src/trayflyout.cpp src/updater.cpp src/theme.cpp src/backdrop.cpp src/liquidglass.cpp src/shortcuts.cpp \
 $IM/imgui.cpp $IM/imgui_draw.cpp $IM/imgui_tables.cpp $IM/imgui_widgets.cpp $IM/imgui_demo.cpp \
 $IM/backends/imgui_impl_win32.cpp $IM/backends/imgui_impl_dx11.cpp $IM/misc/cpp/imgui_stdlib.cpp"
OBJS=""
for f in $SRCS; do
  o=build/obj/$(echo $f | tr '/' '_').o
  newer=0
  for h in src/*.h src/*.inc build/gen/changelog.inc; do [ "$h" -nt "$o" ] && newer=1; done
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ $newer = 1 ]; then
    echo "  CXX $f"
    $CXX $FLAGS -c "$f" -o "$o" &
  fi
  OBJS="$OBJS $o"
done
wait
${WINDRES:-x86_64-w64-mingw32-windres} -I res res/plume.rc -O coff -o build/obj/res.o
$CXX -o build/Plume.exe $OBJS build/obj/res.o -static -s -mwindows -municode -Wl,--gc-sections \
  -ld3d11 -ld3dcompiler_47 -ldxgi -ldwmapi -lhid -lsetupapi -lwinmm -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -luser32 -ladvapi32 -limm32 -lwinhttp -lbcrypt -ld2d1 -ldwrite -lwindowscodecs
ls -la build/Plume.exe
