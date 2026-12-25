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

#include "decoder.h"

#include "libs/wirehair/wirehair.h"
#include "wirehair_initialization.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
constexpr const char* DATA_NOT_DECODED_MESSAGE = "Chunk data is not decoded yet!";

// the block count limits of Wirehair (CAT_WIREHAIR_MIN_N and CAT_WIREHAIR_MAX_N)
constexpr uint64_t MINIMUM_BLOCK_COUNT = 2;
constexpr uint64_t MAXIMUM_BLOCK_COUNT = 64000;

// an encrypted chunk is at most CHUNK_SIZE_BYTES too: the plain maximum leaves room for the size header and the tag
bool has_acceptable_shape(const parsed_packet& packet) {
  const packet_header& header = packet.header;
  if (header.chunk_index > MAXIMUM_CHUNK_INDEX || header.chunk_size == 0 || header.chunk_size > CHUNK_SIZE_BYTES ||
      header.symbol_size != SYMBOL_SIZE_BYTES || packet.payload.size() != SYMBOL_SIZE_BYTES) {
    return false;
  }

  const uint64_t block_count = (uint64_t{header.chunk_size} + header.symbol_size - 1) / header.symbol_size;
  return block_count >= MINIMUM_BLOCK_COUNT && block_count <= MAXIMUM_BLOCK_COUNT;
}
}

void chunk_decoder::codec_deleter::operator()(void* codec) const {
  wirehair_free(static_cast<WirehairCodec>(codec));
}

chunk_decoder::chunk_decoder(const uint32_t chunk_index, const uint32_t chunk_size, const uint32_t source_symbol_count,
                             const uint16_t symbol_size)
    : chunk_index_(chunk_index), chunk_size_(chunk_size), source_symbol_count_(source_symbol_count),
      symbol_size_(symbol_size) {
  ensure_wirehair_initialized();
  codec_.reset(wirehair_decoder_create(nullptr, chunk_size_, symbol_size_));

  if (!codec_) {
    const std::string message = "Wirehair decoder could not be created!";
    throw std::runtime_error(message);
  }

  received_block_ids_.reserve((std::size_t{chunk_size_} + symbol_size_ - 1) / symbol_size_);
}

bool chunk_decoder::add_packet(const uint32_t esi, const std::span<const std::byte> payload) {
  if (decoded_) {
    return true;
  }

  if (!codec_) {
    const std::string message = "Codec must not be null!";
    throw std::runtime_error(message);
  }

  if (!received_block_ids_.insert(esi).second) {
    return false;
  }

  ++packets_received_;

  const WirehairCodec codec = static_cast<WirehairCodec>(codec_.get());
  const WirehairResult result = wirehair_decode(codec, esi, payload.data(), static_cast<uint32_t>(payload.size()));
  if (result == Wirehair_NeedMore) {
    return false;
  }

  if (result != Wirehair_Success) {
    const std::string message = "Wirehair could not decode a packet!";
    throw std::runtime_error(message);
  }

  decoded_data_.resize(chunk_size_);

  if (wirehair_recover(codec, decoded_data_.data(), chunk_size_) != Wirehair_Success) {
    const std::string message = "Wirehair could not recover the chunk!";
    throw std::runtime_error(message);
  }

  decoded_ = true;

  return true;
}

std::vector<std::byte> chunk_decoder::get_decoded_data() const {
  if (!decoded_) {
    throw std::runtime_error(DATA_NOT_DECODED_MESSAGE);
  }

  return decoded_data_;
}

std::vector<std::byte> chunk_decoder::consume_decoded_data() {
  if (!decoded_) {
    throw std::runtime_error(DATA_NOT_DECODED_MESSAGE);
  }

  return std::move(decoded_data_);
}

std::optional<chunk_decode_result> decoder::add_packet(const std::span<const std::byte> packet_data,
                                                       const sha256_computation computation) {
  const std::optional<parsed_packet> parsed = parse_and_verify_packet(packet_data);
  if (!parsed) {
    ++total_packets_;
    return std::nullopt;
  }

  return add_verified_packet(*parsed, computation);
}

std::optional<chunk_decode_result> decoder::add_verified_packet(const parsed_packet& packet,
                                                                const sha256_computation computation) {
  ++total_packets_;

  const packet_header& header = packet.header;
  if (!has_acceptable_shape(packet)) {
    return std::nullopt;
  }

  if (!file_id_) {
    file_id_ = header.file_id;
    encrypted_ = (header.flags & FLAG_ENCRYPTED) != 0;
  }

  if (header.file_id != *file_id_ || conflicts_with_active_chunk(header)) {
    return std::nullopt;
  }

  maximum_chunk_index_ = std::max(maximum_chunk_index_, header.chunk_index);
  if (header.flags & FLAG_LAST_CHUNK) {
    last_chunk_index_ = header.chunk_index;
  }

  if (is_chunk_complete(header.chunk_index)) {
    return std::nullopt;
  }

  if (header.chunk_index >= active_decoders_.size()) {
    active_decoders_.resize(std::size_t{header.chunk_index} + 1);
  }

  std::optional<chunk_decoder>& slot = active_decoders_[header.chunk_index];
  if (!slot) {
    slot.emplace(header.chunk_index, header.chunk_size, header.source_symbol_count, header.symbol_size);
  }

  if (!slot->add_packet(header.esi, packet.payload)) {
    return std::nullopt;
  }

  chunk_decode_result result;
  result.chunk_index = header.chunk_index;
  result.data = slot->consume_decoded_data();
  result.data.resize(std::min(static_cast<uint32_t>(result.data.size()), header.original_size));
  if (computation == sha256_computation::COMPUTE) {
    result.sha256 = sha256(result.data);
  }

  result.success = true;

  if (header.chunk_index >= completed_chunks_.size()) {
    completed_chunks_.resize(std::size_t{header.chunk_index} + 1);
  }

  completed_chunks_[header.chunk_index] = result.data;
  ++completed_count_;
  slot.reset();

  return result;
}

bool decoder::conflicts_with_active_chunk(const packet_header& header) const {
  if (header.chunk_index >= active_decoders_.size() || !active_decoders_[header.chunk_index]) {
    return false;
  }

  const chunk_decoder& slot = *active_decoders_[header.chunk_index];
  return slot.chunk_size() != header.chunk_size || slot.source_symbol_count() != header.source_symbol_count ||
         slot.symbol_size() != header.symbol_size;
}

bool decoder::is_chunk_complete(const uint32_t chunk_index) const {
  return chunk_index < completed_chunks_.size() && completed_chunks_[chunk_index].has_value();
}

std::optional<std::vector<std::byte>> decoder::get_chunk_data(const uint32_t chunk_index) const {
  if (is_chunk_complete(chunk_index)) {
    return *completed_chunks_[chunk_index];
  }

  return std::nullopt;
}

std::vector<uint32_t> decoder::completed_chunk_indices() const {
  std::vector<uint32_t> indices;
  indices.reserve(completed_count_);
  for (uint32_t i = 0; i < completed_chunks_.size(); ++i) {
    if (completed_chunks_[i].has_value()) {
      indices.push_back(i);
    }
  }

  return indices;
}

void decoder::set_decrypt_key(const std::span<const std::byte, CRYPTO_KEY_BYTES> key) {
  std::memcpy(decrypt_key_.data(), key.data(), CRYPTO_KEY_BYTES);
  decrypt_key_set_ = true;
}

void decoder::clear_decrypt_key() {
  if (decrypt_key_set_) {
    secure_zero(decrypt_key_);
    decrypt_key_set_ = false;
  }
}

bool decoder::ready_to_assemble(const uint32_t expected_chunks) const {
  if (completed_count_ != expected_chunks || completed_chunks_.size() > expected_chunks) {
    return false;
  }

  if (!file_id_ || (encrypted_ && !decrypt_key_set_)) {
    return false;
  }

  for (uint32_t i = 0; i < expected_chunks; ++i) {
    if (!is_chunk_complete(i)) {
      return false;
    }
  }

  return true;
}

std::optional<std::vector<std::size_t>> decoder::plain_chunk_sizes(const uint32_t expected_chunks) const {
  if (!ready_to_assemble(expected_chunks)) {
    return std::nullopt;
  }

  std::vector<std::size_t> sizes(expected_chunks);
  for (uint32_t i = 0; i < expected_chunks; ++i) {
    const std::vector<std::byte>& chunk = *completed_chunks_[i];
    if (!encrypted_) {
      sizes[i] = chunk.size();
      continue;
    }
    if (chunk.size() < CRYPTO_PLAIN_SIZE_HEADER) {
      return std::nullopt;
    }
    sizes[i] = read_plain_size_from_header(chunk);
    if (sizes[i] > CHUNK_SIZE_BYTES) {
      return std::nullopt;
    }
  }

  return sizes;
}

bool decoder::decrypt_chunk_to(const uint32_t chunk_index, const std::span<std::byte> out) const {
  try {
    decrypt_chunk_into(out, *completed_chunks_[chunk_index], decrypt_key_, *file_id_, chunk_index);
    return true;
  } catch (...) {
    return false;
  }
}

std::optional<std::vector<std::byte>> decoder::assemble_file(const uint32_t expected_chunks) const {
  const std::optional<std::vector<std::size_t>> sizes = plain_chunk_sizes(expected_chunks);
  if (!sizes) {
    return std::nullopt;
  }

  std::vector<std::size_t> offsets(expected_chunks + 1, 0);
  for (uint32_t i = 0; i < expected_chunks; ++i) {
    offsets[i + 1] = offsets[i] + (*sizes)[i];
  }

  std::vector<std::byte> result(offsets[expected_chunks]);
  std::atomic<bool> failed{false};

#pragma omp parallel for schedule(static)
  for (int i = 0; i < static_cast<int>(expected_chunks); ++i) {
    const std::span<std::byte> out(result.data() + offsets[i], (*sizes)[i]);
    if (!encrypted_) {
      std::memcpy(out.data(), completed_chunks_[i]->data(), out.size());
    } else if (!decrypt_chunk_to(static_cast<uint32_t>(i), out)) {
      failed = true;
    }
  }

  if (failed) {
    return std::nullopt;
  }

  return result;
}

bool decoder::write_assembled_file(const std::string& output_path, const uint32_t expected_chunks) const {
  const std::optional<std::vector<std::size_t>> sizes = plain_chunk_sizes(expected_chunks);
  if (!sizes) {
    return false;
  }

  std::vector<std::vector<std::byte>> decrypted;
  if (encrypted_ && !decrypt_chunks_to(*sizes, decrypted)) {
    return false;
  }

  std::ofstream out(output_path, std::ios::binary);
  if (!out) {
    return false;
  }

  for (uint32_t i = 0; i < expected_chunks; ++i) {
    const std::vector<std::byte>& chunk = encrypted_ ? decrypted[i] : *completed_chunks_[i];
    out.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
    if (!out.good()) {
      return false;
    }
  }

  out.close();
  return !out.fail();
}

bool decoder::decrypt_chunks_to(const std::vector<std::size_t>& sizes,
                                std::vector<std::vector<std::byte>>& decrypted) const {
  decrypted.resize(sizes.size());
  std::atomic<bool> failed{false};

  // serial, so an allocation failure is thrown here and not out of the parallel region
  for (std::size_t i = 0; i < sizes.size(); ++i) {
    decrypted[i].reserve(sizes[i]);
  }

#pragma omp parallel for schedule(static)
  for (int i = 0; i < static_cast<int>(sizes.size()); ++i) {
    try {
      decrypted[i].resize(sizes[i]);
      if (!decrypt_chunk_to(static_cast<uint32_t>(i), decrypted[i])) {
        failed = true;
      }
    } catch (const std::exception&) {
      failed = true;
    }
  }

  return !failed;
}
