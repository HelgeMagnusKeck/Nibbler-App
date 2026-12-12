#pragma once

#include "core/Geometry.h"

struct GLFWwindow;

// Windows' display scaling, followed.
//
// Windows gives a per-monitor-aware process -- which GLFW makes it --
// physical pixels for everything, and GLFW and ImGui's GLFW backend pass
// them on as they are. Laid out in those, the application would ignore the
// scaling the user picked: at 150 % it would come up two thirds the size
// of everything around it.
//
// So everything that crosses between Windows and ImGui is converted, and
// ImGui and every widget work in logical units: window positions and sizes,
// the monitors, the mouse, the main viewport's display size. The window is
// drawn at its monitor's scale (ImGui's per-viewport FramebufferScale), so
// its text and icons are rasterised at that density rather than stretched.
// How positions map is ui/ScreenMap's business.
namespace nibbler::DisplayScale {

// Takes over the coordinate handlers of ImGui's GLFW backend. Once, after
// ImGui_ImplGlfw_InitForOther, with the main window.
void install(GLFWwindow* mainWindow);

// Converts what ImGui_ImplGlfw_NewFrame has just written: the main
// viewport's display size and density, the monitors, and any mouse
// position it queued itself -- those from `firstEventId` on.
void afterBackendNewFrame(unsigned int firstEventId);

// The monitors read again: one came, went or changed its scale.
void refreshMonitors();

// Native pixels per logical unit for this window: its monitor's scale.
float scaleOf(GLFWwindow* window);

// A logical point on the desktop in native pixels.
Point toNative(const Point& logical);
// A point on the desktop in native pixels -- where Windows puts the tray
// icon, say -- in logical units.
PointF toLogical(const PointF& native);
// Native pixels per logical unit on the monitor at a native point, or the
// one nearest to it.
float scaleAtNative(const PointF& native);
// A logical size in this window's native pixels.
Size toNative(const Size& logical, GLFWwindow* window);

} // namespace nibbler::DisplayScale
