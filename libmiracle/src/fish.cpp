// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/fish.h"

#include <algorithm>
#include <cstring>

namespace miracle::fish {
namespace {

#include "blowfish_tables.inc"

constexpr std::string_view kEcbAlphabet =
    "./0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
constexpr std::string_view kStdAlphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::uint32_t load32(const std::uint8_t* p) noexcept {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
           (std::uint32_t(p[2]) << 8) | std::uint32_t(p[3]);
}

void store32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = std::uint8_t(v >> 24);
    p[1] = std::uint8_t(v >> 16);
    p[2] = std::uint8_t(v >> 8);
    p[3] = std::uint8_t(v);
}

int indexIn(std::string_view alphabet, char c) noexcept {
    const std::size_t at = alphabet.find(c);
    return at == std::string_view::npos ? -1 : static_cast<int>(at);
}

bool startsWithNoCase(std::string_view text, std::string_view prefix) noexcept {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; };
        if (lower(text[i]) != lower(prefix[i])) {
            return false;
        }
    }
    return true;
}

/// Cuts decrypted text at the first NUL (the zero padding), CR or LF.
std::string untilTerminator(const std::vector<std::uint8_t>& bytes, std::size_t from) {
    std::string out;
    for (std::size_t i = from; i < bytes.size(); ++i) {
        const char c = static_cast<char>(bytes[i]);
        if (c == '\0' || c == '\r' || c == '\n') {
            break;
        }
        out.push_back(c);
    }
    return out;
}

// --- a small unsigned big integer, for DH1080 -------------------------------
//
// Little-endian 32-bit limbs. Only what a modular exponentiation over one odd
// modulus needs: Montgomery multiplication, so no long division is written.

using Limbs = std::vector<std::uint32_t>;

Limbs fromBytes(const std::vector<std::uint8_t>& bytes) {
    Limbs out((bytes.size() + 3) / 4, 0);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const std::size_t bit = (bytes.size() - 1 - i) * 8;
        out[bit / 32] |= std::uint32_t(bytes[i]) << (bit % 32);
    }
    return out;
}

void trim(Limbs& a) {
    while (!a.empty() && a.back() == 0) {
        a.pop_back();
    }
}

/// Big-endian bytes with no leading zeros, as OpenSSL's BN_bn2bin writes them.
std::vector<std::uint8_t> toBytes(Limbs a) {
    trim(a);
    std::vector<std::uint8_t> out;
    for (std::size_t i = a.size(); i-- > 0;) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            const auto byte = std::uint8_t(a[i] >> shift);
            if (out.empty() && byte == 0) {
                continue;
            }
            out.push_back(byte);
        }
    }
    return out;
}

int compare(const Limbs& a, const Limbs& b) {
    const std::size_t n = std::max(a.size(), b.size());
    for (std::size_t i = n; i-- > 0;) {
        const std::uint32_t x = i < a.size() ? a[i] : 0;
        const std::uint32_t y = i < b.size() ? b[i] : 0;
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

/// a -= b, where a >= b and both are n limbs.
void subtractInPlace(Limbs& a, const Limbs& b) {
    std::uint64_t borrow = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const std::uint64_t y = (i < b.size() ? b[i] : 0) + borrow;
        borrow = std::uint64_t(a[i]) < y ? 1 : 0;
        a[i] = std::uint32_t(std::uint64_t(a[i]) - y);
    }
}

class Montgomery {
public:
    explicit Montgomery(Limbs modulus) : m_(std::move(modulus)), n_(m_.size()) {
        // m' = -m^-1 mod 2^32, by Newton's iteration on the lowest limb.
        std::uint32_t inv = 1;
        for (int i = 0; i < 5; ++i) {
            inv *= 2 - m_[0] * inv;
        }
        mPrime_ = ~inv + 1;

        // R^2 mod m, where R = 2^(32n): start at 1 and double 64n times.
        r2_.assign(n_, 0);
        r2_[0] = 1;
        for (std::size_t i = 0; i < 64 * n_; ++i) {
            std::uint32_t carry = 0;
            for (std::size_t j = 0; j < n_; ++j) {
                const std::uint32_t next = r2_[j] >> 31;
                r2_[j] = (r2_[j] << 1) | carry;
                carry = next;
            }
            if (carry != 0 || compare(r2_, m_) >= 0) {
                subtractInPlace(r2_, m_);
            }
        }
    }

    /// a * b * R^-1 mod m, for a, b < m (n limbs each).
    [[nodiscard]] Limbs multiply(const Limbs& a, const Limbs& b) const {
        std::vector<std::uint32_t> t(n_ + 2, 0);
        for (std::size_t i = 0; i < n_; ++i) {
            std::uint64_t carry = 0;
            for (std::size_t j = 0; j < n_; ++j) {
                const std::uint64_t sum = std::uint64_t(t[j]) + std::uint64_t(a[j]) * b[i] + carry;
                t[j] = std::uint32_t(sum);
                carry = sum >> 32;
            }
            std::uint64_t sum = std::uint64_t(t[n_]) + carry;
            t[n_] = std::uint32_t(sum);
            t[n_ + 1] = std::uint32_t(sum >> 32);

            const std::uint32_t mm = t[0] * mPrime_;
            carry = (std::uint64_t(t[0]) + std::uint64_t(mm) * m_[0]) >> 32;
            for (std::size_t j = 1; j < n_; ++j) {
                const std::uint64_t s = std::uint64_t(t[j]) + std::uint64_t(mm) * m_[j] + carry;
                t[j - 1] = std::uint32_t(s);
                carry = s >> 32;
            }
            sum = std::uint64_t(t[n_]) + carry;
            t[n_ - 1] = std::uint32_t(sum);
            t[n_] = t[n_ + 1] + std::uint32_t(sum >> 32);
        }
        Limbs result(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(n_));
        if (t[n_] != 0 || compare(result, m_) >= 0) {
            subtractInPlace(result, m_);
        }
        return result;
    }

    /// base^exponent mod m, for base < m.
    [[nodiscard]] Limbs power(Limbs base, const Limbs& exponent) const {
        base.resize(n_, 0);
        const Limbs baseM = multiply(base, r2_);
        Limbs one(n_, 0);
        one[0] = 1;
        Limbs acc = multiply(one, r2_);  // 1 in Montgomery form
        Limbs exp = exponent;
        trim(exp);
        for (std::size_t i = exp.size(); i-- > 0;) {
            for (int bit = 31; bit >= 0; --bit) {
                acc = multiply(acc, acc);
                if ((exp[i] >> bit) & 1U) {
                    acc = multiply(acc, baseM);
                }
            }
        }
        return multiply(acc, one);
    }

    [[nodiscard]] const Limbs& modulus() const noexcept { return m_; }

private:
    Limbs m_;
    std::size_t n_;
    std::uint32_t mPrime_ = 0;
    Limbs r2_;
};

/// The DH1080 prime: 1080 bits, and safe — (p-1)/2 is prime as well.
const Montgomery& dhGroup() {
    static const Montgomery group = [] {
        constexpr std::string_view hex =
            "FBE1022E23D213E8ACFA9AE8B9DFADA3EA6B7AC7A7B7E95AB5EB2DF858921FEADE95E6AC7BE7DE6A"
            "DBAB8A783E7AF7A7FA6A2B7BEB1E72EAE2B72F9FA2BFB2A2EFBEFAC868BADB3E828FA8BADFADA3E4"
            "CC1BE7E8AFE85E9698A783EB68FA07A77AB6AD7BEB618ACF9CA2897EB28A6189EFA07AB99A8A7FA9"
            "AE299EFA7BA66DEAFEFBEFBF0B7D8B";
        std::vector<std::uint8_t> bytes;
        for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
            const auto nibble = [](char c) {
                return std::uint8_t(c <= '9' ? c - '0' : c - 'A' + 10);
            };
            bytes.push_back(std::uint8_t(nibble(hex[i]) << 4 | nibble(hex[i + 1])));
        }
        return Montgomery(fromBytes(bytes));
    }();
    return group;
}

}  // namespace

// --- keys -----------------------------------------------------------------

std::string Key::typed() const {
    return (cbc ? "cbc:" : "ecb:") + secret;
}

std::optional<Key> parseKey(std::string_view typed) {
    Key key;
    if (startsWithNoCase(typed, "cbc:")) {
        typed.remove_prefix(4);
    } else if (startsWithNoCase(typed, "ecb:")) {
        key.cbc = false;
        typed.remove_prefix(4);
    }
    if (typed.empty()) {
        return std::nullopt;
    }
    key.secret = std::string(typed);
    return key;
}

// --- Blowfish -------------------------------------------------------------

Blowfish::Blowfish(std::string_view key) {
    std::copy(std::begin(kInitP), std::end(kInitP), p_.begin());
    std::copy(std::begin(kInitS0), std::end(kInitS0), s_[0].begin());
    std::copy(std::begin(kInitS1), std::end(kInitS1), s_[1].begin());
    std::copy(std::begin(kInitS2), std::end(kInitS2), s_[2].begin());
    std::copy(std::begin(kInitS3), std::end(kInitS3), s_[3].begin());

    if (key.size() > 72) {
        key = key.substr(0, 72);
    }
    if (!key.empty()) {
        std::size_t at = 0;
        for (std::uint32_t& sub : p_) {
            std::uint32_t data = 0;
            for (int k = 0; k < 4; ++k) {
                data = (data << 8) | static_cast<std::uint8_t>(key[at]);
                at = (at + 1) % key.size();
            }
            sub ^= data;
        }
    }

    std::uint32_t left = 0;
    std::uint32_t right = 0;
    for (std::size_t i = 0; i < p_.size(); i += 2) {
        encrypt(left, right);
        p_[i] = left;
        p_[i + 1] = right;
    }
    for (auto& box : s_) {
        for (std::size_t i = 0; i < box.size(); i += 2) {
            encrypt(left, right);
            box[i] = left;
            box[i + 1] = right;
        }
    }
}

std::uint32_t Blowfish::f(std::uint32_t x) const noexcept {
    return ((s_[0][x >> 24] + s_[1][(x >> 16) & 0xFF]) ^ s_[2][(x >> 8) & 0xFF]) +
           s_[3][x & 0xFF];
}

void Blowfish::encrypt(std::uint32_t& left, std::uint32_t& right) const noexcept {
    for (int i = 0; i < 16; ++i) {
        left ^= p_[static_cast<std::size_t>(i)];
        right ^= f(left);
        std::swap(left, right);
    }
    std::swap(left, right);
    right ^= p_[16];
    left ^= p_[17];
}

void Blowfish::decrypt(std::uint32_t& left, std::uint32_t& right) const noexcept {
    for (int i = 17; i > 1; --i) {
        left ^= p_[static_cast<std::size_t>(i)];
        right ^= f(left);
        std::swap(left, right);
    }
    std::swap(left, right);
    right ^= p_[1];
    left ^= p_[0];
}

void Blowfish::encryptBlock(std::uint8_t block[8]) const noexcept {
    std::uint32_t left = load32(block);
    std::uint32_t right = load32(block + 4);
    encrypt(left, right);
    store32(block, left);
    store32(block + 4, right);
}

void Blowfish::decryptBlock(std::uint8_t block[8]) const noexcept {
    std::uint32_t left = load32(block);
    std::uint32_t right = load32(block + 4);
    decrypt(left, right);
    store32(block, left);
    store32(block + 4, right);
}

// --- encodings ------------------------------------------------------------

std::string ecbEncode(const std::vector<std::uint8_t>& bytes) {
    std::string out;
    for (std::size_t at = 0; at + 8 <= bytes.size(); at += 8) {
        // The right half first, then the left, each low six bits first.
        for (const std::size_t half : {at + 4, at}) {
            std::uint32_t v = load32(&bytes[half]);
            for (int i = 0; i < 6; ++i) {
                out.push_back(kEcbAlphabet[v & 0x3F]);
                v >>= 6;
            }
        }
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> ecbDecode(std::string_view text) {
    // A line cut short mid-block loses only that block, as FiSH does.
    text = text.substr(0, text.size() / 12 * 12);
    std::vector<std::uint8_t> out;
    for (std::size_t at = 0; at < text.size(); at += 12) {
        std::uint8_t block[8];
        for (int half = 0; half < 2; ++half) {
            std::uint32_t v = 0;
            for (int i = 0; i < 6; ++i) {
                const int index = indexIn(kEcbAlphabet, text[at + std::size_t(half * 6 + i)]);
                if (index < 0) {
                    return std::nullopt;
                }
                v |= std::uint32_t(index) << (i * 6);
            }
            store32(block + (half == 0 ? 4 : 0), v);
        }
        out.insert(out.end(), block, block + 8);
    }
    return out;
}

std::string base64Encode(const std::vector<std::uint8_t>& bytes) {
    std::string out;
    std::size_t i = 0;
    for (; i + 3 <= bytes.size(); i += 3) {
        const std::uint32_t v = (std::uint32_t(bytes[i]) << 16) | (std::uint32_t(bytes[i + 1]) << 8) |
                                bytes[i + 2];
        for (int shift = 18; shift >= 0; shift -= 6) {
            out.push_back(kStdAlphabet[(v >> shift) & 0x3F]);
        }
    }
    const std::size_t left = bytes.size() - i;
    if (left > 0) {
        std::uint32_t v = std::uint32_t(bytes[i]) << 16;
        if (left == 2) {
            v |= std::uint32_t(bytes[i + 1]) << 8;
        }
        out.push_back(kStdAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kStdAlphabet[(v >> 12) & 0x3F]);
        out.push_back(left == 2 ? kStdAlphabet[(v >> 6) & 0x3F] : '=');
        out.push_back('=');
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> base64Decode(std::string_view text) {
    while (!text.empty() && text.back() == '=') {
        text.remove_suffix(1);
    }
    std::vector<std::uint8_t> out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (const char c : text) {
        const int index = indexIn(kStdAlphabet, c);
        if (index < 0) {
            return std::nullopt;
        }
        acc = (acc << 6) | std::uint32_t(index);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(std::uint8_t(acc >> bits));
        }
    }
    return out;
}

std::string dhEncode(const std::vector<std::uint8_t>& bytes) {
    std::string out = base64Encode(bytes);
    while (!out.empty() && out.back() == '=') {
        out.pop_back();
    }
    if ((bytes.size() * 8) % 6 == 0) {
        out.push_back('A');
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> dhDecode(std::string_view text) {
    // The marker 'A' is the one character too many: 4k+1 is no length base64
    // can have.
    if (text.size() % 4 == 1 && !text.empty() && text.back() == 'A') {
        text.remove_suffix(1);
    }
    if (text.size() < 2) {
        return std::nullopt;
    }
    return base64Decode(text);
}

// --- SHA-256 --------------------------------------------------------------

std::array<std::uint8_t, 32> sha256(std::string_view data) {
    static constexpr std::uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
    std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto rotr = [](std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };

    std::vector<std::uint8_t> msg(data.begin(), data.end());
    const std::uint64_t bitLength = std::uint64_t(msg.size()) * 8;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) {
        msg.push_back(0);
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        msg.push_back(std::uint8_t(bitLength >> shift));
    }

    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = load32(&msg[chunk + std::size_t(i) * 4]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6],
                      hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t t1 = hh + s1 + ch + k[i] + w[i];
            const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = s0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::array<std::uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        store32(&out[std::size_t(i) * 4], h[i]);
    }
    return out;
}

// --- messages -------------------------------------------------------------

std::string encrypt(const Key& key, std::string_view plain,
                    const std::array<std::uint8_t, 8>& iv) {
    const Blowfish cipher(key.secret);
    std::vector<std::uint8_t> data(plain.begin(), plain.end());
    data.resize((data.size() + 7) / 8 * 8, 0);  // zero padding, as FiSH does
    if (data.empty()) {
        data.resize(8, 0);
    }

    if (!key.cbc) {
        for (std::size_t at = 0; at < data.size(); at += 8) {
            cipher.encryptBlock(&data[at]);
        }
        return "+OK " + ecbEncode(data);
    }

    std::vector<std::uint8_t> out(iv.begin(), iv.end());
    std::array<std::uint8_t, 8> previous = iv;
    for (std::size_t at = 0; at < data.size(); at += 8) {
        std::uint8_t block[8];
        for (int i = 0; i < 8; ++i) {
            block[i] = data[at + std::size_t(i)] ^ previous[std::size_t(i)];
        }
        cipher.encryptBlock(block);
        std::copy(block, block + 8, previous.begin());
        out.insert(out.end(), block, block + 8);
    }
    return "+OK *" + base64Encode(out);
}

bool isEncrypted(std::string_view text) noexcept {
    return text.substr(0, 4) == "+OK " || text.substr(0, 5) == "mcps ";
}

std::optional<std::string> decrypt(std::string_view secret, std::string_view wire) {
    if (wire.substr(0, 4) == "+OK ") {
        wire.remove_prefix(4);
    } else if (wire.substr(0, 5) == "mcps ") {
        wire.remove_prefix(5);
    } else {
        return std::nullopt;
    }
    if (secret.empty()) {
        return std::nullopt;
    }
    const Blowfish cipher(secret);

    if (!wire.empty() && wire.front() == '*') {
        auto bytes = base64Decode(wire.substr(1));
        if (!bytes) {
            return std::nullopt;
        }
        bytes->resize(bytes->size() / 8 * 8);
        if (bytes->size() < 16) {
            return std::nullopt;
        }
        std::vector<std::uint8_t>& data = *bytes;
        std::uint8_t previous[8];
        std::memcpy(previous, data.data(), 8);
        for (std::size_t at = 8; at < data.size(); at += 8) {
            std::uint8_t saved[8];
            std::memcpy(saved, &data[at], 8);
            cipher.decryptBlock(&data[at]);
            for (int i = 0; i < 8; ++i) {
                data[at + std::size_t(i)] ^= previous[i];
            }
            std::memcpy(previous, saved, 8);
        }
        std::string text = untilTerminator(data, 8);
        if (text.empty()) {
            return std::nullopt;
        }
        return text;
    }

    auto bytes = ecbDecode(wire);
    if (!bytes || bytes->empty()) {
        return std::nullopt;
    }
    for (std::size_t at = 0; at < bytes->size(); at += 8) {
        cipher.decryptBlock(&(*bytes)[at]);
    }
    std::string text = untilTerminator(*bytes, 0);
    if (text.empty()) {
        return std::nullopt;
    }
    return text;
}

std::vector<std::string> split(std::string_view plain, std::size_t maxBytes) {
    std::vector<std::string> pieces;
    if (maxBytes < 8) {
        maxBytes = 8;
    }
    while (plain.size() > maxBytes) {
        std::size_t cut = maxBytes;
        // Never inside a UTF-8 sequence: back up past continuation bytes.
        while (cut > 0 && (static_cast<std::uint8_t>(plain[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        if (cut == 0) {
            cut = maxBytes;
        }
        const std::size_t space = plain.substr(0, cut + 1).rfind(' ');
        if (space != std::string_view::npos && space > maxBytes / 2) {
            pieces.emplace_back(plain.substr(0, space));
            plain.remove_prefix(space + 1);
        } else {
            pieces.emplace_back(plain.substr(0, cut));
            plain.remove_prefix(cut);
        }
    }
    if (!plain.empty() || pieces.empty()) {
        pieces.emplace_back(plain);
    }
    return pieces;
}

// --- DH1080 ---------------------------------------------------------------

Dh1080::Dh1080(const std::vector<std::uint8_t>& random) {
    const Montgomery& group = dhGroup();
    private_ = fromBytes(random);
    trim(private_);
    // An exponent of 0 or 1 would hand the peer our secret; a random 1080-bit
    // number is neither, but a broken source should not be able to make it so.
    if (private_.empty()) {
        private_.push_back(0);
    }
    private_[0] |= 2;

    Limbs generator{2};
    public_ = dhEncode(toBytes(group.power(generator, private_)));
}

std::optional<std::string> Dh1080::sharedKey(std::string_view theirs) const {
    const Montgomery& group = dhGroup();
    const auto bytes = dhDecode(theirs);
    if (!bytes || bytes->empty()) {
        return std::nullopt;
    }
    Limbs y = fromBytes(*bytes);
    trim(y);
    const Limbs& p = group.modulus();

    // 1 < y < p-1, which rules out the keys that would force the secret to a
    // value anyone could guess (1 or p-1). No subgroup check: the generator
    // 2 is not itself in the subgroup of order (p-1)/2, so half of all honest
    // public keys lie outside it. FiSH-irssi checks the same range and no more.
    Limbs pMinusOne = p;
    pMinusOne[0] -= 1;  // p is odd, so no borrow
    const Limbs one{1};
    if (compare(y, one) <= 0 || compare(y, pMinusOne) >= 0) {
        return std::nullopt;
    }

    const std::vector<std::uint8_t> secret = toBytes(group.power(y, private_));
    const auto digest =
        sha256(std::string_view(reinterpret_cast<const char*>(secret.data()), secret.size()));
    return dhEncode(std::vector<std::uint8_t>(digest.begin(), digest.end()));
}

std::optional<KeyExchangeMessage> parseKeyExchange(std::string_view text) {
    KeyExchangeMessage message;
    const auto take = [&](std::string_view command) {
        if (text.substr(0, command.size()) == command) {
            text.remove_prefix(command.size());
            return true;
        }
        return false;
    };
    if (take("DH1080_INIT_cbc ")) {
        message.cbc = true;
    } else if (take("DH1080_INIT ")) {
    } else if (take("DH1080_FINISH_cbc ")) {
        message.init = false;
        message.cbc = true;
    } else if (take("DH1080_FINISH ")) {
        message.init = false;
    } else {
        return std::nullopt;
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    if (text.size() > 4 && text.substr(text.size() - 4) == " CBC") {
        message.cbc = true;
        text.remove_suffix(4);
    }
    if (text.empty() || text.find(' ') != std::string_view::npos) {
        return std::nullopt;
    }
    message.publicKey = std::string(text);
    return message;
}

std::string formatKeyExchange(const KeyExchangeMessage& message) {
    return std::string(message.init ? "DH1080_INIT " : "DH1080_FINISH ") + message.publicKey +
           (message.cbc ? " CBC" : "");
}

}  // namespace miracle::fish
