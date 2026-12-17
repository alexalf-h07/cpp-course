#include "lablog/lablog.hpp"

namespace lablog {

std::uint32_t fletcher32(std::span<const std::uint8_t> data) noexcept {
  std::uint32_t sum1 = 0;
  std::uint32_t sum2 = 0;

  const std::size_t pairs = data.size() / 2;
  for (std::size_t i = 0; i < pairs; ++i) {
    const std::uint32_t word =
        static_cast<std::uint32_t>(data[2 * i]) |
        (static_cast<std::uint32_t>(data[2 * i + 1]) << 8U);
    sum1 = (sum1 + word) % 65535U;
    sum2 = (sum2 + sum1) % 65535U;
  }

  if ((data.size() % 2) != 0) {
    const std::uint32_t word = static_cast<std::uint32_t>(data.back());
    sum1 = (sum1 + word) % 65535U;
    sum2 = (sum2 + sum1) % 65535U;
  }

  return (sum2 << 16U) | sum1;
}

std::uint32_t fletcher32(const std::string &text) noexcept {
  return fletcher32(std::span<const std::uint8_t>(
      reinterpret_cast<const std::uint8_t *>(text.data()), text.size()));
}

} // namespace lablog
