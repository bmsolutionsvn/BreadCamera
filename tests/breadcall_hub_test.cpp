// The BreadCall room hub: one room client, fans samples out by publisher identity.
#define DOCTEST_CONFIG_DOUBLE_STRINGIFY
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "io/breadcall_hub.h"
#include "support/fake_breadcall.h"

using namespace std::chrono_literals;
using bc::test::FakeRooms;
using bc::test::RecordingSlot;

namespace {
bc::BreadCallRoomSource source() {
  bc::BreadCallRoomSource s;
  s.id = "room0001";
  s.name = "Studio";
  s.room = "morning-x7";
  s.key = "abcd-efgh";
  s.deviceId = "device01";
  return s;
}
}  // namespace

TEST_CASE("BreadCallHub: one client serves every slot and samples go by identity") {
  FakeRooms f;
  bc::BreadCallHub hub(source(), f.exchange(), f.factory(), f.stopAfterFirstWait());
  RecordingSlot s1, s2, s3;
  hub.attach(1, &s1);
  hub.attach(2, &s2);
  hub.attach(3, &s3);
  hub.start();
  REQUIRE(f.room->waitReady(3000ms));

  bc::lkc::VideoSample v;
  v.identity = "guest_2";
  v.annexB = {1, 2, 3};
  f.room->pushVideo(v);
  REQUIRE(s2.waitFor([&] { return s2.videoCount() == 1; }, 2000ms));
  CHECK(s1.videoCount() == 0);
  CHECK(s3.videoCount() == 0);

  // The return feed and directors never reach a slot.
  v.identity = "node_agent";
  f.room->pushVideo(v);
  v.identity = "director_x";
  f.room->pushVideo(v);
  // A second guest_2 sample proves the two above were processed (queued behind them).
  v.identity = "guest_2";
  f.room->pushVideo(v);
  REQUIRE(s2.waitFor([&] { return s2.videoCount() == 2; }, 2000ms));
  CHECK(s1.videoCount() == 0);
  CHECK(s3.videoCount() == 0);
  CHECK(f.clients.load() == 1);
  hub.stop();
}

TEST_CASE("BreadCallHub: a roster change reaches the sink and every attached slot") {
  FakeRooms f;
  bc::BreadCallHub hub(source(), f.exchange(), f.factory(), f.stopAfterFirstWait());
  std::mutex rm;
  std::condition_variable rcv;
  std::vector<int> lastSlots;
  hub.onRoster([&](std::vector<int> slots) {
    std::lock_guard l(rm);
    lastSlots = std::move(slots);
    rcv.notify_all();
  });
  RecordingSlot s1;
  hub.attach(1, &s1);
  hub.start();
  REQUIRE(f.room->waitReady(3000ms));
  f.room->pushParticipants({"guest_3", "node_agent", "guest_1", "director_x"});
  {
    std::unique_lock l(rm);
    REQUIRE(rcv.wait_for(l, 2000ms, [&] { return lastSlots.size() == 2; }));
    CHECK(lastSlots == std::vector<int>{1, 3});
  }
  REQUIRE(s1.waitFor([&] { return !s1.roster.empty() && s1.roster.back(); }, 2000ms));
  hub.stop();
}

TEST_CASE("BreadCallHub: the roster sink may detach a slot") {
  // A detach must never wait for a slot the roster hop itself marked busy: the
  // router removes a camera from inside this sink (Engine::apply -> ~BreadCallInput).
  FakeRooms f;
  bc::BreadCallHub hub(source(), f.exchange(), f.factory(), f.stopAfterFirstWait());
  RecordingSlot slot;
  std::atomic<bool> done{false};
  hub.attach(1, &slot);
  hub.onRoster([&](std::vector<int>) {
    hub.detach(1, &slot);
    done = true;
  });
  hub.start();
  REQUIRE(f.room->waitReady(3000ms));
  f.room->pushParticipants({"guest_1"});
  for (int i = 0; i < 100 && !done.load(); ++i) std::this_thread::sleep_for(20ms);
  CHECK(done.load());
  hub.stop();
}

TEST_CASE("BreadCallHub: a 401 is terminal and no second exchange happens until the key changes") {
  FakeRooms f;
  bc::AccessResult wrong;
  wrong.error = bc::ErrorInfo{"breadcall-key", "Wrong room ID or key. Check them in BreadCall room settings."};
  wrong.terminal = true;
  f.nextResult = wrong;
  bc::BreadCallHub hub(source(), f.exchange(), f.factory(), f.stopAfterFirstWait());
  RecordingSlot s1, s2;
  hub.attach(1, &s1);
  hub.attach(2, &s2);
  hub.start();
  REQUIRE(s1.waitFor([&] { return !s1.errors.empty(); }, 3000ms));
  CHECK(s1.errors.back().code == "breadcall-key");
  REQUIRE(s2.waitFor([&] { return !s2.errors.empty(); }, 3000ms));
  CHECK(s2.errors.back().code == "breadcall-key");
  std::this_thread::sleep_for(150ms);
  CHECK(f.exchanges.load() == 1);
  CHECK(f.clients.load() == 0);

  // A new key retries: the exchange succeeds and the client is made.
  bc::AccessResult ok;
  ok.grant = bc::ReceiverGrant{"wss://livekit.example.com", "d.e.f"};
  f.nextResult = ok;
  auto changed = source();
  changed.key = "new-key";
  hub.updateSource(changed);
  REQUIRE(f.room->waitReady(3000ms));
  CHECK(f.exchanges.load() == 2);
  CHECK(f.clients.load() == 1);
  hub.stop();
}

TEST_CASE("BreadCallHub: a 429 asks for a 60 s wait before retrying") {
  FakeRooms f;
  bc::AccessResult busy;
  busy.error = bc::ErrorInfo{"breadcall-rate", "Too many tries. Wait a minute and try again."};
  busy.retryAfter = 60s;
  f.nextResult = busy;
  bc::BreadCallHub hub(source(), f.exchange(), f.factory(), f.stopAfterFirstWait());
  hub.start();
  for (int i = 0; i < 100; ++i) {
    {
      std::lock_guard l(f.wm);
      if (!f.waits.empty()) break;
    }
    std::this_thread::sleep_for(20ms);
  }
  std::lock_guard l(f.wm);
  REQUIRE(f.waits.size() == 1);
  CHECK(f.waits[0] == 60s);
  hub.stop();
}