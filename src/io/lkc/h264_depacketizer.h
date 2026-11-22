#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace bc::lkc {
// Reassembles H.264 RTP payloads (single NAL unit, STAP-A, FU-A) into Annex-B
// access units. The fragment buffer is per publisher (mid): a room client with
// no participant filter receives every guest at once, and two guests' FU-A
// fragments must never share one partial access unit.
class H264Depacketizer {
 public:
  // Returns the completed access unit, or an empty vector while a fragmented
  // unit is still incomplete.
  std::vector<uint8_t> feed(const std::string& mid, const uint8_t* payload, size_t len);
  void erase(const std::string& mid) { fragments_.erase(mid); }

 private:
  std::map<std::string, std::vector<uint8_t>> fragments_;
};
}  // namespace bc::lkc