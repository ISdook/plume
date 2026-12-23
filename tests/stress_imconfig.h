// Stress build only (tests/build_stress.sh): failed ImGui checks are logged to stress.log and counted, not ignored
#pragma once
#include <cstdio>
extern FILE* g_stressAssertLog;
extern int g_stressAssertCount;
void stressAssert(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) ((_EXPR) ? (void)0 : stressAssert(#_EXPR, __FILE__, __LINE__))
