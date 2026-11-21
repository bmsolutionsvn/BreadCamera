#include <doctest/doctest.h>

#include "io/breadcall_access.h"

using namespace std::chrono_literals;

TEST_CASE("parseReceiverAccess: a 200 with url and token is a grant") {
  auto r = bc::parseReceiverAccess(
      200, R"({"success":true,"roomId":"r1","url":"wss://livekit.example.com/livekit","token":"a.b.c","identity":"breadcamera_1","expiresAt":"2026-11-22T12:00:00Z"})");
  REQUIRE(r.grant.has_value());
  CHECK(r.grant->url == "wss://livekit.example.com/livekit");
  CHECK(r.grant->token == "a.b.c");
  CHECK_FALSE(r.error.has_value());
  CHECK_FALSE(r.terminal);
  CHECK(r.retryAfter == 0s);
}

TEST_CASE("parseReceiverAccess: a 200 without a token is unreachable, not terminal") {
  auto r = bc::parseReceiverAccess(200, R"({"success":true,"url":"wss://x/livekit"})");
  CHECK_FALSE(r.grant.has_value());
  REQUIRE(r.error.has_value());
  CHECK(r.error->code == "breadcall-unreachable");
  CHECK_FALSE(r.terminal);
}

TEST_CASE("parseReceiverAccess: 401 is terminal, 429 waits 60 s") {
  auto wrong = bc::parseReceiverAccess(401, R"({"error":"Wrong room ID or key"})");
  CHECK_FALSE(wrong.grant.has_value());
  REQUIRE(wrong.error.has_value());
  CHECK(wrong.error->code == "breadcall-key");
  CHECK(wrong.terminal);
  CHECK(wrong.error->message == "Wrong room ID or key. Check them in BreadCall room settings.");

  auto busy = bc::parseReceiverAccess(429, R"({"error":"Too many tries. Wait a minute and try again."})");
  CHECK_FALSE(busy.grant.has_value());
  REQUIRE(busy.error.has_value());
  CHECK(busy.error->code == "breadcall-rate");
  CHECK_FALSE(busy.terminal);
  CHECK(busy.retryAfter == 60s);
}

TEST_CASE("parseReceiverAccess: a 500 and a non-JSON body are retryable") {
  auto server = bc::parseReceiverAccess(500, "oops");
  REQUIRE(server.error.has_value());
  CHECK(server.error->code == "breadcall-unreachable");
  CHECK_FALSE(server.terminal);
  CHECK(server.retryAfter == 0s);

  auto notJson = bc::parseReceiverAccess(200, "<html>not json</html>");
  REQUIRE(notJson.error.has_value());
  CHECK(notJson.error->code == "breadcall-unreachable");
  CHECK_FALSE(notJson.terminal);
}