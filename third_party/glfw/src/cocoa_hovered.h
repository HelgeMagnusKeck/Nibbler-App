//========================================================================
// Nibbler: an addition to GLFW's Cocoa backend, not part of GLFW.
//
// The window the window server last found under the cursor, which the
// hovered tests of all the windows share (_glfwWindowHoveredCocoa), and the
// rule for when it may answer again. A header of its own, needing nothing
// else of GLFW's, so that tests/tst_cocoahovered.cpp can include it.
//========================================================================

// The window found under the cursor: its number, where the cursor was and
// when it was asked, and when the answer was last dropped, in seconds of the
// platform's timer, which glfwSetTime does not move. Zeroed, as GLFW starts,
// it reads as asked the moment it was dropped, and does not answer
//
typedef struct _GLFWhoveredNS
{
    double          x, y;
    double          time;
    double          dropped;
    long            number;
} _GLFWhoveredNS;

// Returns whether the window found may answer again for the cursor at x, y at
// the timer's reading now: with the cursor exactly where it was, and for under
// a tenth of a second -- the longest another application's window may move
// under a still cursor unseen -- but not at all should the timer read earlier
// than it did, nor if it was asked before the answer was last dropped or less
// than a tenth of a second after (_glfwInvalidateHoveredCocoa). A drop marks a
// change as AppKit makes it, and the window server learns of a change to our
// windows only when Core Animation next commits; the window manager may
// reorder them later still, as for Cmd+`. An answer asked in between would be
// the one from before the change.
//
static inline int _glfwHoveredReusableCocoa(const _GLFWhoveredNS* hovered,
                                           double x, double y, double now)
{
    return hovered->x == x && hovered->y == y &&
           now >= hovered->time && now - hovered->time < 0.1 &&
           hovered->time - hovered->dropped >= 0.1;
}
