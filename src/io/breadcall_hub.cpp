#include "io/breadcall_hub.h"

#include <algorithm>
#include <deque>
#include <set>
#include <thread>
#include <utility>

#include "core/backoff.h"
#include "io/breadcall_identity.h"

namespace bc {
namespace {
#if BC_WITH_LIVECALL
class LkcRoomClient final : public RoomClient {
 public:
  LkcRoomClient(std::string url, std::string token) : client_(std::move(url), std::move(token)) {}
  void onVideo(std::function<void(lkc::VideoSample)> cb) override { client_.onVideo(std::move(cb)); }
  void onAudio(std::function<void(lkc::AudioSample)> cb) override { client_.onAudio(std::move(cb)); }
  void onState(std::function<void(SignalState, std::optional<ErrorInfo>)> cb) override {
    client_.onState(std::move(cb));
  }
  void onParticipants(std::function<void(std::vector<std::string>)> cb) override {
    client_.onParticipants(std::move(cb));
  }

 private:
  lkc::Client client_;
};
#endif

// Without libdatachannel the room cannot be joined; say so once, like lkc does.
class UnavailableRoomClient final : public RoomClient {
 public:
  void onVideo(std::function<void(lkc::VideoSample)>) override {}
  void onAudio(std::function<void(lkc::AudioSample)>) override {}
  void onParticipants(std::function<void(std::vector<std::string>)>) override {}
  void onState(std::function<void(SignalState, std::optional<ErrorInfo>)> cb) override {
    if (cb) cb(SignalState::Offline, ErrorInfo{"lkc-unavailable", "LiveKit support is not built (BC_WITH_LIVECALL=0)"});
  }
};

std::unique_ptr<RoomClient> defaultClient(const ReceiverGrant& grant) {
#if BC_WITH_LIVECALL
  return std::make_unique<LkcRoomClient>(grant.url, grant.token);
#else
  (void)grant;
  return std::make_unique<UnavailableRoomClient>();
#endif
}
}  // namespace

struct BreadCallHub::Impl {
  struct Event {
    enum class Kind { Video, Audio, State, Participants } kind = Kind::State;
    lkc::VideoSample video;
    lkc::AudioSample audio;
    SignalState state = SignalState::Connecting;
    std::optional<ErrorInfo> error;
    std::vector<std::string> identities;
  };

  BreadCallRoomSource src;
  Exchange exchange;
  ClientFactory makeClient;
  Wait wait;

  std::mutex m;
  std::condition_variable cv;
  std::deque<Event> queue;
  std::map<int, SlotListener*> slots;
  std::map<int, int> inflight;  // per slot, callbacks in progress
  std::function<void(std::vector<int>)> rosterSink;
  std::vector<int> rosterSlots;
  bool haveRoster = false;
  bool stopping = false;
  bool started = false;
  uint64_t version = 0;
  std::thread worker;

  explicit Impl(BreadCallRoomSource s, Exchange e, ClientFactory f, Wait w)
      : src(std::move(s)), exchange(std::move(e)), makeClient(std::move(f)), wait(std::move(w)) {}
  ~Impl() { stop(); }

  void start() {
    std::lock_guard l(m);
    if (started) return;
    started = true;
    worker = std::thread([this] { run(); });
  }

  void stop() {
    {
      std::lock_guard l(m);
      stopping = true;
    }
    cv.notify_all();
    if (worker.joinable() && worker.get_id() != std::this_thread::get_id()) worker.join();
  }

  void push(Event ev) {
    {
      std::lock_guard l(m);
      if (stopping) return;
      queue.push_back(std::move(ev));
    }
    cv.notify_all();
  }

  AccessResult doExchange(const BreadCallRoomSource& s) {
    if (exchange) return exchange(s);
    return requestReceiverAccess(s.server, s.room, s.key, s.deviceId);
  }

  bool waitFor(std::chrono::milliseconds ms) {
    if (wait) return wait(ms);
    std::unique_lock l(m);
    cv.wait_for(l, ms, [this] { return stopping; });
    return !stopping;
  }

  // Copies the listeners under the lock and marks each slot busy until `release`,
  // so detach waits for the callbacks it has not seen finish.
  std::vector<std::pair<int, SlotListener*>> takeSlots() {
    std::lock_guard l(m);
    std::vector<std::pair<int, SlotListener*>> out;
    for (auto& [slot, listener] : slots) {
      ++inflight[slot];
      out.emplace_back(slot, listener);
    }
    return out;
  }
  void releaseSlots(const std::vector<std::pair<int, SlotListener*>>& taken) {
    std::lock_guard l(m);
    for (auto& [slot, listener] : taken) {
      auto it = inflight.find(slot);
      if (it != inflight.end() && it->second > 0) --it->second;
    }
    cv.notify_all();
  }

  void broadcastState(SignalState s, std::optional<ErrorInfo> e) {
    auto taken = takeSlots();
    for (auto& [slot, listener] : taken) listener->onState(s, e);
    releaseSlots(taken);
  }

  void dispatch(Event&& ev) {
    const std::string& identity = ev.kind == Event::Kind::Video ? ev.video.identity : ev.audio.identity;
    const auto slot = guestSlot(identity);
    if (!slot) return;  // the return feed, directors, anything not a guest slot
    SlotListener* listener = nullptr;
    {
      std::lock_guard l(m);
      auto it = slots.find(*slot);
      if (it == slots.end()) return;
      listener = it->second;
      ++inflight[*slot];
    }
    if (ev.kind == Event::Kind::Video) listener->onVideo(std::move(ev.video));
    else listener->onAudio(std::move(ev.audio));
    {
      std::lock_guard l(m);
      auto it = inflight.find(*slot);
      if (it != inflight.end() && it->second > 0) --it->second;
    }
    cv.notify_all();
  }

  void handleRoster(std::vector<std::string> identities) {
    std::vector<int> slotsNow;
    for (const auto& id : identities) {
      if (auto s = guestSlot(id); s && std::find(slotsNow.begin(), slotsNow.end(), *s) == slotsNow.end()) {
        slotsNow.push_back(*s);
      }
    }
    std::sort(slotsNow.begin(), slotsNow.end());

    std::function<void(std::vector<int>)> sink;
    {
      std::lock_guard l(m);
      rosterSlots = slotsNow;
      haveRoster = true;
      sink = rosterSink;
    }
    // The router hop runs before any slot is marked busy: showChanged can tear a
    // slot's input down (detach waits for inflight), and a detach must never
    // wait for a router lock this worker is holding.
    if (sink) sink(slotsNow);
    auto taken = takeSlots();
    for (auto& [slot, listener] : taken) {
      listener->onRoster(std::find(slotsNow.begin(), slotsNow.end(), slot) != slotsNow.end());
    }
    releaseSlots(taken);
  }

  void run() {
    Backoff backoff;
    while (true) {
      BreadCallRoomSource snapshot;
      uint64_t ver = 0;
      {
        std::lock_guard l(m);
        if (stopping) break;
        snapshot = src;
        ver = version;
      }
      AccessResult res = doExchange(snapshot);
      if (!res.grant) {
        broadcastState(SignalState::Offline, res.error);
        if (res.terminal) {
          // Retrying cannot help until the operator changes the key.
          std::unique_lock l(m);
          cv.wait(l, [&] { return stopping || version != ver; });
          continue;
        }
        const auto delay = res.retryAfter.count() > 0 ? std::chrono::duration_cast<std::chrono::milliseconds>(res.retryAfter)
                                                      : backoff.next();
        if (!waitFor(delay)) break;
        continue;
      }
      backoff.reset();
      auto client = makeClient ? makeClient(*res.grant) : defaultClient(*res.grant);
      if (!client) {
        broadcastState(SignalState::Offline, ErrorInfo{"breadcall-unreachable", "cannot open the room connection"});
        if (!waitFor(backoff.next())) break;
        continue;
      }
      {
        std::lock_guard l(m);
        queue.clear();
      }
      client->onVideo([this](lkc::VideoSample s) {
        Event ev;
        ev.kind = Event::Kind::Video;
        ev.video = std::move(s);
        push(std::move(ev));
      });
      client->onAudio([this](lkc::AudioSample s) {
        Event ev;
        ev.kind = Event::Kind::Audio;
        ev.audio = std::move(s);
        push(std::move(ev));
      });
      client->onState([this](SignalState s, std::optional<ErrorInfo> e) {
        Event ev;
        ev.kind = Event::Kind::State;
        ev.state = s;
        ev.error = std::move(e);
        push(std::move(ev));
      });
      client->onParticipants([this](std::vector<std::string> ids) {
        Event ev;
        ev.kind = Event::Kind::Participants;
        ev.identities = std::move(ids);
        push(std::move(ev));
      });
      broadcastState(SignalState::Connecting, std::nullopt);

      bool ended = false;
      bool keyChanged = false;
      while (!ended) {
        Event ev;
        {
          std::unique_lock l(m);
          const bool got = cv.wait_for(l, std::chrono::milliseconds(100), [&] {
            return stopping || !queue.empty() || version != ver;
          });
          if (stopping) {
            ended = true;
            break;
          }
          if (version != ver) {
            keyChanged = true;
            ended = true;
            break;
          }
          if (!got) continue;
          ev = std::move(queue.front());
          queue.pop_front();
        }
        if (ev.kind == Event::Kind::State) {
          broadcastState(ev.state, ev.error);
          if (ev.state == SignalState::Offline) ended = true;
        } else if (ev.kind == Event::Kind::Participants) {
          handleRoster(std::move(ev.identities));
        } else {
          dispatch(std::move(ev));
        }
      }
      // Destroy the client on this worker, never from inside one of its callbacks.
      client.reset();
      if (stopping) break;
      if (keyChanged) continue;
      if (!waitFor(backoff.next())) break;
    }
  }
};

BreadCallHub::BreadCallHub(BreadCallRoomSource source, Exchange exchange, ClientFactory makeClient, Wait wait)
    : impl_(std::make_unique<Impl>(std::move(source), std::move(exchange), std::move(makeClient), std::move(wait))) {}

BreadCallHub::~BreadCallHub() = default;

void BreadCallHub::start() { impl_->start(); }
void BreadCallHub::stop() { impl_->stop(); }

void BreadCallHub::updateSource(const BreadCallRoomSource& source) {
  {
    std::lock_guard l(impl_->m);
    const bool reconnect = impl_->src.key != source.key || impl_->src.server != source.server ||
                           impl_->src.room != source.room;
    impl_->src = source;
    if (reconnect) ++impl_->version;
  }
  impl_->cv.notify_all();
}

void BreadCallHub::attach(int slot, SlotListener* listener) {
  bool present = false;
  {
    std::lock_guard l(impl_->m);
    impl_->slots[slot] = listener;
    present = impl_->haveRoster &&
              std::find(impl_->rosterSlots.begin(), impl_->rosterSlots.end(), slot) != impl_->rosterSlots.end();
  }
  listener->onRoster(present);
}

void BreadCallHub::detach(int slot, SlotListener* listener) {
  std::unique_lock l(impl_->m);
  auto it = impl_->slots.find(slot);
  if (it == impl_->slots.end() || it->second != listener) return;
  impl_->slots.erase(it);
  impl_->cv.wait(l, [&] { return impl_->inflight[slot] == 0; });
}

void BreadCallHub::onRoster(std::function<void(std::vector<int>)> cb) {
  std::function<void(std::vector<int>)> call;
  std::vector<int> slots;
  {
    std::lock_guard l(impl_->m);
    impl_->rosterSink = std::move(cb);
    if (impl_->haveRoster) {
      call = impl_->rosterSink;
      slots = impl_->rosterSlots;
    }
  }
  if (call) call(slots);
}

BreadCallRoomSource BreadCallHub::source() const {
  std::lock_guard l(impl_->m);
  return impl_->src;
}

// ---- the registry ---------------------------------------------------------
void BreadCallRooms::setExchange(Exchange e) {
  std::lock_guard l(m_);
  exchange_ = std::move(e);
}
void BreadCallRooms::setClientFactory(ClientFactory f) {
  std::lock_guard l(m_);
  clientFactory_ = std::move(f);
}
void BreadCallRooms::setWait(Wait w) {
  std::lock_guard l(m_);
  wait_ = std::move(w);
}

BreadCallHub& BreadCallRooms::hubFor(const BreadCallRoomSource& source) {
  std::lock_guard l(m_);
  sources_[source.id] = source;
  auto it = hubs_.find(source.id);
  if (it != hubs_.end()) {
    it->second->updateSource(source);
    return *it->second;
  }
  auto hub = std::make_unique<BreadCallHub>(source, exchange_, clientFactory_, wait_);
  hub->onRoster([this, id = source.id](std::vector<int> slots) {
    std::function<void(const std::string&, std::vector<int>)> sink;
    {
      std::lock_guard lk(m_);
      sink = rosterSink_;
    }
    if (sink) sink(id, std::move(slots));
  });
  auto& ref = *hub;
  hubs_[source.id] = std::move(hub);
  ref.start();
  return ref;
}

std::optional<BreadCallRoomSource> BreadCallRooms::find(const std::string& id) const {
  std::lock_guard l(m_);
  auto it = sources_.find(id);
  if (it == sources_.end()) return std::nullopt;
  return it->second;
}

void BreadCallRooms::drop(const std::string& id) {
  std::unique_ptr<BreadCallHub> gone;
  {
    std::lock_guard l(m_);
    auto it = hubs_.find(id);
    if (it != hubs_.end()) {
      gone = std::move(it->second);
      hubs_.erase(it);
    }
    sources_.erase(id);
  }
  gone.reset();  // joins the hub worker outside the registry lock
}

void BreadCallRooms::retain(const std::vector<BreadCallRoomSource>& sources) {
  std::vector<std::unique_ptr<BreadCallHub>> gone;
  {
    std::lock_guard l(m_);
    std::set<std::string> keep;
    for (const auto& src : sources) {
      keep.insert(src.id);
      sources_[src.id] = src;
      auto it = hubs_.find(src.id);
      if (it != hubs_.end()) it->second->updateSource(src);
    }
    for (auto it = hubs_.begin(); it != hubs_.end();) {
      if (keep.contains(it->first)) {
        ++it;
        continue;
      }
      gone.push_back(std::move(it->second));
      it = hubs_.erase(it);
    }
    for (auto it = sources_.begin(); it != sources_.end();) {
      if (keep.contains(it->first)) ++it;
      else it = sources_.erase(it);
    }
  }
  gone.clear();  // joins hub workers outside the registry lock
  // Hubs for rooms that were just added are created here so a loaded show watches them.
  for (const auto& src : sources) {
    std::lock_guard l(m_);
    if (hubs_.contains(src.id)) continue;
    auto hub = std::make_unique<BreadCallHub>(src, exchange_, clientFactory_, wait_);
    hub->onRoster([this, id = src.id](std::vector<int> slots) {
      std::function<void(const std::string&, std::vector<int>)> sink;
      {
        std::lock_guard lk(m_);
        sink = rosterSink_;
      }
      if (sink) sink(id, std::move(slots));
    });
    auto& ref = *hub;
    hubs_[src.id] = std::move(hub);
    ref.start();
  }
}

void BreadCallRooms::setRosterSink(std::function<void(const std::string&, std::vector<int>)> sink) {
  std::vector<std::string> ids;
  {
    std::lock_guard l(m_);
    rosterSink_ = std::move(sink);
    for (auto& [id, hub] : hubs_) ids.push_back(id);
  }
  // Re-registering replays each hub's current roster, so rooms that connected
  // before the router existed still bring their cameras in.
  for (const auto& id : ids) {
    BreadCallHub* hub = nullptr;
    {
      std::lock_guard l(m_);
      auto it = hubs_.find(id);
      if (it == hubs_.end()) continue;
      hub = it->second.get();
    }
    hub->onRoster([this, id](std::vector<int> slots) {
      std::function<void(const std::string&, std::vector<int>)> s;
      {
        std::lock_guard lk(m_);
        s = rosterSink_;
      }
      if (s) s(id, std::move(slots));
    });
  }
}

AccessResult BreadCallRooms::check(const BreadCallRoomSource& source) const {
  Exchange exchange;
  {
    std::lock_guard l(m_);
    exchange = exchange_;
  }
  if (exchange) return exchange(source);
  return requestReceiverAccess(source.server, source.room, source.key, source.deviceId);
}
}  // namespace bc