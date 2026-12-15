// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// FiSH: Blowfish-encrypted channels and queries, as spoken by FiSH-irssi,
// mIRC's fish10, HexChat and WeeChat's fish.py.
//
// A line on the wire is "+OK " and the ciphertext ("mcps " is accepted too,
// from Mircryption). Two modes exist:
//
//   ECB  "+OK " + FiSH's own base64 of each 8-byte block. The original, and
//        weak: the same text under the same key is always the same line.
//   CBC  "+OK *" + standard base64 of an 8-byte random block followed by the
//        chained ciphertext. FiSH-irssi and fish10 write the random block as
//        the encryption of random bytes under a zero IV; decrypting it yields
//        noise that both sides throw away, so it is in effect a random IV.
//
// Keys are the raw bytes of the text the user typed. A typed key may carry
// "cbc:" or "ecb:" in front to say which mode; without one this client picks
// CBC, the safer of the two.
//
// DH1080 is FiSH's key exchange: Diffie-Hellman over a fixed 1080-bit safe
// prime with generator 2, the shared secret hashed with SHA-256 and written in
// base64 to make the Blowfish key. It authenticates nobody — it keeps a key
// off the wire, not a man in the middle out of the conversation.
//
// Nothing here touches a socket or a random device: randomness comes in as an
// argument, which is what keeps every function testable against fixed values.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace miracle::fish {

/// A key and the mode it is used in.
struct Key {
    std::string secret;
    bool cbc = true;

    /// The key as a user would type it back: "cbc:secret" or "ecb:secret".
    [[nodiscard]] std::string typed() const;
};

/// Reads a key as typed. "cbc:" and "ecb:" in front choose the mode (any case);
/// without either, CBC. Returns nothing for an empty secret.
[[nodiscard]] std::optional<Key> parseKey(std::string_view typed);

/// Blowfish itself: one 8-byte block at a time, big-endian halves, the key
/// schedule as Schneier wrote it (key bytes cycled over the 18 subkeys, so a
/// key of up to 72 bytes is used whole, as OpenSSL does).
class Blowfish {
public:
    explicit Blowfish(std::string_view key);

    void encryptBlock(std::uint8_t block[8]) const noexcept;
    void decryptBlock(std::uint8_t block[8]) const noexcept;

private:
    [[nodiscard]] std::uint32_t f(std::uint32_t x) const noexcept;
    void encrypt(std::uint32_t& left, std::uint32_t& right) const noexcept;
    void decrypt(std::uint32_t& left, std::uint32_t& right) const noexcept;

    std::array<std::uint32_t, 18> p_{};
    std::array<std::array<std::uint32_t, 256>, 4> s_{};
};

/// Encrypts one line of text into its wire form, "+OK ..." or "+OK *...".
/// `iv` is used only in CBC mode and should be fresh random bytes every time.
[[nodiscard]] std::string encrypt(const Key& key, std::string_view plain,
                                  const std::array<std::uint8_t, 8>& iv);

/// True if the text looks like FiSH ciphertext: "+OK " or "mcps " in front.
[[nodiscard]] bool isEncrypted(std::string_view text) noexcept;

/// Decrypts a wire line. The mode is read from the line itself — a '*' after
/// the marker is CBC — rather than from the key, so a key stored as one mode
/// still reads a peer who writes the other. Returns nothing when the text is
/// not FiSH, is malformed, or the key turns it into nothing. The result stops
/// at the first NUL, CR or LF, so a decryption cannot smuggle in a line break.
[[nodiscard]] std::optional<std::string> decrypt(std::string_view secret,
                                                 std::string_view wire);

/// Splits plain text into pieces of at most `maxBytes` bytes, so that each
/// encrypts to a line a server will carry whole. Cuts at a space when there is
/// one in the second half of a piece, never inside a UTF-8 sequence.
[[nodiscard]] std::vector<std::string> split(std::string_view plain, std::size_t maxBytes);

/// The most plain text sent in one encrypted line: 224 bytes become 340
/// characters in ECB and 317 in CBC, which leaves room for the command, the
/// target and the sender's own prefix inside a server's 512.
inline constexpr std::size_t kMaxPlainBytes = 224;

// --- building blocks, public for the tests ---------------------------------

[[nodiscard]] std::array<std::uint8_t, 32> sha256(std::string_view data);

/// FiSH's ECB base64: its own alphabet, 12 characters per 8-byte block.
[[nodiscard]] std::string ecbEncode(const std::vector<std::uint8_t>& bytes);
[[nodiscard]] std::optional<std::vector<std::uint8_t>> ecbDecode(std::string_view text);

/// Standard base64 with '=' padding, and a decoder that does not insist on it.
[[nodiscard]] std::string base64Encode(const std::vector<std::uint8_t>& bytes);
[[nodiscard]] std::optional<std::vector<std::uint8_t>> base64Decode(std::string_view text);

/// DH1080's base64: standard alphabet, no padding, and one extra 'A' when the
/// bit count divides by six — FiSH's way of marking "nothing left over".
[[nodiscard]] std::string dhEncode(const std::vector<std::uint8_t>& bytes);
[[nodiscard]] std::optional<std::vector<std::uint8_t>> dhDecode(std::string_view text);

// --- DH1080 ---------------------------------------------------------------

/// One side of a DH1080 exchange.
class Dh1080 {
public:
    /// `random` is the private exponent; 135 bytes (1080 bits) of a good
    /// random source is what it should be given.
    explicit Dh1080(const std::vector<std::uint8_t>& random);

    /// Our public key, in DH1080 base64, ready for DH1080_INIT or _FINISH.
    [[nodiscard]] const std::string& publicKey() const noexcept { return public_; }

    /// The Blowfish key both sides arrive at, from the peer's public key.
    /// Nothing if that key is malformed or not strictly between 1 and p-1 —
    /// the check that stops a peer forcing the secret to a guessable value.
    [[nodiscard]] std::optional<std::string> sharedKey(std::string_view theirs) const;

private:
    std::vector<std::uint32_t> private_;
    std::string public_;
};

/// A DH1080 notice, taken apart. `init` is false for DH1080_FINISH.
struct KeyExchangeMessage {
    bool init = true;
    std::string publicKey;
    bool cbc = false;
};

/// Reads "DH1080_INIT <key> [CBC]" or "DH1080_FINISH <key> [CBC]". The
/// "_cbc" spelling of the command is accepted as CBC too.
[[nodiscard]] std::optional<KeyExchangeMessage> parseKeyExchange(std::string_view text);

[[nodiscard]] std::string formatKeyExchange(const KeyExchangeMessage& message);

}  // namespace miracle::fish
