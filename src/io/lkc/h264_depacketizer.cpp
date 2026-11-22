#include "io/lkc/h264_depacketizer.h"

namespace bc::lkc {
std::vector<uint8_t> H264Depacketizer::feed(const std::string& mid, const uint8_t* pay, size_t len) {
  std::vector<uint8_t> out;
  if (len < 1) return out;
  const int nal = pay[0] & 0x1f;
  if (nal >= 1 && nal <= 23) {  // single NAL unit
    out = {0, 0, 0, 1};
    out.insert(out.end(), pay, pay + len);
  } else if (nal == 24) {  // STAP-A
    size_t i = 1;
    while (i + 2 <= len) {
      const size_t nalLen = (pay[i] << 8) | pay[i + 1];
      i += 2;
      if (i + nalLen > len) break;
      out.insert(out.end(), {0, 0, 0, 1});
      out.insert(out.end(), pay + i, pay + i + nalLen);
      i += nalLen;
    }
  } else if (nal == 28) {  // FU-A
    if (len < 2) return out;
    const bool start = pay[1] & 0x80;
    const bool end = pay[1] & 0x40;
    const uint8_t type = pay[1] & 0x1f;
    auto& fu = fragments_[mid];
    if (start) {
      fu = {0, 0, 0, 1};
      fu.push_back(static_cast<uint8_t>((pay[0] & 0xe0) | type));
    }
    fu.insert(fu.end(), pay + 2, pay + len);
    if (end && !fu.empty()) {
      out = std::move(fu);
      fu.clear();
    }
  }
  return out;
}
}  // namespace bc::lkc
