#pragma once
#include <array>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/rate.h"

namespace bc {
struct InputConfig {
  std::string kind = "srt";
  nlohmann::json params = nlohmann::json::object();
  bool operator==(const InputConfig&) const = default;
};

struct OutputConfig {
  std::string id;
  std::string kind;  // "ndi" | "fullscreen" in M1
  bool keyed = false;
  bool enabled = true;
  nlohmann::json params = nlohmann::json::object();
  bool halfRate = false;   // every second tick
  bool operator==(const OutputConfig&) const = default;
};

struct CameraConfig {
  std::string id;
  std::string name;
  InputConfig input;
  std::vector<OutputConfig> outputs;
  nlohmann::json stages = nlohmann::json::object();
  bool operator==(const CameraConfig&) const = default;
};

struct ShowSettings {
  Rate rate{60, 1};
  int holdMs = 5000;
  std::string slatePath;  // empty = built-in slate
  std::string matteEngine = "auto";  // auto | maxine | directml | cpu (Background removal engine)
  bool operator==(const ShowSettings&) const = default;
};

// A BreadCall room the operator added with its room ID and receiver key (spec: BreadCamera
// access (receiver key)). One room source owns one receiver connection; its guest slots are
// cameras with input kind "breadcall" and params {roomSource: id, slot: N}.
struct BreadCallRoomSource {
  std::string id;          // newId()
  std::string name;        // shown in camera names; default = room
  std::string server = "https://call.bmsolutions.vn";
  std::string room;        // BreadCall room id or slug
  std::string key;         // secret
  std::string deviceId;    // random, stable for this source
  bool operator==(const BreadCallRoomSource&) const = default;
};

struct Show {
  static constexpr int kSchemaVersion = 1;
  ShowSettings settings;
  std::vector<CameraConfig> cameras;
  std::vector<BreadCallRoomSource> breadcallRooms;
  CameraConfig* findCamera(std::string_view id);
  const CameraConfig* findCamera(std::string_view id) const;
  bool operator==(const Show&) const = default;
};

class ShowError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

inline constexpr std::array<std::string_view, 2> kSecretKeys{"passphrase", "key"};

enum class SecretMode { Encrypt, Redact, Plain };

nlohmann::json showToJson(const Show& show, SecretMode mode);
Show showFromJson(const nlohmann::json& j);  // throws ShowError
nlohmann::json cameraToJson(const CameraConfig& cam, SecretMode mode);
CameraConfig cameraFromJson(const nlohmann::json& j);  // throws ShowError
nlohmann::json outputToJson(const OutputConfig& out);
OutputConfig outputFromJson(const nlohmann::json& j);  // throws ShowError
std::string newId();
}  // namespace bc
