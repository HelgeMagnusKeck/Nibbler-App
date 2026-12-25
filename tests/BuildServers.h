#pragma once

// For the cases of what an x64 build leaves out (src/core/Machine.h,
// ServerKinds::kAll): they are skipped there. In NIBBLER_INIT_TEST_CASE()
// the first of them skips the suite.

#include "NibblerTest.h"

#include "core/Machine.h"
#include "server/MistralServer.h"

// About another server than Nemotron Cascade-3's, or about the choice
// between several.
#define NIBBLER_NEEDS_ALL_SERVERS()                                                                                  \
    do {                                                                                                             \
        if constexpr (!nibbler::ServerKinds::kSeveral)                                                               \
            NIBBLER_SKIP("this build has one server");                                                               \
    } while (false)

// About a setting the Cascade server's page leaves out on x64: the draft
// model, requests at once, the 4-bit prompt path, the wide rounds.
#define NIBBLER_NEEDS_N1X_OPTIONS()                                                                                  \
    do {                                                                                                             \
        if constexpr (nibbler::Machine::kX64)                                                                        \
            NIBBLER_SKIP("no such setting on this machine");                                                         \
    } while (false)
