// Copyright (c) 2011 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include "db/dbformat.h"

#include "leveldb/filter_policy.h"

#include "util/logging.h"

#include "gtest/gtest.h"

namespace leveldb {

static std::string IKey(const std::string& user_key, uint64_t seq,
                        ValueType vt) {
  std::string encoded;
  AppendInternalKey(&encoded, ParsedInternalKey(user_key, seq, vt));
  return encoded;
}

static std::string Shorten(const std::string& s, const std::string& l) {
  std::string result = s;
  InternalKeyComparator(BytewiseComparator()).FindShortestSeparator(&result, l);
  return result;
}

static std::string ShortSuccessor(const std::string& s) {
  std::string result = s;
  InternalKeyComparator(BytewiseComparator()).FindShortSuccessor(&result);
  return result;
}

static void TestKey(const std::string& key, uint64_t seq, ValueType vt) {
  std::string encoded = IKey(key, seq, vt);

  Slice in(encoded);
  ParsedInternalKey decoded("", 0, kTypeValue);

  ASSERT_TRUE(ParseInternalKey(in, &decoded));
  ASSERT_EQ(key, decoded.user_key.ToString());
  ASSERT_EQ(seq, decoded.sequence);
  ASSERT_EQ(vt, decoded.type);

  ASSERT_TRUE(!ParseInternalKey(Slice("bar"), &decoded));
}

TEST(FormatTest, InternalKey_EncodeDecode) {
  const char* keys[] = {"", "k", "hello", "longggggggggggggggggggggg"};
  const uint64_t seq[] = {1,
                          2,
                          3,
                          (1ull << 8) - 1,
                          1ull << 8,
                          (1ull << 8) + 1,
                          (1ull << 16) - 1,
                          1ull << 16,
                          (1ull << 16) + 1,
                          (1ull << 32) - 1,
                          1ull << 32,
                          (1ull << 32) + 1};
  for (int k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
    for (int s = 0; s < sizeof(seq) / sizeof(seq[0]); s++) {
      TestKey(keys[k], seq[s], kTypeValue);
      TestKey("hello", 1, kTypeDeletion);
    }
  }
}

TEST(FormatTest, InternalKey_DecodeFromEmpty) {
  InternalKey internal_key;

  ASSERT_TRUE(!internal_key.DecodeFrom(""));
}

TEST(FormatTest, InternalKeyShortSeparator) {
  // When user keys are same
  ASSERT_EQ(IKey("foo", 100, kTypeValue),
            Shorten(IKey("foo", 100, kTypeValue), IKey("foo", 99, kTypeValue)));
  ASSERT_EQ(
      IKey("foo", 100, kTypeValue),
      Shorten(IKey("foo", 100, kTypeValue), IKey("foo", 101, kTypeValue)));
  ASSERT_EQ(
      IKey("foo", 100, kTypeValue),
      Shorten(IKey("foo", 100, kTypeValue), IKey("foo", 100, kTypeValue)));
  ASSERT_EQ(
      IKey("foo", 100, kTypeValue),
      Shorten(IKey("foo", 100, kTypeValue), IKey("foo", 100, kTypeDeletion)));

  // When user keys are misordered
  ASSERT_EQ(IKey("foo", 100, kTypeValue),
            Shorten(IKey("foo", 100, kTypeValue), IKey("bar", 99, kTypeValue)));

  // When user keys are different, but correctly ordered
  ASSERT_EQ(
      IKey("g", kMaxSequenceNumber, kValueTypeForSeek),
      Shorten(IKey("foo", 100, kTypeValue), IKey("hello", 200, kTypeValue)));

  // When start user key is prefix of limit user key
  ASSERT_EQ(
      IKey("foo", 100, kTypeValue),
      Shorten(IKey("foo", 100, kTypeValue), IKey("foobar", 200, kTypeValue)));

  // When limit user key is prefix of start user key
  ASSERT_EQ(
      IKey("foobar", 100, kTypeValue),
      Shorten(IKey("foobar", 100, kTypeValue), IKey("foo", 200, kTypeValue)));
}

TEST(FormatTest, InternalKeyShortestSuccessor) {
  ASSERT_EQ(IKey("g", kMaxSequenceNumber, kValueTypeForSeek),
            ShortSuccessor(IKey("foo", 100, kTypeValue)));
  ASSERT_EQ(IKey("\xff\xff", 100, kTypeValue),
            ShortSuccessor(IKey("\xff\xff", 100, kTypeValue)));
}

TEST(FormatTest, ParsedInternalKeyDebugString) {
  ParsedInternalKey key("The \"key\" in 'single quotes'", 42, kTypeValue);

  ASSERT_EQ("'The \"key\" in 'single quotes'' @ 42 : 1", key.DebugString());
}

TEST(FormatTest, InternalKeyDebugString) {
  InternalKey key("The \"key\" in 'single quotes'", 42, kTypeValue);
  ASSERT_EQ("'The \"key\" in 'single quotes'' @ 42 : 1", key.DebugString());

  InternalKey invalid_key;
  ASSERT_EQ("(bad)", invalid_key.DebugString());
}

TEST(FormatTest, InternalKeyComparator_CorruptShortKeys) {
  InternalKeyComparator cmp(BytewiseComparator());
  const std::string empty;
  const std::string short_a = "a";
  const std::string short_b = "1234567";
  const std::string valid_empty = IKey("", 1, kTypeValue);
  const std::string valid_a = IKey("a", 1, kTypeValue);

  // Strict weak ordering: invalid (< 8 bytes) keys sort before all valid keys
  // and compare lexicographically with each other without underflowing.
  EXPECT_EQ(0, cmp.Compare(empty, empty));
  EXPECT_LT(cmp.Compare(empty, short_a), 0);
  EXPECT_GT(cmp.Compare(short_a, empty), 0);
  EXPECT_LT(cmp.Compare(short_b, short_a), 0);
  EXPECT_LT(cmp.Compare(empty, valid_empty), 0);
  EXPECT_GT(cmp.Compare(valid_empty, empty), 0);
  EXPECT_LT(cmp.Compare(short_b, valid_empty), 0);
  EXPECT_LT(cmp.Compare(short_a, valid_a), 0);
  EXPECT_GT(cmp.Compare(valid_a, short_a), 0);

  // Separator/successor helpers leave short keys unchanged rather than
  // underflowing ExtractUserKey.
  std::string sep_short = short_a;
  cmp.FindShortestSeparator(&sep_short, valid_a);
  EXPECT_EQ(short_a, sep_short);

  std::string sep_valid = valid_empty;
  cmp.FindShortestSeparator(&sep_valid, short_a);
  EXPECT_EQ(valid_empty, sep_valid);

  std::string succ_short = short_a;
  cmp.FindShortSuccessor(&succ_short);
  EXPECT_EQ(short_a, succ_short);
}

TEST(FormatTest, InternalFilterPolicy_CorruptShortKeys) {
  const FilterPolicy* base_policy = NewBloomFilterPolicy(10);
  InternalFilterPolicy policy(base_policy);

  std::string valid = IKey("valid_key", 42, kTypeValue);
  Slice keys[] = {Slice(""), Slice("short"), Slice(valid)};
  std::string filter;
  policy.CreateFilter(keys, 3, &filter);

  EXPECT_TRUE(policy.KeyMayMatch(Slice(valid), Slice(filter)));
  EXPECT_FALSE(policy.KeyMayMatch(Slice(""), Slice(filter)));
  EXPECT_FALSE(policy.KeyMayMatch(Slice("short"), Slice(filter)));

  delete base_policy;
}

}  // namespace leveldb
