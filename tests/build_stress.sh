#!/bin/sh
# Builds build/stress/Plume-stress.exe: Plume with the stress driver (src/stress.inc) and ImGui's checks on.
# Run it (Windows or Wine); it drives the window for a few thousand frames, idles 20 s, writes stress.log next to
# config.json and quits. Never shipped.
set -e
cd "$(dirname "$0")/.."
sh build.sh >/dev/null
CXX=${CXX:-x86_64-w64-mingw32-g++-posix}
IM=third_party/imgui
FLAGS="-std=c++17 -O2 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 \
 -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD -DIMGUI_DISABLE_DEMO_WINDOWS -DIMGUI_DISABLE_DEBUG_TOOLS -DPLUME_STRESS \
 -DIMGUI_USER_CONFIG=\"stress_imconfig.h\" -Itests -I$IM -I$IM/backends -Ibuild/gen -Wall -Wno-unused-function -Wno-missing-field-initializers"
mkdir -p build/stress
OBJS=""
for f in src/*.cpp tests/stress_assert.cpp $IM/imgui.cpp $IM/imgui_draw.cpp $IM/imgui_tables.cpp $IM/imgui_widgets.cpp $IM/imgui_demo.cpp \
         $IM/backends/imgui_impl_win32.cpp $IM/backends/imgui_impl_dx11.cpp $IM/misc/cpp/imgui_stdlib.cpp; do
  o=build/stress/$(echo $f | tr '/' '_').o
  $CXX $FLAGS -c "$f" -o "$o" &
  OBJS="$OBJS $o"
done
wait
$CXX -o build/stress/Plume-stress.exe $OBJS build/obj/res.o -static -mwindows -municode \
  -ld3d11 -ld3dcompiler_47 -ldxgi -ldwmapi -lhid -lsetupapi -lwinmm -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -luser32 \
  -ladvapi32 -limm32 -lwinhttp -lbcrypt -ld2d1 -ldwrite -lwindowscodecs -lpsapi -loleaut32
ls -la build/stress/Plume-stress.exe
