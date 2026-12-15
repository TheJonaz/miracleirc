// SPDX-License-Identifier: GPL-3.0-or-later

// FiSH: Blowfish, its two wire formats and the DH1080 key exchange. The
// expected values come from outside this code — Schneier's published Blowfish
// vectors, the SHA-256 standard, and a separate Python reference built on the
// `cryptography` package's Blowfish — so a test passing means agreeing with
// other implementations, not with itself.

#include "miracle/fish.h"
#include "support.h"

#include <string>
#include <vector>

namespace fish = miracle::fish;

namespace {

std::string hex(const std::uint8_t* bytes, std::size_t size) {
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    for (std::size_t i = 0; i < size; ++i) {
        out.push_back(digits[bytes[i] >> 4]);
        out.push_back(digits[bytes[i] & 0xF]);
    }
    return out;
}

std::string blockHex(std::string_view key, std::array<std::uint8_t, 8> block) {
    fish::Blowfish(key).encryptBlock(block.data());
    return hex(block.data(), block.size());
}

constexpr std::array<std::uint8_t, 8> kIv{1, 2, 3, 4, 5, 6, 7, 8};

}  // namespace

TEST(blowfish_matches_schneiers_vectors) {
    CHECK_EQ(blockHex(std::string(8, '\0'), {0, 0, 0, 0, 0, 0, 0, 0}),
             std::string("4EF997456198DD78"));
    CHECK_EQ(blockHex(std::string(8, '\xFF'), {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}),
             std::string("51866FD5B85ECB8A"));
    CHECK_EQ(blockHex(std::string("\x30\0\0\0\0\0\0\0", 8), {0x10, 0, 0, 0, 0, 0, 0, 0x01}),
             std::string("7D856F9A613063F2"));
}

TEST(blowfish_decrypts_what_it_encrypts) {
    const fish::Blowfish cipher("a key");
    std::array<std::uint8_t, 8> block{'M', 'i', 'r', 'a', 'c', 'l', 'e', '!'};
    const auto original = block;
    cipher.encryptBlock(block.data());
    CHECK(block != original);
    cipher.decryptBlock(block.data());
    CHECK(block == original);
}

TEST(sha256_matches_the_standard) {
    const auto digest = fish::sha256("abc");
    CHECK_EQ(hex(digest.data(), digest.size()),
             std::string("BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"));
    const auto empty = fish::sha256("");
    CHECK_EQ(hex(empty.data(), empty.size()),
             std::string("E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855"));
}

TEST(fish_ecb_matches_the_reference) {
    const fish::Key key{"secret", false};
    CHECK_EQ(fish::encrypt(key, "Hello, FiSH world! åäö", kIv),
             std::string("+OK TQC2C/VmbgP.9tiIJ0ewvY61eAKYy1KOEI/./jaKL1jz0FZ/"));
    const fish::Key longKey{"0123456789abcdefghijklmnopqrstuvwxyzABCDEFG", false};
    CHECK_EQ(fish::encrypt(longKey, "hi", kIv), std::string("+OK wYNro1C2o3h1"));
}

TEST(fish_cbc_matches_the_reference) {
    const fish::Key key{"secret", true};
    CHECK_EQ(fish::encrypt(key, "Hello, FiSH world! åäö", kIv),
             std::string("+OK *AQIDBAUGBwgxIywIRUu7ElK/IjOHw65qev8Oc/rMwd1u01L6BY+ivw=="));
}

TEST(fish_decrypts_both_modes) {
    CHECK_EQ(fish::decrypt("secret", "+OK TQC2C/VmbgP.9tiIJ0ewvY61eAKYy1KOEI/./jaKL1jz0FZ/").value_or("?"),
             std::string("Hello, FiSH world! åäö"));
    CHECK_EQ(fish::decrypt("secret", "+OK *AQIDBAUGBwgxIywIRUu7ElK/IjOHw65qev8Oc/rMwd1u01L6BY+ivw==")
                 .value_or("?"),
             std::string("Hello, FiSH world! åäö"));
    CHECK_EQ(fish::decrypt("secret", "mcps TQC2C/VmbgP.9tiIJ0ewvY61eAKYy1KOEI/./jaKL1jz0FZ/").value_or("?"),
             std::string("Hello, FiSH world! åäö"));
}

TEST(fish_round_trips_with_a_random_iv) {
    const fish::Key key{"another key", true};
    const std::array<std::uint8_t, 8> iv{0xDE, 0xAD, 0xBE, 0xEF, 0, 1, 2, 3};
    const std::string text = "exactly sixteen!";
    CHECK_EQ(fish::decrypt(key.secret, fish::encrypt(key, text, iv)).value_or("?"), text);
}

TEST(fish_leaves_plain_and_malformed_text_alone) {
    CHECK(!fish::decrypt("secret", "hello there"));
    CHECK(!fish::decrypt("secret", "+OK not!valid#base64"));
    CHECK(!fish::decrypt("secret", "+OK *AQID"));  // shorter than two blocks
    CHECK(!fish::decrypt("", "+OK TQC2C/VmbgP."));
    CHECK(fish::isEncrypted("+OK abc"));
    CHECK(fish::isEncrypted("mcps abc"));
    CHECK(!fish::isEncrypted("+ok abc"));
}

TEST(fish_decryption_stops_at_a_line_break) {
    const fish::Key key{"k", false};
    const std::string wire = fish::encrypt(key, "first\r\nQUIT :gotcha", kIv);
    CHECK_EQ(fish::decrypt("k", wire).value_or("?"), std::string("first"));
}

TEST(fish_keys_read_their_mode) {
    CHECK(fish::parseKey("cbc:abc")->cbc);
    CHECK_EQ(fish::parseKey("cbc:abc")->secret, std::string("abc"));
    CHECK(!fish::parseKey("ECB:abc")->cbc);
    CHECK(fish::parseKey("plain")->cbc);
    CHECK_EQ(fish::parseKey("plain")->typed(), std::string("cbc:plain"));
    CHECK(!fish::parseKey("cbc:"));
    CHECK(!fish::parseKey(""));
}

TEST(fish_split_keeps_utf8_whole_and_prefers_spaces) {
    const auto words = fish::split("aaaa bbbb cccc", 10);
    CHECK_EQ(words.size(), std::size_t(2));
    CHECK_EQ(words[0], std::string("aaaa bbbb"));
    CHECK_EQ(words[1], std::string("cccc"));

    const std::string swedish = "åååååååååå";  // 20 bytes, no spaces
    for (const std::string& piece : fish::split(swedish, 9)) {
        CHECK(piece.size() <= 9);
        CHECK_EQ(piece.size() % 2, std::size_t(0));  // never half an å
    }
    CHECK_EQ(fish::split("short", 224).size(), std::size_t(1));
}

TEST(dh1080_base64_has_the_trailing_a) {
    CHECK_EQ(fish::dhEncode({0, 0, 0}), std::string("AAAAA"));
    CHECK_EQ(fish::dhEncode({0xFF}), std::string("/w"));
    CHECK(fish::dhDecode("AAAAA").value() == std::vector<std::uint8_t>({0, 0, 0}));
    CHECK(fish::dhDecode("/w").value() == std::vector<std::uint8_t>({0xFF}));
}

TEST(dh1080_matches_the_reference) {
    const fish::Dh1080 alice(std::vector<std::uint8_t>(135, 0x11));
    const fish::Dh1080 bob(std::vector<std::uint8_t>(135, 0x5A));
    CHECK_EQ(alice.publicKey(),
             std::string("FCDH8uzqBw4C3m1VciKpYHT12/aSaeWONQ5RbFp+deZZuqzgrLbo3/9JklwJpNodw2m54pSFbE89"
                         "uBbu/zs7BjHrCpFKj66BVwj/a/N1kUjE51JTc2woktSaQNVJpVIcbI3SUS3GXHb7GLEqexVjGXKk"
                         "JRCUY843PI+Tp20alf4e5m4iVotBA"));
    const std::string expected = "UX84e/qMj0qFsOe5c9V8bww1PwhPPsfCdTJgHgfl4M4";
    CHECK_EQ(alice.sharedKey(bob.publicKey()).value_or("?"), expected);
    CHECK_EQ(bob.sharedKey(alice.publicKey()).value_or("?"), expected);
}

TEST(dh1080_refuses_degenerate_public_keys) {
    const fish::Dh1080 alice(std::vector<std::uint8_t>(135, 0x11));
    CHECK(!alice.sharedKey(fish::dhEncode({1})));      // y = 1
    CHECK(!alice.sharedKey(fish::dhEncode({0})));      // y = 0
    CHECK(!alice.sharedKey("not base64 at all!"));
    CHECK(alice.sharedKey(fish::dhEncode({3})));        // small, but a valid key
}

TEST(dh1080_messages_parse_both_spellings) {
    const auto init = fish::parseKeyExchange("DH1080_INIT abcA CBC");
    CHECK(init && init->init && init->cbc);
    CHECK_EQ(init->publicKey, std::string("abcA"));
    const auto finish = fish::parseKeyExchange("DH1080_FINISH abcA");
    CHECK(finish && !finish->init && !finish->cbc);
    const auto mirc = fish::parseKeyExchange("DH1080_INIT_cbc abcA");
    CHECK(mirc && mirc->init && mirc->cbc);
    CHECK(!fish::parseKeyExchange("DH1080_INIT"));
    CHECK(!fish::parseKeyExchange("hello"));
    CHECK_EQ(fish::formatKeyExchange({false, "xyzA", true}), std::string("DH1080_FINISH xyzA CBC"));
}
