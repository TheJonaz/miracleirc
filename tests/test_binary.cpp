// SPDX-License-Identifier: GPL-3.0-or-later

// Reading and writing text as ones and zeros. What matters is the line between
// a message in binary and prose that happens to hold a number of zeros and
// ones: a translation shown under a line that was never binary is noise.

#include "miracle/binary.h"
#include "support.h"

#include <string>

using miracle::fromBinary;
using miracle::toBinary;

TEST(binary_spells_each_byte_as_eight_bits) {
    CHECK_EQ(toBinary("Hi"), std::string("01001000 01101001"));
    CHECK_EQ(toBinary(""), std::string());
}

TEST(binary_of_non_ascii_is_its_utf8_bytes) {
    CHECK_EQ(toBinary("å"), std::string("11000011 10100101"));
}

TEST(binary_round_trips) {
    const std::string text = "hej på dig!";
    CHECK_EQ(fromBinary(toBinary(text)), text);
}

TEST(binary_reads_spaced_and_unspaced_bytes) {
    CHECK_EQ(fromBinary("01001000 01101001"), std::string("Hi"));
    CHECK_EQ(fromBinary("0100100001101001"), std::string("Hi"));
}

TEST(binary_finds_a_run_inside_a_line) {
    CHECK_EQ(fromBinary("jonaz: 01101000 01100101 01101010 :)"), std::string("hej"));
}

TEST(binary_a_lone_byte_is_read_only_as_the_whole_line) {
    CHECK_EQ(fromBinary("01000001"), std::string("A"));
    CHECK_EQ(fromBinary("the code was 01000001 today"), std::string());
}

TEST(binary_prose_is_left_alone) {
    CHECK_EQ(fromBinary("hello there"), std::string());
    CHECK_EQ(fromBinary("10 01 101"), std::string());
    CHECK_EQ(fromBinary(""), std::string());
}

TEST(binary_that_is_not_text_is_left_alone) {
    CHECK_EQ(fromBinary("00000000 00000001"), std::string());  // control bytes
    CHECK_EQ(fromBinary("11111111 11111111"), std::string());  // not UTF-8
    CHECK_EQ(fromBinary("11000011"), std::string());           // half a character
}

TEST(binary_two_runs_are_joined) {
    CHECK_EQ(fromBinary("01101000 01101001 and 01111001 01101111"), std::string("hi yo"));
}
