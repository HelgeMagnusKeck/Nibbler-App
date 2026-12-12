#include "Sha256.h"

#include "WideString.h"

#include <algorithm>
#include <memory>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>

namespace nibbler {

namespace {

// One algorithm provider for the process: opening one is the expensive
// part, and a provider may be shared between threads.
BCRYPT_ALG_HANDLE provider()
{
    static const BCRYPT_ALG_HANDLE handle = [] {
        BCRYPT_ALG_HANDLE h = nullptr;
        if (BCryptOpenAlgorithmProvider(&h, BCRYPT_SHA256_ALGORITHM, nullptr,
                                        BCRYPT_HASH_REUSABLE_FLAG)
            < 0)
            return static_cast<BCRYPT_ALG_HANDLE>(nullptr);
        return h;
    }();
    return handle;
}

std::string toHex(const unsigned char* bytes, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out += digits[bytes[i] >> 4];
        out += digits[bytes[i] & 0x0f];
    }
    return out;
}

// Large reads: the file system reads ahead, and each call costs the same
// whatever its size.
constexpr DWORD kReadSize = 8u << 20;
// How often a file hash reports, in bytes read.
constexpr int64_t kProgressEvery = 32ll << 20;

} // namespace

Sha256::Sha256()
{
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCRYPT_ALG_HANDLE alg = provider();
        alg && BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, BCRYPT_HASH_REUSABLE_FLAG) >= 0)
        m_hash = hash;
}

Sha256::~Sha256()
{
    if (m_hash)
        BCryptDestroyHash(static_cast<BCRYPT_HASH_HANDLE>(m_hash));
}

void Sha256::update(const void* data, size_t size)
{
    if (!m_hash)
        return;
    const auto* bytes = static_cast<const unsigned char*>(data);
    // BCryptHashData takes a ULONG length.
    while (size > 0) {
        const ULONG piece = static_cast<ULONG>(std::min<size_t>(size, 1u << 30));
        BCryptHashData(static_cast<BCRYPT_HASH_HANDLE>(m_hash), const_cast<PUCHAR>(bytes), piece, 0);
        bytes += piece;
        size -= piece;
    }
}

std::string Sha256::finishHex()
{
    if (!m_hash)
        return {};
    unsigned char digest[32];
    // A reusable hash starts over once finished.
    if (BCryptFinishHash(static_cast<BCRYPT_HASH_HANDLE>(m_hash), digest, sizeof(digest), 0) < 0)
        return {};
    return toHex(digest, sizeof(digest));
}

void Sha256::reset()
{
    // Finishing is what resets a reusable hash.
    if (m_hash) {
        unsigned char digest[32];
        BCryptFinishHash(static_cast<BCRYPT_HASH_HANDLE>(m_hash), digest, sizeof(digest), 0);
    }
}

std::string Sha256::hex(const void* data, size_t size)
{
    Sha256 hash;
    hash.update(data, size);
    return hash.finishHex();
}

std::optional<std::string> Sha256::ofFile(const std::string& path, const FileOptions& options)
{
    Sha256 hash;
    if (!hash.isValid())
        return std::nullopt;
    HANDLE file = CreateFileW(toWide(path).c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return std::nullopt;
    LARGE_INTEGER size {};
    GetFileSizeEx(file, &size);
    int64_t total = size.QuadPart;
    if (options.limit >= 0)
        total = std::min(total, options.limit);

    std::unique_ptr<unsigned char[]> buffer(new unsigned char[kReadSize]);
    int64_t done = 0;
    int64_t nextReport = 0;
    bool failed = false;
    while (done < total) {
        if (options.cancelled && options.cancelled()) {
            failed = true;
            break;
        }
        const DWORD want = static_cast<DWORD>(std::min<int64_t>(kReadSize, total - done));
        DWORD got = 0;
        if (!ReadFile(file, buffer.get(), want, &got, nullptr) || got == 0) {
            failed = true;
            break;
        }
        hash.update(buffer.get(), got);
        done += got;
        if (options.progress && done >= nextReport) {
            options.progress(done, total);
            nextReport = done + kProgressEvery;
        }
    }
    CloseHandle(file);
    if (failed)
        return std::nullopt;
    if (options.progress)
        options.progress(done, total);
    return hash.finishHex();
}

} // namespace nibbler
