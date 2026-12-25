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

// Lives in its own executable because it replaces the global operator new.

#include <gtest/gtest.h>

#include "crypto.h"
#include "decoder.h"
#include "encoder.h"
#include "fixtures.h"

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <optional>
#include <vector>

namespace {

constexpr std::size_t PLAIN_CHUNK_BYTES = 77777;
constexpr std::size_t NOT_ARMED = 0;

constexpr std::byte KEY_FILL{0x5A};

constexpr const char* BINARY_EXTENSION = ".bin";

std::atomic<std::size_t> failing_allocation_size{NOT_ARMED};

crypto_key make_key() {
  crypto_key key{};
  key.fill(KEY_FILL);
  return key;
}

decoder decode_encrypted_chunk(const std::vector<std::byte>& plain) {
  const std::vector<std::byte> cipher = encrypt_chunk(plain, make_key(), fixtures::make_test_file_id(), 0);
  const encoder encoder(fixtures::make_test_file_id());
  const auto [packets, manifest] =
      encoder.encode_chunk(0, cipher, chunk_position::LAST, payload_encryption::ENCRYPTED);
  decoder decoder;
  for (const packet& packet : packets) {
    (void)decoder.add_packet(fixtures::packet_span(packet));
  }

  decoder.set_decrypt_key(make_key());
  return decoder;
}

}

void* operator new(const std::size_t size) {
  if (size == failing_allocation_size.load()) {
    throw std::bad_alloc();
  }

  void* const memory = std::malloc(size);
  if (memory == nullptr) {
    throw std::bad_alloc();
  }

  return memory;
}

void* operator new[](const std::size_t size) {
  return operator new(size);
}

TEST(allocation_failure_test, should_fail_an_encrypted_write_when_a_chunk_cannot_be_allocated) {
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
  GTEST_SKIP() << "This sanitizer build intercepts operator new!";
#endif

  const std::vector<std::byte> plain = fixtures::make_counting_data(PLAIN_CHUNK_BYTES);
  const decoder decoder = decode_encrypted_chunk(plain);
  const fixtures::temporary_file output(BINARY_EXTENSION);

  failing_allocation_size = PLAIN_CHUNK_BYTES;
  const bool written = decoder.write_assembled_file(output.string(), 1);
  failing_allocation_size = NOT_ARMED;

  EXPECT_FALSE(written);
}

TEST(allocation_failure_test, should_write_the_same_encrypted_file_when_allocation_succeeds) {
  const std::vector<std::byte> plain = fixtures::make_counting_data(PLAIN_CHUNK_BYTES);
  const decoder decoder = decode_encrypted_chunk(plain);
  const fixtures::temporary_file output(BINARY_EXTENSION);

  const bool written = decoder.write_assembled_file(output.string(), 1);

  const std::vector<std::byte> output_bytes = fixtures::read_bytes(output.path());
  EXPECT_TRUE(written);
  EXPECT_EQ(output_bytes, plain);
}
