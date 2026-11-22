#pragma once
// Fake seams for the BreadCall hub tests: a room client whose callbacks the test
// can feed, the exchange result, and a slot listener that records.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "io/breadcall_hub.h"

namespace bc::test {

// The callbacks the hub registered on its room client, plus a way to feed them.
struct FakeRoom {
  std::mutex m;
  std::condition_variable cv;
  bool ready = false;
  std::function<void(lkc::VideoSample)> video;
  std::function<void(lkc::AudioSample)> audio;
  std::function<void(SignalState, std::optional<ErrorInfo>)> state;
  std::function<void(std::vector<std::string>)> participants;

  void checkReady() {
    if (video && audio && state && participants) {
      ready = true;
      cv.notify_all();
    }
  }
  bool waitReady(std::chrono::milliseconds t) {
    std::unique_lock l(m);
    return cv.wait_for(l, t, [&] { return ready; });
  }
  void pushVideo(lkc::VideoSample s) {
    std::function<void(lkc::VideoSample)> fn;
    {
      std::lock_guard l(m);
      fn = video;
    }
    if (fn) fn(std::move(s));
  }
  void pushParticipants(std::vector<std::string> ids) {
    std::function<void(std::vector<std::string>)> fn;
    {
      std::lock_guard l(m);
      fn = participants;
    }
    if (fn) fn(std::move(ids));
  }
  void pushState(SignalState s, std::optional<ErrorInfo> e) {
    std::function<void(SignalState, std::optional<ErrorInfo>)> fn;
    {
      std::lock_guard l(m);
      fn = state;
    }
    if (fn) fn(s, std::move(e));
  }
};

struct FakeClient final : RoomClient {
  std::shared_ptr<FakeRoom> room;
  explicit FakeClient(std::shared_ptr<FakeRoom> r) : room(std::move(r)) {}
  void onVideo(std::function<void(lkc::VideoSample)> cb) override {
    std::lock_guard l(room->m);
    room->video = std::move(cb);
    room->checkReady();
  }
  void onAudio(std::function<void(lkc::AudioSample)> cb) override {
    std::lock_guard l(room->m);
    room->audio = std::move(cb);
    room->checkReady();
  }
  void onState(std::function<void(SignalState, std::optional<ErrorInfo>)> cb) override {
    std::lock_guard l(room->m);
    room->state = std::move(cb);
    room->checkReady();
  }
  void onParticipants(std::function<void(std::vector<std::string>)> cb) override {
    std::lock_guard l(room->m);
    room->participants = std::move(cb);
    room->checkReady();
  }
};

struct RecordingSlot final : SlotListener {
  std::mutex m;
  std::condition_variable cv;
  std::vector<std::string> videoIdentities;
  std::vector<ErrorInfo> errors;
  std::vector<bool> roster;
  std::atomic<size_t> videos{0};
  void onVideo(lkc::VideoSample s) override {
    std::lock_guard l(m);
    videoIdentities.push_back(s.identity);
    videos.store(videoIdentities.size());
    cv.notify_all();
  }
  void onAudio(lkc::AudioSample) override {}
  void onState(SignalState, std::optional<ErrorInfo> e) override {
    std::lock_guard l(m);
    if (e) errors.push_back(*e);
    cv.notify_all();
  }
  void onRoster(bool present) override {
    std::lock_guard l(m);
    roster.push_back(present);
    cv.notify_all();
  }
  bool waitFor(const std::function<bool()>& pred, std::chrono::milliseconds t) {
    std::unique_lock l(m);
    return cv.wait_for(l, t, pred);
  }
  size_t videoCount() { return videos.load(); }
};

// A fake exchange + client factory wired to one FakeRoom, counting both.
struct FakeRooms {
  std::shared_ptr<FakeRoom> room = std::make_shared<FakeRoom>();
  std::atomic<int> clients{0};
  std::atomic<int> exchanges{0};
  std::mutex wm;
  std::vector<std::chrono::milliseconds> waits;
  AccessResult nextResult;

  FakeRooms() {
    AccessResult ok;
    ok.grant = ReceiverGrant{"wss://livekit.example.com", "a.b.c"};
    nextResult = ok;
  }

  BreadCallHub::Exchange exchange() {
    return [this](const BreadCallRoomSource&) {
      ++exchanges;
      return nextResult;
    };
  }
  BreadCallHub::ClientFactory factory() {
    return [this](const ReceiverGrant&) -> std::unique_ptr<RoomClient> {
      ++clients;
      return std::make_unique<FakeClient>(room);
    };
  }
  BreadCallHub::Wait stopAfterFirstWait() {
    return [this](std::chrono::milliseconds ms) {
      {
        std::lock_guard l(wm);
        waits.push_back(ms);
      }
      return false;  // stop after the first wait
    };
  }
};

}  // namespace bc::test