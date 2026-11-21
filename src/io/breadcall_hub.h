#pragma once
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/show.h"
#include "core/signal_state.h"
#include "io/breadcall_access.h"
#include "io/lkc/lkc.h"

namespace bc {
// One slot camera's window onto a room. The hub calls these on its own worker,
// never on the lkc worker, and never while holding the hub lock.
class SlotListener {
 public:
  virtual ~SlotListener() = default;
  virtual void onVideo(lkc::VideoSample) = 0;
  virtual void onAudio(lkc::AudioSample) = 0;
  virtual void onState(SignalState, std::optional<ErrorInfo>) = 0;
  virtual void onRoster(bool present) = 0;  // slot present now; replayed on attach
};

// The room client the hub drives. lkc::Client adapted for production, a fake in tests.
class RoomClient {
 public:
  virtual ~RoomClient() = default;
  virtual void onVideo(std::function<void(lkc::VideoSample)>) = 0;
  virtual void onAudio(std::function<void(lkc::AudioSample)>) = 0;
  virtual void onState(std::function<void(SignalState, std::optional<ErrorInfo>)>) = 0;
  virtual void onParticipants(std::function<void(std::vector<std::string>)>) = 0;
};

// One BreadCall room: trades the key for a token, runs a single room client with
// no participant filter, and fans samples out by publisher identity to the slots
// that registered. One connection per room: lkc joins with auto_subscribe=1, so
// a connection per slot would download every guest once per slot.
class BreadCallHub {
 public:
  using Exchange = std::function<AccessResult(const BreadCallRoomSource&)>;
  using ClientFactory = std::function<std::unique_ptr<RoomClient>(const ReceiverGrant&)>;
  // The wait between attempts; returns false to stop (tests inject it).
  using Wait = std::function<bool(std::chrono::milliseconds)>;

  explicit BreadCallHub(BreadCallRoomSource source, Exchange exchange = {}, ClientFactory makeClient = {},
                        Wait wait = {});
  ~BreadCallHub();
  BreadCallHub(const BreadCallHub&) = delete;
  BreadCallHub& operator=(const BreadCallHub&) = delete;

  void start();
  void stop();

  // A changed key/server/room is picked up on the next attempt (a terminal key
  // error retries only after this); a name-only change changes nothing.
  void updateSource(const BreadCallRoomSource& source);

  // Safe from any thread except an lkc callback. detach returns only when no
  // callback for that listener is running.
  void attach(int slot, SlotListener* listener);
  void detach(int slot, SlotListener* listener);

  // The slots present now, delivered from the hub's worker after each change
  // and replayed on registration.
  void onRoster(std::function<void(std::vector<int>)> cb);

  BreadCallRoomSource source() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// All room sources of one show. A hub is created the first time a room is
// watched (added or loaded) and dropped when the room leaves the show.
class BreadCallRooms {
 public:
  using Exchange = BreadCallHub::Exchange;
  using ClientFactory = BreadCallHub::ClientFactory;
  using Wait = BreadCallHub::Wait;

  BreadCallRooms() = default;
  BreadCallRooms(const BreadCallRooms&) = delete;
  BreadCallRooms& operator=(const BreadCallRooms&) = delete;

  // Test seams; production uses the WinHTTP exchange and the lkc adapter.
  void setExchange(Exchange e);
  void setClientFactory(ClientFactory f);
  void setWait(Wait w);

  BreadCallHub& hubFor(const BreadCallRoomSource& source);
  std::optional<BreadCallRoomSource> find(const std::string& id) const;
  void drop(const std::string& id);
  // Keeps exactly these sources, updating changed ones and dropping the rest.
  // Call only when no input still uses a dropped room (after the show changed
  // and the engine tore its cameras down).
  void retain(const std::vector<BreadCallRoomSource>& sources);

  // The router's roster channel: each hub's present slots with its source id,
  // delivered on that hub's worker.
  void setRosterSink(std::function<void(const std::string&, std::vector<int>)> sink);
  // One blocking exchange, for addBreadCallRoom's validation.
  AccessResult check(const BreadCallRoomSource& source) const;

 private:
  mutable std::mutex m_;
  std::map<std::string, std::unique_ptr<BreadCallHub>> hubs_;
  std::map<std::string, BreadCallRoomSource> sources_;
  std::function<void(const std::string&, std::vector<int>)> rosterSink_;
  Exchange exchange_;
  ClientFactory clientFactory_;
  Wait wait_;
};
}  // namespace bc