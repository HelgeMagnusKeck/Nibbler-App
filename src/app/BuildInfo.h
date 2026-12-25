#pragma once

// What the application knows of its own build, for the App section of
// Home: its version -- project(Nibbler VERSION ...)'s, the only place it
// is written -- the commit and the day it was built from, and the
// processor it is for.

#include "core/Machine.h"

namespace nibbler::BuildInfo {

// "0.1.0".
inline const char* version()
{
    return APP_VERSION;
}

// The commit's short hash, "+" after it where the tree had changes that
// were not committed; empty where the build could not ask git. Read when
// CMake configures the build, as the build scripts have it do each time
// (the file it is in, BuildInfo.cpp, is generated from
// cmake/BuildInfo.cpp.in).
const char* commit();

// The day the build was configured, "2026-12-14" (UTC).
const char* buildDate();

// The processor this copy is built for: "arm64" or "x64".
inline const char* architecture()
{
    return Machine::kArchitecture;
}

} // namespace nibbler::BuildInfo
