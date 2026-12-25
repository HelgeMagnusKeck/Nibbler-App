#pragma once

// Which machine this build is for. The one place that asks the compiler:
// everything that differs by the processor -- the servers there are
// (ServerKinds::kAll), the downloads' names, the PC check, the texts --
// goes by what is said here.
//
//   Arm64  Windows on the RTX Spark N1X and Linux on the DGX Spark: one
//          memory, a share of it the GPU's. All three servers.
//   x64    Windows on a laptop with an RTX 4070 Laptop GPU: 8 GB of the
//          GPU's own, the processor working on the rest of the model. The
//          Nemotron Cascade-3 server alone has a package for it.

namespace nibbler::Machine {

#ifdef _M_X64
inline constexpr bool kX64 = true;
// As the application names it on Home and the installer in its file name.
inline constexpr const char* kArchitecture = "x64";
// The system, in the sentences that name it.
inline constexpr const char* kSystem = "Windows on x64";
// What a server's package ends with: "Nibbler-Cascade-0.4.12" and this.
inline constexpr const char* kPackageSuffix = "-win-x64.zip";
#else
inline constexpr bool kX64 = false;
inline constexpr const char* kArchitecture = "arm64";
inline constexpr const char* kSystem = "Windows on Arm";
#ifdef _WIN32
inline constexpr const char* kPackageSuffix = "-win-arm64.zip";
#else
inline constexpr const char* kPackageSuffix = "-linux-arm64.tar.gz";
#endif
#endif

} // namespace nibbler::Machine
