#include <fincore/detail/digest.hpp>

#include <algorithm>
#include <array>
#include <cstring>

#if defined(__ARM_FEATURE_SHA2)
#include <arm_neon.h>
#endif

namespace fincore::detail {
namespace {

constexpr std::array<std::uint32_t, 64> constants{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU,
    0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U, 0xd807aa98U, 0x12835b01U,
    0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U,
    0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U,
    0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U,
    0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U,
    0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U, 0x1e376c08U,
    0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU,
    0x682e6ff3U, 0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

#if !defined(__ARM_FEATURE_SHA2)
std::uint32_t rotate_right(const std::uint32_t value, const int bits) {
    return (value >> bits) | (value << (32 - bits));
}
#endif

}  // namespace

sha256_hasher::sha256_hasher()
    : state_{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
             0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U} {}

void sha256_hasher::process_block(const std::uint8_t* block) {
#if defined(__ARM_FEATURE_SHA2)
    uint32x4_t state0 = vld1q_u32(state_.data());
    uint32x4_t state1 = vld1q_u32(state_.data() + 4U);
    const uint32x4_t abcd_orig = state0;
    const uint32x4_t efgh_orig = state1;

    uint32x4_t msg0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 0U)));
    uint32x4_t msg1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 16U)));
    uint32x4_t msg2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 32U)));
    uint32x4_t msg3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 48U)));

    uint32x4_t wk;
    uint32x4_t tmp;

    wk = vaddq_u32(msg0, vld1q_u32(constants.data() + 0U));
    msg0 = vsha256su1q_u32(vsha256su0q_u32(msg0, msg1), msg2, msg3);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg1, vld1q_u32(constants.data() + 4U));
    msg1 = vsha256su1q_u32(vsha256su0q_u32(msg1, msg2), msg3, msg0);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg2, vld1q_u32(constants.data() + 8U));
    msg2 = vsha256su1q_u32(vsha256su0q_u32(msg2, msg3), msg0, msg1);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg3, vld1q_u32(constants.data() + 12U));
    msg3 = vsha256su1q_u32(vsha256su0q_u32(msg3, msg0), msg1, msg2);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg0, vld1q_u32(constants.data() + 16U));
    msg0 = vsha256su1q_u32(vsha256su0q_u32(msg0, msg1), msg2, msg3);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg1, vld1q_u32(constants.data() + 20U));
    msg1 = vsha256su1q_u32(vsha256su0q_u32(msg1, msg2), msg3, msg0);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg2, vld1q_u32(constants.data() + 24U));
    msg2 = vsha256su1q_u32(vsha256su0q_u32(msg2, msg3), msg0, msg1);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg3, vld1q_u32(constants.data() + 28U));
    msg3 = vsha256su1q_u32(vsha256su0q_u32(msg3, msg0), msg1, msg2);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg0, vld1q_u32(constants.data() + 32U));
    msg0 = vsha256su1q_u32(vsha256su0q_u32(msg0, msg1), msg2, msg3);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg1, vld1q_u32(constants.data() + 36U));
    msg1 = vsha256su1q_u32(vsha256su0q_u32(msg1, msg2), msg3, msg0);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg2, vld1q_u32(constants.data() + 40U));
    msg2 = vsha256su1q_u32(vsha256su0q_u32(msg2, msg3), msg0, msg1);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg3, vld1q_u32(constants.data() + 44U));
    msg3 = vsha256su1q_u32(vsha256su0q_u32(msg3, msg0), msg1, msg2);
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg0, vld1q_u32(constants.data() + 48U));
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg1, vld1q_u32(constants.data() + 52U));
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg2, vld1q_u32(constants.data() + 56U));
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    wk = vaddq_u32(msg3, vld1q_u32(constants.data() + 60U));
    tmp = state0;
    state0 = vsha256hq_u32(state0, state1, wk);
    state1 = vsha256h2q_u32(state1, tmp, wk);

    vst1q_u32(state_.data(), vaddq_u32(state0, abcd_orig));
    vst1q_u32(state_.data() + 4U, vaddq_u32(state1, efgh_orig));
#else
    std::array<std::uint32_t, 64> schedule{};
    for (std::size_t word = 0; word < 16U; ++word) {
        schedule[word] =
            (static_cast<std::uint32_t>(block[word * 4U]) << 24) |
            (static_cast<std::uint32_t>(block[word * 4U + 1U]) << 16) |
            (static_cast<std::uint32_t>(block[word * 4U + 2U]) << 8) |
            static_cast<std::uint32_t>(block[word * 4U + 3U]);
    }
    for (std::size_t word = 16U; word < 64U; ++word) {
        const std::uint32_t s0 = rotate_right(schedule[word - 15U], 7) ^
                                 rotate_right(schedule[word - 15U], 18) ^
                                 (schedule[word - 15U] >> 3);
        const std::uint32_t s1 = rotate_right(schedule[word - 2U], 17) ^
                                 rotate_right(schedule[word - 2U], 19) ^
                                 (schedule[word - 2U] >> 10);
        schedule[word] = schedule[word - 16U] + s0 +
                         schedule[word - 7U] + s1;
    }
    auto [a, b, c, d, e, f, g, h] = state_;
    for (std::size_t word = 0; word < 64U; ++word) {
        const std::uint32_t s1 = rotate_right(e, 6) ^
                                 rotate_right(e, 11) ^
                                 rotate_right(e, 25);
        const std::uint32_t choice = (e & f) ^ (~e & g);
        const std::uint32_t temp1 =
            h + s1 + choice + constants[word] + schedule[word];
        const std::uint32_t s0 = rotate_right(a, 2) ^
                                 rotate_right(a, 13) ^
                                 rotate_right(a, 22);
        const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = s0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
#endif
}

void sha256_hasher::update(const std::span<const std::uint8_t> data) {
    total_bytes_ += data.size();
    std::size_t offset = 0U;
    if (buffer_size_ > 0U && !data.empty()) {
        const std::size_t take =
            std::min(buffer_.size() - buffer_size_, data.size());
        std::memcpy(buffer_.data() + buffer_size_, data.data(), take);
        buffer_size_ += take;
        offset += take;
        if (buffer_size_ == buffer_.size()) {
            process_block(buffer_.data());
            buffer_size_ = 0U;
        }
    }
    while (data.size() - offset >= buffer_.size()) {
        process_block(data.data() + offset);
        offset += buffer_.size();
    }
    if (offset < data.size()) {
        buffer_size_ = data.size() - offset;
        std::memcpy(buffer_.data(), data.data() + offset, buffer_size_);
    }
}

std::string sha256_hasher::finish_hex() const {
    const std::uint64_t bit_length = total_bytes_ * 8U;
    std::array<std::uint8_t, 128> padding{};
    padding[0] = 0x80U;
    const std::size_t padding_size =
        buffer_size_ < 56U ? 56U - buffer_size_ + 8U
                           : 120U - buffer_size_ + 8U;
    for (int index = 0; index < 8; ++index) {
        padding[padding_size - 8U + static_cast<std::size_t>(index)] =
            static_cast<std::uint8_t>(
                (bit_length >> (56 - 8 * index)) & 0xffU);
    }
    sha256_hasher copy = *this;
    copy.update(std::span<const std::uint8_t>(padding.data(), padding_size));

    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64U);
    for (const std::uint32_t word : copy.state_) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            result.push_back(hex[(word >> shift) & 0xfU]);
        }
    }
    return result;
}

std::string sha256_hex(const std::span<const std::uint8_t> payload) {
    sha256_hasher hasher;
    hasher.update(payload);
    return hasher.finish_hex();
}

}  // namespace fincore::detail
