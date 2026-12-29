#include "config/sha1.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

// The processor's own SHA-1 instructions, where it has them: about four
// times the speed, on something that reads a whole game before it starts.
// Known at compile time on ARM (every Apple and Switch build has them); asked
// of the processor on x86.
#if defined(__ARM_NEON) && (defined(__ARM_FEATURE_SHA2) || defined(__ARM_FEATURE_CRYPTO))
#define DS_SHA1_ARM 1
#include <arm_neon.h>
#elif (defined(__x86_64__) || defined(__i386__)) && defined(__GNUC__)
#define DS_SHA1_X86 1
#include <cpuid.h>
#include <immintrin.h>
#endif

namespace ds {
namespace {

inline uint32_t rotl(uint32_t value, int bits) {
    return (value << bits) | (value >> (32 - bits));
}

#if defined(DS_SHA1_ARM)

void process_blocks_fast(uint32_t* state, const uint8_t* data, std::size_t blocks) {
    static const uint32_t kRound[4] = {0x5a827999u, 0x6ed9eba1u, 0x8f1bbcdcu, 0xca62c1d6u};
    uint32x4_t abcd = vld1q_u32(state);
    uint32_t e = state[4];
    for (; blocks > 0; --blocks, data += 64) {
        const uint32x4_t abcd_before = abcd;
        const uint32_t e_before = e;
        uint32x4_t w[4];
        for (int i = 0; i < 4; ++i) w[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(data + i * 16)));
        // Twenty steps of four rounds; w holds the last sixteen words, the
        // next four worked out over the oldest.
        for (int step = 0; step < 20; ++step) {
            const int at = step & 3;
            if (step >= 4) {
                w[at] = vsha1su1q_u32(vsha1su0q_u32(w[at], w[(at + 1) & 3], w[(at + 2) & 3]), w[(at + 3) & 3]);
            }
            const uint32x4_t words = vaddq_u32(w[at], vdupq_n_u32(kRound[step / 5]));
            const uint32_t next_e = vsha1h_u32(vgetq_lane_u32(abcd, 0));
            if (step < 5) {
                abcd = vsha1cq_u32(abcd, e, words);
            } else if (step >= 10 && step < 15) {
                abcd = vsha1mq_u32(abcd, e, words);
            } else {
                abcd = vsha1pq_u32(abcd, e, words);
            }
            e = next_e;
        }
        abcd = vaddq_u32(abcd, abcd_before);
        e += e_before;
    }
    vst1q_u32(state, abcd);
    state[4] = e;
}

constexpr bool has_fast_blocks() { return true; }

#elif defined(DS_SHA1_X86)

__attribute__((target("sha,sse4.1,ssse3"))) void process_blocks_fast(uint32_t* state, const uint8_t* data,
                                                                     std::size_t blocks) {
    const __m128i kSwap = _mm_set_epi64x(0x0001020304050607LL, 0x08090a0b0c0d0e0fLL);
    __m128i abcd = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(state)), 0x1b);
    __m128i e = _mm_set_epi32(static_cast<int>(state[4]), 0, 0, 0);
    for (; blocks > 0; --blocks, data += 64) {
        const __m128i abcd_before = abcd;
        const __m128i e_before = e;
        __m128i w[4];
        for (int i = 0; i < 4; ++i) {
            w[i] = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(data + i * 16)), kSwap);
        }
        // Twenty steps of four rounds; w holds the last sixteen words, the
        // next four worked out over the oldest.
        __m128i before_last = abcd;
        for (int step = 0; step < 20; ++step) {
            const int at = step & 3;
            if (step >= 4) {
                w[at] = _mm_sha1msg2_epu32(
                    _mm_xor_si128(_mm_sha1msg1_epu32(w[at], w[(at + 1) & 3]), w[(at + 2) & 3]), w[(at + 3) & 3]);
            }
            // What e is for these rounds comes from four rounds ago.
            const __m128i words = step == 0 ? _mm_add_epi32(e, w[0]) : _mm_sha1nexte_epu32(before_last, w[at]);
            before_last = abcd;
            switch (step / 5) {
                case 0: abcd = _mm_sha1rnds4_epu32(abcd, words, 0); break;
                case 1: abcd = _mm_sha1rnds4_epu32(abcd, words, 1); break;
                case 2: abcd = _mm_sha1rnds4_epu32(abcd, words, 2); break;
                default: abcd = _mm_sha1rnds4_epu32(abcd, words, 3); break;
            }
        }
        e = _mm_sha1nexte_epu32(before_last, e_before);
        abcd = _mm_add_epi32(abcd, abcd_before);
    }
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state), _mm_shuffle_epi32(abcd, 0x1b));
    state[4] = static_cast<uint32_t>(_mm_extract_epi32(e, 3));
}

bool has_fast_blocks() {
    static const bool has = [] {
        unsigned a = 0, b = 0, c = 0, d = 0;
        if (__get_cpuid(1, &a, &b, &c, &d) == 0) return false;
        const bool sse = (c & (1u << 9)) != 0 && (c & (1u << 19)) != 0;  // SSSE3, SSE4.1
        if (__get_cpuid_count(7, 0, &a, &b, &c, &d) == 0) return false;
        return sse && (b & (1u << 29)) != 0;  // SHA
    }();
    return has;
}

#else

void process_blocks_fast(uint32_t*, const uint8_t*, std::size_t) {}
constexpr bool has_fast_blocks() { return false; }

#endif

}  // namespace

Sha1::Sha1() { reset(); }

void Sha1::reset() {
    state_[0] = 0x67452301u;
    state_[1] = 0xefcdab89u;
    state_[2] = 0x98badcfeu;
    state_[3] = 0x10325476u;
    state_[4] = 0xc3d2e1f0u;
    bit_count_ = 0;
    buffer_used_ = 0;
    std::memset(buffer_, 0, sizeof(buffer_));
}

void Sha1::process_blocks(const uint8_t* data, std::size_t blocks) {
    if (has_fast_blocks()) {
        process_blocks_fast(state_, data, blocks);
        return;
    }
    for (; blocks > 0; --blocks, data += 64) process_block(data);
}

void Sha1::process_block(const uint8_t* block) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4 + 0]) << 24) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
               (static_cast<uint32_t>(block[i * 4 + 3]));
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5a827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdcu;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6u;
        }
        const uint32_t temp = rotl(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl(b, 30);
        b = a;
        a = temp;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
}

void Sha1::update(const void* data, std::size_t length) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    bit_count_ += static_cast<uint64_t>(length) * 8u;

    while (length > 0) {
        // Whole blocks straight from where they are.
        if (buffer_used_ == 0 && length >= sizeof(buffer_)) {
            const std::size_t blocks = length / sizeof(buffer_);
            process_blocks(bytes, blocks);
            bytes += blocks * sizeof(buffer_);
            length -= blocks * sizeof(buffer_);
            continue;
        }
        const std::size_t take = std::min(length, sizeof(buffer_) - buffer_used_);
        std::memcpy(buffer_ + buffer_used_, bytes, take);
        buffer_used_ += take;
        bytes += take;
        length -= take;
        if (buffer_used_ == sizeof(buffer_)) {
            process_blocks(buffer_, 1);
            buffer_used_ = 0;
        }
    }
}

std::string Sha1::finalize() {
    const uint64_t total_bits = bit_count_;

    // Append 0x80, pad with zeroes until 56 bytes into a block, then the
    // 64-bit big-endian message length.
    buffer_[buffer_used_++] = 0x80;
    if (buffer_used_ > 56) {
        std::memset(buffer_ + buffer_used_, 0, sizeof(buffer_) - buffer_used_);
        process_blocks(buffer_, 1);
        buffer_used_ = 0;
    }
    std::memset(buffer_ + buffer_used_, 0, 56 - buffer_used_);
    for (int i = 0; i < 8; ++i) {
        buffer_[56 + i] = static_cast<uint8_t>((total_bits >> (56 - i * 8)) & 0xffu);
    }
    process_blocks(buffer_, 1);

    char hex[41];
    for (int i = 0; i < 5; ++i) {
        std::snprintf(hex + i * 8, 9, "%08x", state_[i]);
    }
    std::string digest(hex, 40);

    reset();
    return digest;
}

std::string Sha1::hash_bytes(const void* data, std::size_t length) {
    Sha1 hasher;
    hasher.update(data, length);
    return hasher.finalize();
}

std::string Sha1::hash_file(const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return std::string();
    }
    Sha1 hasher;
    std::vector<uint8_t> chunk(1024 * 1024);
    while (true) {
        const std::size_t read = std::fread(chunk.data(), 1, chunk.size(), file);
        if (read > 0) {
            hasher.update(chunk.data(), read);
        }
        if (read < chunk.size()) {
            break;
        }
    }
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed) {
        return std::string();
    }
    return hasher.finalize();
}

}  // namespace ds
