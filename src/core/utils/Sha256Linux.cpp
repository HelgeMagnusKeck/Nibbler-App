// Sha256 on Linux: the hash of the model files and downloads, written here
// (FIPS 180-4) rather than taken from a library the application would then
// depend on. The SHA-256 instructions of Arm's and x86's processors do the
// rounds where they are there, which keeps the hash of 45 GB near the
// disk's speed; plain C++ does them elsewhere.

#include "Sha256.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <memory>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#include <asm/hwcap.h>
#include <sys/auxv.h>
#elif defined(__x86_64__)
#include <cpuid.h>
#include <immintrin.h>
#endif

namespace nibbler {

namespace {

constexpr uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

constexpr uint32_t kInitial[8] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
};

// What a Sha256 object's opaque pointer points to.
struct State {
    uint32_t h[8];
    unsigned char block[64];
    size_t blockUsed = 0;
    uint64_t total = 0;

    State() { reset(); }
    void reset()
    {
        std::memcpy(h, kInitial, sizeof(h));
        blockUsed = 0;
        total = 0;
    }
};

inline uint32_t rotr(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

inline uint32_t loadBigEndian(const unsigned char* p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

// The rounds in plain C++, `count` blocks of 64 bytes.
void compressPortable(uint32_t* h, const unsigned char* data, size_t count)
{
    for (; count > 0; --count, data += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = loadBigEndian(data + 4 * i);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = k + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g))
                              + kRound[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            k = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += k;
    }
}

#if defined(__aarch64__)
// The rounds on the Armv8 SHA-256 instructions: four rounds an
// instruction pair, the message schedule two instructions a quarter.
__attribute__((target("+sha2"))) void compressArm(uint32_t* h, const unsigned char* data, size_t count)
{
    uint32x4_t abcd = vld1q_u32(h);
    uint32x4_t efgh = vld1q_u32(h + 4);
    for (; count > 0; --count, data += 64) {
        const uint32x4_t abcdSaved = abcd;
        const uint32x4_t efghSaved = efgh;
        uint32x4_t m[4];
        for (int i = 0; i < 4; ++i)
            m[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(data + 16 * i)));
        for (int i = 0; i < 16; ++i) {
            const uint32x4_t wk = vaddq_u32(m[i & 3], vld1q_u32(kRound + 4 * i));
            const uint32x4_t before = abcd;
            abcd = vsha256hq_u32(abcd, efgh, wk);
            efgh = vsha256h2q_u32(efgh, before, wk);
            if (i < 12)
                m[i & 3] = vsha256su1q_u32(vsha256su0q_u32(m[i & 3], m[(i + 1) & 3]), m[(i + 2) & 3],
                                           m[(i + 3) & 3]);
        }
        abcd = vaddq_u32(abcd, abcdSaved);
        efgh = vaddq_u32(efgh, efghSaved);
    }
    vst1q_u32(h, abcd);
    vst1q_u32(h + 4, efgh);
}
#elif defined(__x86_64__)
// The same on x86's, which keep the state as ABEF and CDGH and do two
// rounds an instruction.
__attribute__((target("sha,sse4.1"))) void compressX86(uint32_t* h, const unsigned char* data, size_t count)
{
    const __m128i swap = _mm_set_epi64x(0x0c0d0e0f08090a0bll, 0x0405060700010203ll);
    const __m128i cdab = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(h)), 0xb1);
    const __m128i efgh = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(h + 4)), 0x1b);
    __m128i abef = _mm_alignr_epi8(cdab, efgh, 8);
    __m128i cdgh = _mm_blend_epi16(efgh, cdab, 0xf0);
    for (; count > 0; --count, data += 64) {
        const __m128i abefSaved = abef;
        const __m128i cdghSaved = cdgh;
        __m128i m[4];
        for (int i = 0; i < 4; ++i)
            m[i] = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(data + 16 * i)), swap);
        for (int i = 0; i < 16; ++i) {
            const __m128i wk = _mm_add_epi32(m[i & 3], _mm_loadu_si128(reinterpret_cast<const __m128i*>(kRound + 4 * i)));
            cdgh = _mm_sha256rnds2_epu32(cdgh, abef, wk);
            abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(wk, 0x0e));
            if (i < 12) {
                const __m128i late = m[(i + 3) & 3];
                const __m128i mixed = _mm_add_epi32(_mm_sha256msg1_epu32(m[i & 3], m[(i + 1) & 3]),
                                                    _mm_alignr_epi8(late, m[(i + 2) & 3], 4));
                m[i & 3] = _mm_sha256msg2_epu32(mixed, late);
            }
        }
        abef = _mm_add_epi32(abef, abefSaved);
        cdgh = _mm_add_epi32(cdgh, cdghSaved);
    }
    const __m128i feba = _mm_shuffle_epi32(abef, 0x1b);
    const __m128i dchg = _mm_shuffle_epi32(cdgh, 0xb1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(h), _mm_blend_epi16(feba, dchg, 0xf0));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(h + 4), _mm_alignr_epi8(dchg, feba, 8));
}

bool hasShaInstructions()
{
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid(1, &a, &b, &c, &d) || !(c & bit_SSE4_1))
        return false;
    return __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & bit_SHA);
}
#endif

using Compress = void (*)(uint32_t*, const unsigned char*, size_t);

// Chosen once: the processor's instructions where the kernel says it has
// them. NIBBLER_SHA256_PORTABLE=1 forces the plain rounds, for the test
// that checks both give the same digests.
Compress compressor()
{
    static const Compress chosen = [] {
        const char* forced = std::getenv("NIBBLER_SHA256_PORTABLE");
        if (forced && std::strcmp(forced, "1") == 0)
            return &compressPortable;
#if defined(__aarch64__)
        if (getauxval(AT_HWCAP) & HWCAP_SHA2)
            return &compressArm;
#elif defined(__x86_64__)
        if (hasShaInstructions())
            return &compressX86;
#endif
        return &compressPortable;
    }();
    return chosen;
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

State* stateOf(void* hash)
{
    return static_cast<State*>(hash);
}

// Large reads: the kernel reads ahead, and each call costs the same
// whatever its size.
constexpr size_t kReadSize = 8u << 20;
// How often a file hash reports, in bytes read.
constexpr int64_t kProgressEvery = 32ll << 20;

} // namespace

Sha256::Sha256()
    : m_hash(new State())
{
}

Sha256::~Sha256()
{
    delete stateOf(m_hash);
}

void Sha256::update(const void* data, size_t size)
{
    State& s = *stateOf(m_hash);
    const auto* bytes = static_cast<const unsigned char*>(data);
    s.total += size;
    if (s.blockUsed > 0) {
        const size_t take = std::min(size, sizeof(s.block) - s.blockUsed);
        std::memcpy(s.block + s.blockUsed, bytes, take);
        s.blockUsed += take;
        bytes += take;
        size -= take;
        if (s.blockUsed < sizeof(s.block))
            return;
        compressor()(s.h, s.block, 1);
        s.blockUsed = 0;
    }
    const size_t whole = size / 64;
    if (whole > 0) {
        compressor()(s.h, bytes, whole);
        bytes += whole * 64;
        size -= whole * 64;
    }
    if (size > 0) {
        std::memcpy(s.block, bytes, size);
        s.blockUsed = size;
    }
}

std::string Sha256::finishHex()
{
    State& s = *stateOf(m_hash);
    const uint64_t bits = s.total * 8;
    // A one bit, zeros to 56 bytes into the last block, then the length.
    unsigned char tail[72] = { 0x80 };
    const size_t padding = (s.blockUsed < 56 ? 56 : 120) - s.blockUsed;
    for (int i = 0; i < 8; ++i)
        tail[padding + i] = static_cast<unsigned char>(bits >> (56 - 8 * i));
    update(tail, padding + 8);

    unsigned char digest[32];
    for (int i = 0; i < 8; ++i) {
        digest[4 * i] = static_cast<unsigned char>(s.h[i] >> 24);
        digest[4 * i + 1] = static_cast<unsigned char>(s.h[i] >> 16);
        digest[4 * i + 2] = static_cast<unsigned char>(s.h[i] >> 8);
        digest[4 * i + 3] = static_cast<unsigned char>(s.h[i]);
    }
    s.reset();
    return toHex(digest, sizeof(digest));
}

void Sha256::reset()
{
    stateOf(m_hash)->reset();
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
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0)
        return std::nullopt;
    struct stat info {};
    if (::fstat(file, &info) != 0 || !S_ISREG(info.st_mode)) {
        ::close(file);
        return std::nullopt;
    }
    ::posix_fadvise(file, 0, 0, POSIX_FADV_SEQUENTIAL);
    int64_t total = static_cast<int64_t>(info.st_size);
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
        const size_t want = static_cast<size_t>(std::min<int64_t>(kReadSize, total - done));
        const ssize_t got = ::read(file, buffer.get(), want);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0) {
            failed = true;
            break;
        }
        hash.update(buffer.get(), static_cast<size_t>(got));
        done += got;
        if (options.progress && done >= nextReport) {
            options.progress(done, total);
            nextReport = done + kProgressEvery;
        }
    }
    ::close(file);
    if (failed)
        return std::nullopt;
    if (options.progress)
        options.progress(done, total);
    return hash.finishHex();
}

} // namespace nibbler
