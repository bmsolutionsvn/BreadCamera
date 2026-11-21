#include "io/breadcall_access.h"

#include <windows.h>
#include <winhttp.h>

#include <cctype>

#include <nlohmann/json.hpp>

#include "core/utf8.h"

namespace bc {
namespace {
using nlohmann::json;

constexpr const char* kWrongKey = "Wrong room ID or key. Check them in BreadCall room settings.";
constexpr const char* kRate = "Too many tries. Wait a minute and try again.";

AccessResult fail(const char* code, std::string message, bool terminal = false) {
  AccessResult r;
  r.error = ErrorInfo{code, std::move(message)};
  r.terminal = terminal;
  return r;
}

std::string bodyError(std::string_view body, const char* fallback) {
  try {
    const auto j = json::parse(body);
    if (j.is_object() && j.contains("error") && j["error"].is_string()) {
      const auto msg = j["error"].get<std::string>();
      if (!msg.empty()) return msg;
    }
  } catch (const json::exception&) {
  }
  return fallback;
}

std::wstring widen(std::string_view s) { return toWide(s); }
}  // namespace

AccessResult parseReceiverAccess(int httpStatus, std::string_view body) {
  if (httpStatus == 401) return fail("breadcall-key", kWrongKey, true);
  if (httpStatus == 429) {
    auto r = fail("breadcall-rate", bodyError(body, kRate));
    r.retryAfter = std::chrono::seconds(60);
    return r;
  }
  if (httpStatus < 200 || httpStatus > 299) {
    return fail("breadcall-unreachable",
                "BreadCall answered HTTP " + std::to_string(httpStatus) + ": " + bodyError(body, "no details"));
  }
  try {
    const auto j = json::parse(body);
    if (!j.is_object()) return fail("breadcall-unreachable", "BreadCall returned no receiver token");
    std::string url;
    if (j.contains("url") && j["url"].is_string()) url = j["url"].get<std::string>();
    else if (j.contains("livekitUrl") && j["livekitUrl"].is_string()) url = j["livekitUrl"].get<std::string>();
    std::string token;
    if (j.contains("token") && j["token"].is_string()) token = j["token"].get<std::string>();
    if (url.empty() || token.empty()) return fail("breadcall-unreachable", "BreadCall returned no receiver token");
    AccessResult r;
    r.grant = ReceiverGrant{std::move(url), std::move(token)};
    return r;
  } catch (const json::exception&) {
    return fail("breadcall-unreachable", "BreadCall returned an unreadable answer");
  }
}

namespace {
// RFC 3986 percent-encoding for the room path segment. Everything but an
// unreserved character is escaped, so a room id with a slash cannot change the route.
std::string encodePathSegment(std::string_view s) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0x0f]);
    }
  }
  return out;
}

struct InternetHandle {
  HINTERNET h = nullptr;
  ~InternetHandle() {
    if (h) WinHttpCloseHandle(h);
  }
};
}  // namespace

AccessResult requestReceiverAccess(const std::string& server, const std::string& room, const std::string& key,
                                   const std::string& deviceId) {
  std::string base = server;
  while (!base.empty() && base.back() == '/') base.pop_back();
  const auto schemeEnd = base.find("://");
  if (schemeEnd == std::string::npos) return fail("breadcall-unreachable", "the BreadCall server url is unusable: " + server);
  const std::string scheme = base.substr(0, schemeEnd);
  const bool tls = scheme == "https";
  if (!tls && scheme != "http") {
    return fail("breadcall-unreachable", "the BreadCall server url must start with https://");
  }
  const std::string rest = base.substr(schemeEnd + 3);
  const auto pathStart = rest.find('/');
  std::string host = rest.substr(0, pathStart);
  std::string prefix = pathStart == std::string::npos ? std::string() : rest.substr(pathStart);
  if (host.empty()) return fail("breadcall-unreachable", "the BreadCall server url has no host: " + server);
  INTERNET_PORT port = tls ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
  if (const auto colon = host.rfind(':'); colon != std::string::npos) {
    try {
      port = static_cast<INTERNET_PORT>(std::stoi(host.substr(colon + 1)));
      host = host.substr(0, colon);
    } catch (const std::exception&) {
      return fail("breadcall-unreachable", "the BreadCall server url has no usable port: " + server);
    }
  }
  const std::string path = prefix + "/api/rooms/" + encodePathSegment(room) + "/receiver-access";
  const std::string requestBody = json{{"key", key}, {"deviceId", deviceId}}.dump();

  InternetHandle session{WinHttpOpen(L"BreadCamera/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0)};
  if (!session.h) return fail("breadcall-unreachable", "WinHTTP could not start");
  WinHttpSetTimeouts(session.h, 10000, 10000, 10000, 10000);
  InternetHandle connection{WinHttpConnect(session.h, widen(host).c_str(), port, 0)};
  if (!connection.h) return fail("breadcall-unreachable", "cannot connect to " + host);
  InternetHandle request{WinHttpOpenRequest(connection.h, L"POST", widen(path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, tls ? WINHTTP_FLAG_SECURE : 0)};
  if (!request.h) return fail("breadcall-unreachable", "cannot build the BreadCall request");
  const wchar_t* headers = L"Content-Type: application/json\r\n";
  if (!WinHttpSendRequest(request.h, headers, static_cast<DWORD>(-1), const_cast<char*>(requestBody.data()),
                          static_cast<DWORD>(requestBody.size()), static_cast<DWORD>(requestBody.size()), 0)) {
    return fail("breadcall-unreachable", "BreadCall could not be reached at " + base);
  }
  if (!WinHttpReceiveResponse(request.h, nullptr)) {
    return fail("breadcall-unreachable", "BreadCall did not answer at " + base);
  }
  DWORD status = 0;
  DWORD statusSize = sizeof(status);
  if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                           &status, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
    return fail("breadcall-unreachable", "BreadCall answered without a status");
  }
  std::string body;
  for (;;) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request.h, &available) || available == 0) break;
    std::string chunk(available, '\0');
    DWORD read = 0;
    if (!WinHttpReadData(request.h, chunk.data(), available, &read)) break;
    chunk.resize(read);
    body += chunk;
    if (body.size() > 65536) break;
  }
  return parseReceiverAccess(static_cast<int>(status), body);
}
}  // namespace bc