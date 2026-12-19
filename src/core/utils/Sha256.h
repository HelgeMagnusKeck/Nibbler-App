#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace nibbler {

// How Sha256::ofFile() reads a file. Outside the class, so that it is a
// complete type where ofFile()'s default argument names it (GCC wants
// that of a struct with member initializers).
struct Sha256FileOptions {
    // Hears the bytes read so far and the file's size, at most every few
    // megabytes.
    std::function<void(int64_t done, int64_t total)> progress;
    // Asked as often; true ends the read early.
    std::function<bool()> cancelled;
    // Hashes only the first `limit` bytes; -1 for the whole file.
    int64_t limit = -1;
};

// SHA-256, through the system's own implementation (CNG, bcrypt.dll),
// which uses the processor's SHA instructions: the model files are
// checked by it, some 45 GB of them, and a hash that ran at a fraction of
// the disk's speed would be what the user waits on.
//
// On Linux there is no such system library to lean on without a new
// dependency, so the hash is the application's own (Sha256Linux.cpp): the
// processor's SHA-256 instructions where it has them (the DGX Spark's
// Arm cores do), plain C++ otherwise.
//
// Fed in pieces, so a download can be hashed as it arrives and a file
// read once.
class Sha256
{
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    // False when the system would not give a hash object: then every
    // result is empty.
    bool isValid() const { return m_hash != nullptr; }

    void update(const void* data, size_t size);
    // The digest of everything fed since the start or the last reset, as
    // 64 lower-case hex digits; the object starts over after it.
    std::string finishHex();
    void reset();

    // The digest of `data`.
    static std::string hex(const void* data, size_t size);

    // Reads `path` (UTF-8) from its start and hashes it. `progress`, where
    // given, hears the bytes read so far and the file's size, at most
    // every few megabytes; `cancelled`, where given, is asked as often and
    // ends the read early. Nothing when the file cannot be read or the
    // read was cancelled.
    using FileOptions = Sha256FileOptions;
    static std::optional<std::string> ofFile(const std::string& path, const FileOptions& options = {});

private:
    void* m_hash = nullptr;
};

} // namespace nibbler
