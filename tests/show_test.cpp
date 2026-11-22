#include <doctest/doctest.h>

#include <nlohmann/json.hpp>

#include "core/secrets.h"
#include "core/show.h"
#include "core/stage_params.h"
#include "core/utf8.h"

namespace {
bc::Show sampleShow() {
  bc::Show s;
  bc::CameraConfig cam;
  cam.id = "cam1";
  cam.name = "Cam 1";
  cam.input.kind = "srt";
  cam.input.params = {{"mode", "listener"}, {"port", 9000}, {"passphrase", "supersecret123"}};
  cam.outputs.push_back({"out1", "ndi", false, true, {{"name", "BreadCamera - Cam 1"}}});
  s.cameras.push_back(cam);
  return s;
}
}  // namespace

TEST_CASE("Secrets: DPAPI round-trip, and garbage is rejected") {
  auto enc = bc::protectSecret("hello world");
  CHECK(enc.find("hello") == std::string::npos);
  CHECK(bc::unprotectSecret(enc) == "hello world");
  CHECK_THROWS(bc::unprotectSecret("not-base64!!"));
}

TEST_CASE("Show: JSON round-trip encrypts secrets on disk") {
  auto s = sampleShow();
  auto j = bc::showToJson(s, bc::SecretMode::Encrypt);
  auto text = j.dump();
  CHECK(text.find("supersecret123") == std::string::npos);
  CHECK(j["cameras"][0]["input"]["params"]["passphrase"].contains("$dpapi"));
  CHECK(bc::showFromJson(j) == s);
}

TEST_CASE("Show: redacted JSON never carries the secret") {
  auto j = bc::showToJson(sampleShow(), bc::SecretMode::Redact);
  CHECK(j["cameras"][0]["input"]["params"]["passphrase"] == nlohmann::json{{"set", true}});
  bc::Show empty = sampleShow();
  empty.cameras[0].input.params["passphrase"] = "";
  auto j2 = bc::showToJson(empty, bc::SecretMode::Redact);
  CHECK(j2["cameras"][0]["input"]["params"]["passphrase"] == nlohmann::json{{"set", false}});
}

TEST_CASE("Show: validation rejects bad files") {
  auto good = bc::showToJson(sampleShow(), bc::SecretMode::Plain);
  auto bad = good;
  bad["schemaVersion"] = 2;
  CHECK_THROWS_AS(bc::showFromJson(bad), bc::ShowError);
  bad = good;
  bad["settings"]["rate"] = "100/1";
  CHECK_THROWS_AS(bc::showFromJson(bad), bc::ShowError);
  bad = good;
  bad["settings"]["holdMs"] = 70000;
  CHECK_THROWS_AS(bc::showFromJson(bad), bc::ShowError);
  bad = good;
  bad["cameras"].push_back(bad["cameras"][0]);  // duplicate id
  CHECK_THROWS_AS(bc::showFromJson(bad), bc::ShowError);
  bad = good;
  bad["cameras"][0]["input"]["params"]["passphrase"] = {{"set", true}};
  CHECK_THROWS_AS(bc::showFromJson(bad), bc::ShowError);
  CHECK_THROWS_AS(bc::showFromJson(nlohmann::json::array()), bc::ShowError);
}

TEST_CASE("Show: outputFromJson reports ShowError, not nlohmann exceptions") {
  nlohmann::json good = {{"id", "out1"}, {"kind", "ndi"}};
  auto o = bc::outputFromJson(good);
  CHECK(o.id == "out1");
  CHECK(o.kind == "ndi");
  CHECK(o.keyed == false);
  CHECK(o.enabled == true);
  CHECK(o.params == nlohmann::json::object());

  nlohmann::json badKeyed = good;
  badKeyed["keyed"] = "no";
  CHECK_THROWS_AS(bc::outputFromJson(badKeyed), bc::ShowError);

  nlohmann::json badEnabled = good;
  badEnabled["enabled"] = "yes";
  CHECK_THROWS_AS(bc::outputFromJson(badEnabled), bc::ShowError);
}

TEST_CASE("Show: a Clean up camera loads as Enhance at Same size") {
  // Review Focus 1: the typical 1080p webcam show, written before Enhance existed.
  auto cam = bc::cameraFromJson(nlohmann::json::parse(R"({"id": "a", "name": "A",
      "input": {"kind": "srt", "params": {"url": "srt://x"}},
      "stages": {"cleanup": {"enabled": true}}})"));
  CHECK_FALSE(cam.stages.contains("cleanup"));
  CHECK(cam.stages["upscale"]["target"] == "native");
  CHECK(cam.stages["upscale"]["enabled"] == true);
  CHECK(cam.stages["upscale"]["quality"] == "high");
}

TEST_CASE("Show: Clean up and Upscale together load as the Upscale settings") {
  // Review Focus 2: the old show keeps Enhance's own settings and loses Clean up.
  auto cam = bc::cameraFromJson(nlohmann::json::parse(R"({"id": "a", "name": "A",
      "input": {"kind": "srt", "params": {"url": "srt://x"}},
      "stages": {"cleanup": {"enabled": true}, "upscale": {"enabled": false, "target": "720"}}})"));
  CHECK_FALSE(cam.stages.contains("cleanup"));
  CHECK(cam.stages["upscale"] ==
        bc::normalizeStageParams("upscale", {{"enabled", false}, {"target", "720"}}));
}

TEST_CASE("Show: BreadCall room sources round-trip and their key is a secret") {
  bc::Show s;
  bc::BreadCallRoomSource r;
  r.id = "room1234";
  r.name = "Studio";
  r.room = "morning-x7";
  r.key = "abcd-efgh";
  r.deviceId = "device01";
  s.breadcallRooms.push_back(r);

  auto enc = bc::showToJson(s, bc::SecretMode::Encrypt);
  CHECK(enc["breadcallRooms"][0]["key"].contains("$dpapi"));
  CHECK(enc.dump().find("abcd-efgh") == std::string::npos);
  CHECK(bc::showFromJson(enc) == s);

  auto red = bc::showToJson(s, bc::SecretMode::Redact);
  CHECK(red["breadcallRooms"][0]["key"] == nlohmann::json{{"set", true}});
  CHECK(red.dump().find("abcd-efgh") == std::string::npos);
}

TEST_CASE("Show: an old show file without breadcallRooms loads with none") {
  auto j = nlohmann::json::parse(R"({"schemaVersion":1,"cameras":[]})");
  CHECK(bc::showFromJson(j).breadcallRooms.empty());
}

TEST_CASE("Show: newId gives 8 lowercase hex chars and differs") {
  auto a = bc::newId(), b = bc::newId();
  CHECK(a.size() == 8);
  CHECK(a.find_first_not_of("0123456789abcdef") == std::string::npos);
  CHECK(a != b);
}

TEST_CASE("Show: output rate round-trips, and old files load with defaults") {
  auto s = sampleShow();
  s.cameras[0].outputs[0].halfRate = true;
  auto j = bc::showToJson(s, bc::SecretMode::Plain);
  CHECK_FALSE(j["settings"].contains("resolution"));  // a show has no resolution any more
  CHECK(j["cameras"][0]["outputs"][0]["format"] == nlohmann::json{{"halfRate", true}});
  CHECK(bc::showFromJson(j) == s);

  j["cameras"][0]["outputs"][0].erase("format");
  auto old = bc::showFromJson(j);
  CHECK_FALSE(old.cameras[0].outputs[0].halfRate);
}

TEST_CASE("a legacy show resolution is ignored on load") {
  auto j = nlohmann::json::parse(
      R"({"schemaVersion":1,"settings":{"rate":"60/1","resolution":"3840x2160"},
          "cameras":[]})");
  bc::Show s = bc::showFromJson(j);  // must not throw: the legacy resolution is ignored
  CHECK(s.settings.rate == bc::Rate{60, 1});
}

TEST_CASE("a show file with a legacy per-output size still loads at the frame size") {
  auto j = nlohmann::json::parse(R"({
    "schemaVersion": 1,
    "settings": {"rate": "60/1", "resolution": "1920x1080"},
    "cameras": [{"id": "a", "name": "A",
      "input": {"kind": "srt", "params": {"url": "srt://x"}},
      "outputs": [{"id": "o", "kind": "srt", "params": {},
                   "format": {"width": 800, "height": 600, "halfRate": true}}]}]})");
  bc::Show s = bc::showFromJson(j);  // must not throw: the size is ignored, not an error
  REQUIRE(s.cameras.size() == 1);
  REQUIRE(s.cameras[0].outputs.size() == 1);
  CHECK(s.cameras[0].outputs[0].halfRate);  // the rate is kept; the size is gone
}

TEST_CASE("Show: a legacy output size is ignored") {
  auto j = bc::showToJson(sampleShow(), bc::SecretMode::Plain);
  // A legacy per-output size is ignored, not an error (one frame size per camera).
  j["cameras"][0]["outputs"][0]["format"] = {{"width", 800}, {"height", 600}, {"halfRate", false}};
  CHECK_NOTHROW(bc::showFromJson(j));
}

TEST_CASE("Show: Unicode names survive the file unchanged") {
  auto s = sampleShow();
  s.cameras[0].name = "Sân khấu trái – Cam 2 📷";
  auto back = bc::showFromJson(nlohmann::json::parse(bc::showToJson(s, bc::SecretMode::Plain).dump()));
  CHECK(back.cameras[0].name == "Sân khấu trái – Cam 2 📷");
  CHECK(bc::toUtf8(bc::toWide(back.cameras[0].name)) == back.cameras[0].name);
  CHECK(bc::utf8Length("Sân khấu") == 8);
}

TEST_CASE("Show: stages round-trip and are validated on load") {
  bc::Show s;
  bc::CameraConfig cam;
  cam.id = "cam1";
  cam.name = "Cam";
  cam.stages = {{"matte", bc::normalizeStageParams("matte", {{"enabled", true}})}};
  s.cameras.push_back(cam);
  auto j = bc::showToJson(s, bc::SecretMode::Plain);
  CHECK(bc::showFromJson(j) == s);
  j["cameras"][0]["stages"]["matte"]["choke"] = 99;
  CHECK_THROWS_AS(bc::showFromJson(j), bc::ShowError);
  j["cameras"][0]["stages"] = {{"teleport", nlohmann::json::object()}};
  CHECK_THROWS_AS(bc::showFromJson(j), bc::ShowError);
  auto old = bc::showToJson(s, bc::SecretMode::Plain);
  old["cameras"][0].erase("stages");  // an M1 show file
  CHECK(bc::showFromJson(old).cameras[0].stages == nlohmann::json::object());
}
