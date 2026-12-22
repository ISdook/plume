#include "stress_imconfig.h"
#include "imgui.h"
#include "imgui_internal.h"
FILE* g_stressAssertLog = nullptr;
int g_stressAssertCount = 0;
void stressAssert(const char* expr, const char* file, int line) {
    ImGuiContext* g = ImGui::GetCurrentContext();
    const char* win = g && g->CurrentWindow ? g->CurrentWindow->Name : "-";
    if (++g_stressAssertCount <= 50 && g_stressAssertLog)
        fprintf(g_stressAssertLog, "IMGUI CHECK FAILED: %s (%s:%d) in window %s\n", expr, file, line, win), fflush(g_stressAssertLog);
}
