/*
 * This file is part of yt-media-storage, a tool for encoding media.
 * Copyright (C) 2026 Brandon Li <https://brandonli.me/>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef MEDIA_STORAGE_TESTS_FIXTURES_H
#define MEDIA_STORAGE_TESTS_FIXTURES_H

#include <gtest/gtest.h>

#include "configuration.h"
#include "packet_format.h"
#include "video_encoder.h"

#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <span>
#include <string>
#include <vector>

namespace fixtures {

constexpr std::size_t PATTERN_MULTIPLIER = 131;
constexpr std::size_t PATTERN_OFFSET = 17;
constexpr std::size_t BYTE_MASK = 0xFF;

constexpr std::size_t COUNTING_PERIOD = 251;

constexpr const char* FULL_DEVICE = "/dev/full";
constexpr const char* NO_FULL_DEVICE_MESSAGE = "This platform has no full device to write to!";

constexpr const char* UNMAPPABLE_FILE = "/sys/devices/system/cpu/online";
constexpr const char* NO_UNMAPPABLE_FILE_MESSAGE = "This platform has no file that cannot be memory-mapped!";

constexpr const char* TEMPORARY_FILE_PREFIX = "ms";
constexpr const char* TEMPORARY_FILE_SEPARATOR = "_";

class temporary_file {
public:
  explicit temporary_file(const std::string& extension) {
    const testing::TestInfo* const test = testing::UnitTest::GetInstance()->current_test_info();
    const std::string name = std::string(TEMPORARY_FILE_PREFIX) + TEMPORARY_FILE_SEPARATOR + test->test_suite_name() +
                             TEMPORARY_FILE_SEPARATOR + test->name() + TEMPORARY_FILE_SEPARATOR +
                             std::to_string(next_index()) + extension;
    path_ = std::filesystem::temp_directory_path() / name;
  }

  temporary_file(const temporary_file&) = delete;

  temporary_file& operator=(const temporary_file&) = delete;

  ~temporary_file() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }

  [[nodiscard]] std::string string() const {
    return path_.string();
  }

  [[nodiscard]] const std::filesystem::path& path() const {
    return path_;
  }

private:
  static int next_index() {
    static int index = 0;
    return ++index;
  }

  std::filesystem::path path_;
};

inline std::vector<std::byte> make_pattern(const std::size_t size) {
  std::vector<std::byte> data(size);
  for (std::size_t i = 0; i < size; ++i) {
    data[i] = static_cast<std::byte>((i * PATTERN_MULTIPLIER + PATTERN_OFFSET) & BYTE_MASK);
  }

  return data;
}

inline std::vector<std::byte> make_counting_data(const std::size_t size) {
  std::vector<std::byte> data(size);
  for (std::size_t i = 0; i < size; ++i) {
    data[i] = static_cast<std::byte>(i % COUNTING_PERIOD);
  }

  return data;
}

inline std::vector<std::byte> make_stepped_data(const std::size_t size, const std::size_t step = 1) {
  std::vector<std::byte> data(size);
  for (std::size_t i = 0; i < size; ++i) {
    data[i] = static_cast<std::byte>((i * step) & BYTE_MASK);
  }

  return data;
}

inline file_id_type make_test_file_id() {
  file_id_type file_id{};
  for (std::size_t i = 0; i < file_id.size(); ++i) {
    file_id[i] = static_cast<std::byte>(i);
  }

  return file_id;
}

inline void write_bytes(const std::filesystem::path& path, const std::vector<std::byte>& data) {
  std::ofstream stream(path, std::ios::binary);
  const bool stream_open = stream.is_open();
  ASSERT_TRUE(stream_open);

  stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

template <typename ExceptionType = std::exception> std::string find_error_message(const std::function<void()>& action) {
  try {
    action();
  } catch (const ExceptionType& exception) {
    return exception.what();
  }

  return "";
}

inline std::vector<std::byte> read_bytes(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  const std::vector<char> characters{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
  std::vector<std::byte> data(characters.size());
  for (std::size_t i = 0; i < characters.size(); ++i) {
    data[i] = static_cast<std::byte>(characters[i]);
  }

  return data;
}

inline std::span<const std::byte> packet_span(const packet& packet) {
  return {packet.bytes.data(), packet.bytes.size()};
}

inline packet edit_packet_header(const packet& source, const std::function<void(packet_header&)>& edit) {
  packet edited = source;
  packet_header header = parse_packet(packet_span(source))->header;
  edit(header);

  const std::span<std::byte> bytes(edited.bytes);
  write_packet_header(bytes.first(HEADER_SIZE_V2), header, bytes.subspan(HEADER_SIZE_V2, header.symbol_size),
                      header.hash_algorithm());
  return edited;
}

inline void write_video(const std::string& path, const std::vector<packet>& packets) {
  video_encoder encoder(path);
  encoder.encode_packets(packets);
  encoder.finalize();
}

}

#endif
