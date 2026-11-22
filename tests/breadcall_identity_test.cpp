#include <doctest/doctest.h>

#include <string>

#include "io/breadcall_identity.h"

TEST_CASE("guestSlot ignores everything but guest_1..8") {
  for (int n = 1; n <= 8; ++n) {
    const std::string id = "guest_" + std::to_string(n);
    REQUIRE(bc::guestSlot(id) == n);
  }
  for (const char* id : {"guest_0", "guest_9", "guest_03", "guest_", "guest_1x", "guest_10", "",
                         "node_agent", "node_program", "director_x", "breadcamera_a", "guest", "Guest_1"}) {
    CHECK_FALSE(bc::guestSlot(id).has_value());
  }
}