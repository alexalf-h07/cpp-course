#define TEST_HARNESS_MAIN
#include "lablog/lablog.hpp"
#include "test_harness.hpp"

#include <array>
#include <cstdint>

TEST_CASE("fletcher32_standard_vectors") {
  // RFC-векторы Fletcher-32 (16-битные слова LE, §4.5 для C = 1)
  CHECK(lablog::fletcher32("abcde") == 0xF04FC729U);
  CHECK(lablog::fletcher32("abcdef") == 0x56502D2AU);
  CHECK(lablog::fletcher32("abcdefgh") == 0xEBE19591U);
  CHECK(lablog::fletcher32("") == 0x00000000U);
}

TEST_CASE("fletcher32_control_sequences_payloads") {
  // Payload КП-1: record("t1", "42") -> 13 байт
  const std::array<std::uint8_t, 13> kp1_payload = {0x01, 0x02, 0x00, 0x00, 0x00, 0x74, 0x31,
                                                    0x02, 0x00, 0x00, 0x00, 0x34, 0x32};
  CHECK(lablog::fletcher32(kp1_payload) == 0xC2FFAC64U);

  // Payload КП-2 (запись 2): erase("t1") -> 7 байт
  const std::array<std::uint8_t, 7> kp2_payload = {0x02, 0x02, 0x00, 0x00, 0x00, 0x74, 0x31};
  CHECK(lablog::fletcher32(kp2_payload) == 0xF0397633U);
}
