#pragma once
#include <optional>
#include <string_view>

namespace bc {
// The BreadCall guest slot a participant identity names, or nullopt.
// Exactly "guest_1".."guest_8": no guest_0, guest_9, leading zero, padding or
// other prefix (node_*, director_*, breadcamera_* are never guests).
inline std::optional<int> guestSlot(std::string_view identity) {
  constexpr std::string_view kPrefix = "guest_";
  if (identity.size() != kPrefix.size() + 1 || identity.substr(0, kPrefix.size()) != kPrefix) {
    return std::nullopt;
  }
  const char c = identity.back();
  if (c < '1' || c > '8') return std::nullopt;
  return c - '0';
}
}  // namespace bc