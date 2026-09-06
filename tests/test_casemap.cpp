// SPDX-License-Identifier: GPL-3.0-or-later

// Case folding. Small surface, but every nick and channel comparison in the
// client goes through it, so the network-specific rules are pinned here.

#include "miracle/casemap.h"
#include "support.h"

using miracle::CaseMapping;
using miracle::fold;
using miracle::iequals;

TEST(ascii_folds_only_letters) {
    CHECK_EQ(fold("ABC[]\\~", CaseMapping::Ascii), "abc[]\\~");
}

TEST(rfc1459_folds_the_bracket_family_and_tilde) {
    CHECK_EQ(fold("Nick[Away]", CaseMapping::Rfc1459), "nick{away}");
    CHECK_EQ(fold("A\\B", CaseMapping::Rfc1459), "a|b");
    CHECK_EQ(fold("~x", CaseMapping::Rfc1459), "^x");
}

TEST(strict_rfc1459_leaves_the_tilde_alone) {
    CHECK_EQ(fold("Nick[Away]", CaseMapping::StrictRfc1459), "nick{away}");
    CHECK_EQ(fold("~x", CaseMapping::StrictRfc1459), "~x");
}

TEST(the_bracket_nicks_are_the_same_person_under_rfc1459) {
    // The reason this file exists: on most networks these are one user.
    CHECK(iequals("Nick[Away]", "nick{away}", CaseMapping::Rfc1459));
    CHECK(!iequals("Nick[Away]", "nick{away}", CaseMapping::Ascii));
}

TEST(iequals_matches_fold_on_both_sides) {
    CHECK(iequals("MiRaClE", "miracle", CaseMapping::Ascii));
    CHECK(iequals("#Linux", "#linux", CaseMapping::Rfc1459));
    CHECK(!iequals("alice", "bob", CaseMapping::Rfc1459));
    CHECK(!iequals("alice", "alice2", CaseMapping::Rfc1459));
    CHECK(iequals("", "", CaseMapping::Rfc1459));
}

TEST(mapping_names_round_trip) {
    CHECK_EQ(miracle::caseMappingFromName("ascii"), CaseMapping::Ascii);
    CHECK_EQ(miracle::caseMappingFromName("rfc1459"), CaseMapping::Rfc1459);
    CHECK_EQ(miracle::caseMappingFromName("rfc1459-strict"), CaseMapping::StrictRfc1459);

    // Anything unrecognised must fall back to the protocol default rather
    // than to ascii, which would silently split bracket nicks.
    CHECK_EQ(miracle::caseMappingFromName("something-new"), CaseMapping::Rfc1459);
    CHECK_EQ(miracle::caseMappingFromName(""), CaseMapping::Rfc1459);

    CHECK_EQ(miracle::caseMappingName(CaseMapping::Ascii), "ascii");
    CHECK_EQ(miracle::caseMappingName(CaseMapping::StrictRfc1459), "rfc1459-strict");
}
