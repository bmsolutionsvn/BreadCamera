#pragma once
#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "core/signal_state.h"

namespace bc {
// A receiver token traded for a room's key: the LiveKit URL (absolute wss://)
// and the subscribe-only token.
struct ReceiverGrant {
  std::string url;
  std::string token;
};

// The outcome of POST /api/rooms/{room}/receiver-access. Exactly one of grant and
// error is set. terminal means retrying with the same key cannot succeed (401);
// retryAfter is how long to wait first (429).
struct AccessResult {
  std::optional<ReceiverGrant> grant;
  std::optional<ErrorInfo> error;
  bool terminal = false;
  std::chrono::seconds retryAfter{0};
};

// Pure: the HTTP status and body turned into a grant or an error. This is what
// the hub and the router share, so it is unit-tested without a server.
AccessResult parseReceiverAccess(int httpStatus, std::string_view body);

// One blocking POST over WinHTTP (10 s timeouts, TLS validation on). Never
// called from an lkc callback.
AccessResult requestReceiverAccess(const std::string& server, const std::string& room,
                                   const std::string& key, const std::string& deviceId);
}  // namespace bc