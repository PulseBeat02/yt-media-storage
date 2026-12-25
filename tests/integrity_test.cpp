// This file is part of yt-media-storage, a tool for encoding media.
// Copyright (C) 2026 Brandon Li <https://brandonli.me/>
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include <gtest/gtest.h>

#include "fixtures.h"
#include "integrity.h"
#include "libs/CRC.h"
#define XXH_INLINE_ALL
#include "libs/xxhash.h"

#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr const char* PAYLOAD = "payload-bytes";
constexpr const char* SHORT_PAYLOAD = "pld";

constexpr const char* PACKET_HEADER = "\x01\x02\x03\x04\x05\x06";
constexpr const char* SHORT_HEADER = "hdr";
constexpr const char* HEADER_WITH_TRAILER = "ab\x11\x22\x33\x44trail";

constexpr std::size_t CHECKSUM_OFFSET = 2;
constexpr std::size_t NO_CHECKSUM_FIELD = 0;

constexpr XXH32_hash_t XXHASH_SEED = 0;

constexpr std::size_t BITS_PER_BYTE = 8;

constexpr crcpp_uint16 CRC_WIDTH_BITS = 32;
constexpr crcpp_size FIRST_PART_BITS = 16;
constexpr crcpp_size SECOND_PART_BITS = 12;
constexpr std::size_t FIRST_PART_BYTES = FIRST_PART_BITS / BITS_PER_BYTE;

constexpr std::size_t MULTI_PART_DATA_BYTES = 40;
constexpr std::size_t MULTI_PART_FIRST_PART_BYTES = 16;
constexpr std::size_t MULTI_PART_TRAILING_BITS = 3;
constexpr std::size_t MULTI_PART_WHOLE_BYTES_BITS = MULTI_PART_DATA_BYTES * BITS_PER_BYTE;
constexpr std::size_t MULTI_PART_TRAILING_BITS_TOTAL =
    (MULTI_PART_DATA_BYTES - 1) * BITS_PER_BYTE + MULTI_PART_TRAILING_BITS;

template <typename CRCType, typename SourceType>
void expect_two_part_crc_to_match_one_call(const SourceType& source, const std::size_t total_bits) {
  const std::vector<std::byte> data = fixtures::make_counting_data(MULTI_PART_DATA_BYTES);
  const std::size_t first_part_bits = MULTI_PART_FIRST_PART_BYTES * BITS_PER_BYTE;
  const std::byte* const second_part = data.data() + MULTI_PART_FIRST_PART_BYTES;

  const CRCType whole = CRC::CalculateBits(data.data(), total_bits, source);
  const CRCType first = CRC::CalculateBits(data.data(), first_part_bits, source);
  const CRCType appended = CRC::CalculateBits(second_part, total_bits - first_part_bits, source, first);

  EXPECT_EQ(appended, whole);
}

std::vector<std::byte> bytes_from_string(const std::string& text) {
  std::vector<std::byte> result;
  result.reserve(text.size());
  for (const unsigned char character : text) {
    result.push_back(std::byte{character});
  }

  return result;
}

void write_uint32_little_endian(std::vector<std::byte>& buffer, const std::size_t offset, const uint32_t value) {
  std::memcpy(buffer.data() + offset, &value, sizeof(value));
}

bool is_hexadecimal_character(const char character) {
  return (character >= '0' && character <= '9') || (character >= 'A' && character <= 'F');
}

}

TEST(integrity_test, should_hash_empty_input_to_the_known_sha256_digest) {
  const std::vector<std::byte> empty_input;
  const sha256_digest digest = sha256(empty_input);
  const std::string hexadecimal_output = digest.hexadecimal_value();
  EXPECT_EQ(hexadecimal_output, "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855");
}

TEST(integrity_test, should_hash_known_input_to_its_sha256_digest) {
  const std::vector<std::byte> hello_bytes = bytes_from_string("hello");
  const sha256_digest digest = sha256(hello_bytes);
  const std::string hexadecimal_output = digest.hexadecimal_value();
  EXPECT_EQ(hexadecimal_output, "2CF24DBA5FB0A30E26E83B2AC5B9E29E1B161E5C1FA7425E73043362938B9824");
}

TEST(integrity_test, should_write_the_sha256_digest_in_hex) {
  const std::vector<std::byte> abc_bytes = bytes_from_string("abc");
  const sha256_digest digest = sha256(abc_bytes);
  for (const std::string hexadecimal_output = digest.hexadecimal_value(); const char character : hexadecimal_output) {
    const bool hexadecimal_digit = is_hexadecimal_character(character);
    EXPECT_TRUE(hexadecimal_digit);
  }
}

TEST(integrity_test, should_hash_equal_inputs_to_equal_digests) {
  const std::vector<std::byte> same_data = bytes_from_string("same");
  const std::vector<std::byte> different_data = bytes_from_string("diff");
  const sha256_digest digest_a = sha256(same_data);
  const sha256_digest digest_b = sha256(same_data);
  const sha256_digest digest_c = sha256(different_data);
  EXPECT_EQ(digest_a, digest_b);
  EXPECT_NE(digest_a, digest_c);
}

TEST(integrity_test, should_compute_the_same_crc32_for_the_same_input) {
  const std::vector<std::byte> input = bytes_from_string("deterministic");
  const uint32_t first_crc = crc32_mpeg2(input);
  const uint32_t second_crc = crc32_mpeg2(input);
  EXPECT_EQ(first_crc, second_crc);
}

TEST(integrity_test, should_compute_different_crc32_values_for_different_inputs) {
  const std::vector<std::byte> alpha = bytes_from_string("alpha");
  const std::vector<std::byte> beta = bytes_from_string("beta");
  const uint32_t alpha_crc = crc32_mpeg2(alpha);
  const uint32_t beta_crc = crc32_mpeg2(beta);
  EXPECT_NE(alpha_crc, beta_crc);
}

TEST(integrity_test, should_continue_a_crc32_across_concatenated_data) {
  const std::vector<std::byte> first_part = bytes_from_string("first");
  const std::vector<std::byte> second_part = bytes_from_string("second");

  std::vector<std::byte> combined = first_part;
  combined.insert(combined.end(), second_part.begin(), second_part.end());

  const uint32_t concat_crc = crc32_mpeg2_concat(first_part, second_part);
  const uint32_t combined_crc = crc32_mpeg2(combined);
  EXPECT_EQ(concat_crc, combined_crc);
}

TEST(integrity_test, should_compute_crc32_packet_checksums_with_crc32) {
  const std::vector<std::byte> header = bytes_from_string(SHORT_HEADER);
  const std::vector<std::byte> payload = bytes_from_string(SHORT_PAYLOAD);
  constexpr std::size_t crc_offset = 0;

  const uint32_t dispatched = packet_checksum(header, payload, crc_offset, hash_algorithm_type::CRC32);
  const uint32_t direct = packet_crc32(header, payload, crc_offset);
  EXPECT_EQ(dispatched, direct);
}

TEST(integrity_test, should_compute_xxhash_packet_checksums_with_xxhash) {
  const std::vector<std::byte> header = bytes_from_string(SHORT_HEADER);
  const std::vector<std::byte> payload = bytes_from_string(SHORT_PAYLOAD);
  constexpr std::size_t crc_offset = 0;

  const uint32_t dispatched = packet_checksum(header, payload, crc_offset, hash_algorithm_type::XXHASH32);
  const uint32_t direct = packet_xxhash32(header, payload, crc_offset);
  EXPECT_EQ(dispatched, direct);
}

TEST(integrity_test, should_accept_a_packet_with_a_valid_checksum) {
  std::vector<std::byte> header = bytes_from_string(PACKET_HEADER);
  const std::vector<std::byte> payload = bytes_from_string(PAYLOAD);

  const uint32_t computed_crc = packet_crc32(header, payload, CHECKSUM_OFFSET);
  write_uint32_little_endian(header, CHECKSUM_OFFSET, computed_crc);

  const bool checksum_valid = verify_packet_crc32(header, payload, CHECKSUM_OFFSET);
  EXPECT_TRUE(checksum_valid);
}

TEST(integrity_test, should_reject_a_packet_with_a_corrupted_payload) {
  std::vector<std::byte> header = bytes_from_string(PACKET_HEADER);
  std::vector<std::byte> payload = bytes_from_string(PAYLOAD);

  const uint32_t computed_crc = packet_crc32(header, payload, CHECKSUM_OFFSET);
  write_uint32_little_endian(header, CHECKSUM_OFFSET, computed_crc);

  const unsigned char original_byte = static_cast<unsigned char>(payload[0]);
  payload[0] = static_cast<std::byte>(original_byte ^ 0xFFu);

  const bool checksum_valid = verify_packet_crc32(header, payload, CHECKSUM_OFFSET);
  EXPECT_FALSE(checksum_valid);
}

TEST(integrity_test, should_compute_the_crc32_of_empty_input) {
  const std::vector<std::byte> empty;
  const uint32_t crc = crc32_mpeg2(empty);
  const uint32_t crc_again = crc32_mpeg2(empty);
  EXPECT_EQ(crc, crc_again);
}

TEST(integrity_test, should_start_a_crc32_from_a_custom_seed) {
  const std::vector<std::byte> data = bytes_from_string("seed-test");
  const uint32_t crc_default = crc32_mpeg2(data, 0);
  const uint32_t crc_seeded = crc32_mpeg2(data, 12345);
  EXPECT_NE(crc_default, crc_seeded);
}

TEST(integrity_test, should_hash_large_input) {
  std::vector<std::byte> large_data(1024 * 1024);
  for (std::size_t i = 0; i < large_data.size(); ++i) {
    large_data[i] = static_cast<std::byte>(i & fixtures::BYTE_MASK);
  }

  const sha256_digest digest = sha256(large_data);
  const sha256_digest digest_again = sha256(large_data);
  const std::size_t hexadecimal_length = digest.hexadecimal_value().size();
  EXPECT_EQ(digest, digest_again);
  EXPECT_EQ(hexadecimal_length, 64u);
}

TEST(integrity_test, should_hash_an_empty_payload_with_xxhash) {
  const std::vector<std::byte> header = bytes_from_string(SHORT_HEADER);
  const std::vector<std::byte> empty_payload;
  const uint32_t hash = packet_xxhash32(header, empty_payload, 0);
  const uint32_t hash_again = packet_xxhash32(header, empty_payload, 0);
  EXPECT_EQ(hash, hash_again);
}

TEST(integrity_test, should_checksum_the_header_bytes_after_the_crc_field) {
  const std::vector<std::byte> header = bytes_from_string(HEADER_WITH_TRAILER);
  const std::vector<std::byte> payload = bytes_from_string(PAYLOAD);
  std::vector<std::byte> zeroed_header = header;
  std::memset(zeroed_header.data() + CHECKSUM_OFFSET, 0, CRC_SIZE);

  const uint32_t crc = packet_crc32(header, payload, CHECKSUM_OFFSET);

  const uint32_t expected_crc = crc32_mpeg2_concat(zeroed_header, payload);
  EXPECT_EQ(crc, expected_crc);
}

TEST(integrity_test, should_hash_the_header_bytes_after_the_hash_field) {
  const std::vector<std::byte> header = bytes_from_string(HEADER_WITH_TRAILER);
  const std::vector<std::byte> payload = bytes_from_string(PAYLOAD);
  std::vector<std::byte> zeroed_packet = header;
  std::memset(zeroed_packet.data() + CHECKSUM_OFFSET, 0, CRC_SIZE);
  zeroed_packet.insert(zeroed_packet.end(), payload.begin(), payload.end());

  const uint32_t hash = packet_xxhash32(header, payload, CHECKSUM_OFFSET);

  const XXH32_hash_t expected_hash = XXH32(zeroed_packet.data(), zeroed_packet.size(), XXHASH_SEED);
  EXPECT_EQ(hash, expected_hash);
}

TEST(integrity_test, should_checksum_the_whole_header_when_it_has_no_crc_field) {
  const std::vector<std::byte> header = bytes_from_string(HEADER_WITH_TRAILER);
  const std::vector<std::byte> payload = bytes_from_string(PAYLOAD);

  const uint32_t crc = packet_crc32(header, payload, CHECKSUM_OFFSET, NO_CHECKSUM_FIELD);

  const uint32_t expected_crc = crc32_mpeg2_concat(header, payload);
  EXPECT_EQ(crc, expected_crc);
}

TEST(integrity_test, should_hash_the_whole_header_when_it_has_no_hash_field) {
  const std::vector<std::byte> header = bytes_from_string(HEADER_WITH_TRAILER);
  const std::vector<std::byte> payload = bytes_from_string(PAYLOAD);
  std::vector<std::byte> packet = header;
  packet.insert(packet.end(), payload.begin(), payload.end());

  const uint32_t hash = packet_xxhash32(header, payload, CHECKSUM_OFFSET, NO_CHECKSUM_FIELD);

  const XXH32_hash_t expected_hash = XXH32(packet.data(), packet.size(), XXHASH_SEED);
  EXPECT_EQ(hash, expected_hash);
}

TEST(integrity_test, should_reject_a_crc_field_that_is_not_four_bytes) {
  std::vector<std::byte> header = bytes_from_string(PACKET_HEADER);
  const std::vector<std::byte> payload = bytes_from_string(PAYLOAD);
  constexpr std::size_t short_crc_size = 2;
  write_uint32_little_endian(header, CHECKSUM_OFFSET, packet_crc32(header, payload, CHECKSUM_OFFSET));

  const bool verified = verify_packet_crc32(header, payload, CHECKSUM_OFFSET, short_crc_size);

  EXPECT_FALSE(verified);
}

TEST(integrity_test, should_reject_a_crc_field_that_ends_past_the_header) {
  const std::vector<std::byte> header = bytes_from_string(PACKET_HEADER);
  const std::vector<std::byte> payload = bytes_from_string(PAYLOAD);
  constexpr std::size_t crc_offset = 3;

  const bool verified = verify_packet_crc32(header, payload, crc_offset);

  EXPECT_FALSE(verified);
}

TEST(integrity_test, should_chain_a_multi_part_crc_over_bits_with_parameters) {
  const std::vector<std::byte> data = bytes_from_string(PAYLOAD);
  const CRC::Parameters<crcpp_uint32, CRC_WIDTH_BITS>& parameters = CRC::CRC_32_MPEG2();

  const crcpp_uint32 first = CRC::CalculateBits(data.data(), FIRST_PART_BITS, parameters);
  const crcpp_uint32 chained = CRC::CalculateBits(data.data() + FIRST_PART_BYTES, SECOND_PART_BITS, parameters, first);

  const crcpp_uint32 expected = CRC::CalculateBits(data.data(), FIRST_PART_BITS + SECOND_PART_BITS, parameters);
  EXPECT_EQ(chained, expected);
}

TEST(integrity_test, should_chain_a_multi_part_crc_over_bits_with_a_lookup_table) {
  const std::vector<std::byte> data = bytes_from_string(PAYLOAD);
  const CRC::Table<crcpp_uint32, CRC_WIDTH_BITS> table = CRC::CRC_32_MPEG2().MakeTable();

  const crcpp_uint32 first = CRC::CalculateBits(data.data(), FIRST_PART_BITS, table);
  const crcpp_uint32 chained = CRC::CalculateBits(data.data() + FIRST_PART_BYTES, SECOND_PART_BITS, table, first);

  const crcpp_uint32 expected = CRC::CalculateBits(data.data(), FIRST_PART_BITS + SECOND_PART_BITS, table);
  EXPECT_EQ(chained, expected);
}

TEST(integrity_test, should_append_whole_bytes_to_a_reflected_crc_by_parameters) {
  expect_two_part_crc_to_match_one_call<uint32_t>(CRC::CRC_32(), MULTI_PART_WHOLE_BYTES_BITS);
}

TEST(integrity_test, should_append_trailing_bits_to_a_reflected_crc_by_parameters) {
  expect_two_part_crc_to_match_one_call<uint32_t>(CRC::CRC_32(), MULTI_PART_TRAILING_BITS_TOTAL);
}

TEST(integrity_test, should_append_whole_bytes_to_a_non_reflected_crc_by_parameters) {
  expect_two_part_crc_to_match_one_call<uint32_t>(CRC::CRC_32_MPEG2(), MULTI_PART_WHOLE_BYTES_BITS);
}

TEST(integrity_test, should_append_trailing_bits_to_a_non_reflected_crc_by_parameters) {
  expect_two_part_crc_to_match_one_call<uint32_t>(CRC::CRC_32_MPEG2(), MULTI_PART_TRAILING_BITS_TOTAL);
}

TEST(integrity_test, should_append_whole_bytes_to_a_reflected_crc_by_table) {
  const CRC::Table<uint32_t, 32> table = CRC::CRC_32().MakeTable();

  expect_two_part_crc_to_match_one_call<uint32_t>(table, MULTI_PART_WHOLE_BYTES_BITS);
}

TEST(integrity_test, should_append_trailing_bits_to_a_reflected_crc_by_table) {
  const CRC::Table<uint32_t, 32> table = CRC::CRC_32().MakeTable();

  expect_two_part_crc_to_match_one_call<uint32_t>(table, MULTI_PART_TRAILING_BITS_TOTAL);
}

TEST(integrity_test, should_append_whole_bytes_to_a_non_reflected_crc_by_table) {
  const CRC::Table<uint32_t, 32> table = CRC::CRC_32_MPEG2().MakeTable();

  expect_two_part_crc_to_match_one_call<uint32_t>(table, MULTI_PART_WHOLE_BYTES_BITS);
}

TEST(integrity_test, should_append_trailing_bits_to_a_non_reflected_crc_by_table) {
  const CRC::Table<uint32_t, 32> table = CRC::CRC_32_MPEG2().MakeTable();

  expect_two_part_crc_to_match_one_call<uint32_t>(table, MULTI_PART_TRAILING_BITS_TOTAL);
}
