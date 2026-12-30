#pragma once

// Which machine this build is for. The one place that asks the compiler:
// everything that differs by the processor -- the downloads' names, the PC
// check, the texts -- goes by what is said here.
//
//   Arm64  Windows on the RTX Spark N1X and Linux on the DGX Spark: one
//          memory, a share of it the GPU's.
//   x64    Windows and Linux on a PC whose GPU has a memory of its own.

namespace nibbler::Machine {

#if defined(_M_X64) || defined(__x86_64__)
inline constexpr bool kX64 = true;
// As the application names it on Home and the installer in its file name.
inline constexpr const char* kArchitecture = "x64";
// The system, in the sentences that name it.
inline constexpr const char* kSystem = "Windows on x64";
#else
inline constexpr bool kX64 = false;
inline constexpr const char* kArchitecture = "arm64";
inline constexpr const char* kSystem = "Windows on Arm";
#endif

} // namespace nibbler::Machine
