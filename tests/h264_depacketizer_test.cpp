#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "io/lkc/h264_depacketizer.h"

namespace {
std::vector<uint8_t> bytes(std::initializer_list<int> v) {
  std::vector<uint8_t> out;
  for (int b : v) out.push_back(static_cast<uint8_t>(b));
  return out;
}
}  // namespace

TEST_CASE("H264Depacketizer: two publishers' FU-A fragments never mix") {
  bc::lkc::H264Depacketizer d;
  // A: NAL 5 (IDR), indicator 0x7c; B: NAL 1, indicator 0x5c.
  CHECK(d.feed("a", bytes({0x7c, 0x85, 0xaa, 0xaa}).data(), 4).empty());
  CHECK(d.feed("b", bytes({0x5c, 0x81, 0xcc}).data(), 3).empty());
  const auto a = d.feed("a", bytes({0x7c, 0x45, 0xbb}).data(), 3);
  const auto b = d.feed("b", bytes({0x5c, 0x41, 0xdd}).data(), 3);
  CHECK(a == bytes({0, 0, 0, 1, 0x65, 0xaa, 0xaa, 0xbb}));
  CHECK(b == bytes({0, 0, 0, 1, 0x41, 0xcc, 0xdd}));
}

TEST_CASE("H264Depacketizer: a single NAL and a STAP-A become access units") {
  bc::lkc::H264Depacketizer d;
  const auto one = d.feed("a", bytes({0x65, 1, 2}).data(), 3);
  CHECK(one == bytes({0, 0, 0, 1, 0x65, 1, 2}));
  // STAP-A: indicator 0x78, two NALs (2 bytes and 1 byte).
  const auto stap = d.feed("a", bytes({0x78, 0x00, 0x02, 0x41, 0x09, 0x00, 0x01, 0x42}).data(), 8);
  CHECK(stap == bytes({0, 0, 0, 1, 0x41, 0x09, 0, 0, 0, 1, 0x42}));
}