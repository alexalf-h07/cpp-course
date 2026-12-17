#include "wavebench/wavebench.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <fstream>

namespace wavebench {

namespace {

constexpr std::array<char, 4> kSnapMagic = {'W', 'B', 'C', 'H'};
constexpr std::uint32_t kSnapVersion = 1;

void write_u32_le(std::ostream &out, std::uint32_t v) {
  const char bytes[4] = {
      static_cast<char>(v & 0xFFU),
      static_cast<char>((v >> 8U) & 0xFFU),
      static_cast<char>((v >> 16U) & 0xFFU),
      static_cast<char>((v >> 24U) & 0xFFU),
  };
  out.write(bytes, 4);
}

std::uint32_t read_u32_le(std::istream &in) {
  unsigned char b[4]{};
  in.read(reinterpret_cast<char *>(b), 4);
  if (!in || in.gcount() != 4) {
    throw error("snapshot file truncated while reading u32 header field");
  }
  return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8U) |
         (static_cast<std::uint32_t>(b[2]) << 16U) | (static_cast<std::uint32_t>(b[3]) << 24U);
}

void write_f64_le(std::ostream &out, double d) {
  const std::uint64_t bits = std::bit_cast<std::uint64_t>(d);
  char bytes[8];
  for (int k = 0; k < 8; ++k) {
    bytes[k] = static_cast<char>((bits >> (8 * k)) & 0xFFULL);
  }
  out.write(bytes, 8);
}

double read_f64_le(std::istream &in) {
  unsigned char b[8]{};
  in.read(reinterpret_cast<char *>(b), 8);
  if (!in || in.gcount() != 8) {
    throw error("snapshot file truncated while reading double payload");
  }
  std::uint64_t bits = 0;
  for (int k = 0; k < 8; ++k) {
    bits |= (static_cast<std::uint64_t>(b[k]) << (8 * k));
  }
  return std::bit_cast<double>(bits);
}

} // namespace

namespace detail {

void write_snapshot_file(const std::filesystem::path &file, std::uint32_t width,
                         std::uint32_t height, std::uint32_t step,
                         const std::vector<double> &values) {
  if (!file.parent_path().empty()) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
  }

  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  if (!out) {
    throw error("failed to open snapshot file for writing: " + file.string());
  }

  out.write(kSnapMagic.data(), 4);
  write_u32_le(out, kSnapVersion);
  write_u32_le(out, width);
  write_u32_le(out, height);
  write_u32_le(out, step);

  for (double val : values) {
    write_f64_le(out, val);
  }

  if (!out) {
    throw error("failed to flush snapshot file: " + file.string());
  }
}

} // namespace detail

snapshot_data load_snapshot(const std::filesystem::path &file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    throw error("failed to open snapshot file for reading: " + file.string());
  }

  char magic[4]{};
  in.read(magic, 4);
  if (!in || in.gcount() != 4 || magic[0] != kSnapMagic[0] || magic[1] != kSnapMagic[1] ||
      magic[2] != kSnapMagic[2] || magic[3] != kSnapMagic[3]) {
    throw error("invalid snapshot magic header in: " + file.string());
  }

  snapshot_data data;
  data.version = read_u32_le(in);
  if (data.version != kSnapVersion) {
    throw error("unsupported snapshot version: " + std::to_string(data.version));
  }

  data.width = read_u32_le(in);
  data.height = read_u32_le(in);
  data.step = read_u32_le(in);

  const std::size_t count =
      static_cast<std::size_t>(data.width) * static_cast<std::size_t>(data.height);
  data.values.resize(count);
  for (std::size_t idx = 0; idx < count; ++idx) {
    data.values[idx] = read_f64_le(in);
  }

  // ѕровер€ем отсутствие лишних хвостов
  if (in.peek() != std::ifstream::traits_type::eof()) {
    throw error("unexpected trailing bytes in snapshot file: " + file.string());
  }

  return data;
}

} // namespace wavebench