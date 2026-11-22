#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "gpu/device.h"
#include "gpu/texture_pool.h"
#include "io/breadcall_hub.h"
#include "io/input.h"

struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwrContext;

namespace bc {
class GpuDecoder;
// C1: a BreadCall guest slot as a camera. Joins a LiveKit room through the
// shared lkc::Client as a hidden receiver (R5: receive only), subscribes to
// `guest_<slot>`, decodes the guest's H.264 on the GPU (NV12/P010; GpuDecoder
// falls back to software NV12) and Opus to 48 kHz stereo float with the FFmpeg
// BreadCamera already links, and feeds the InputSink (spec D4/D5). GPU only:
// it has no CPU-frame tap, so BreadReplay v1 cannot record it.
//
// Threading: one worker thread owns the client lifecycle (join, retry with
// backoff) and the codecs. The lkc callbacks run on the client's worker and only
// enqueue a sample, so a slow decode can never stall the transport, the sink is
// never called from inside an lkc callback, and the Client is only destroyed on
// this worker (never from inside one of its own callbacks, which would deadlock
// ~Client).
class BreadCallInput final : public Input, public SlotListener {
 public:
  BreadCallInput(GpuDevice& gpu, TexturePool& pool, std::string url, std::string token, int slot);
  // A slot of a room source: the hub runs the one room connection and hands this
  // slot its guest's samples. The decode path is identical.
  BreadCallInput(GpuDevice& gpu, TexturePool& pool, BreadCallHub& hub, int slot);
  ~BreadCallInput() override;
  void start(InputSink& sink) override;
  void stop() override;

  // SlotListener: called on the hub's worker; each just enqueues.
  void onVideo(lkc::VideoSample sample) override;
  void onAudio(lkc::AudioSample sample) override;
  void onState(SignalState state, std::optional<ErrorInfo> error) override;
  void onRoster(bool present) override;

 private:
  struct Event {
    enum class Kind { Video, Audio, State, Roster } kind = Kind::State;
    std::vector<uint8_t> bytes;  // H.264 Annex-B (Video) or one Opus packet (Audio)
    uint32_t rtpTimestamp = 0;
    int64_t receiveUs = 0;
    SignalState state = SignalState::Connecting;
    std::optional<ErrorInfo> error;
    bool present = false;
  };

  void run();
  void runHub();
  void processHub(Event&& ev);
  void push(Event ev);
  bool configOk();
  void process(Event&& ev);
  void checkNoGuest();
  void decodeVideo(Event&& ev);
  void decodeAudio(Event&& ev);
  bool openVideo();
  bool openAudio();
  void emitAudio(AVFrame* frame);
  void setFailure(ErrorInfo err, bool terminal);

  GpuDevice& gpu_;
  TexturePool& pool_;
  std::string url_;
  std::string token_;
  BreadCallHub* hub_ = nullptr;
  int slot_;

  InputSink* sink_ = nullptr;
  std::thread thread_;
  std::atomic<bool> stopping_{false};

  std::mutex m_;
  std::condition_variable cv_;
  std::deque<Event> queue_;

  // Session state, touched only on the worker thread.
  bool sessionDone_ = false;
  bool terminal_ = false;
  std::optional<ErrorInfo> sessionError_;
  bool liveSeen_ = false;      // lkc reported the media connection up
  bool emittedLive_ = false;   // we reported Live (a decoded frame arrived)
  bool noGuestReported_ = false;
  std::chrono::steady_clock::time_point noGuestDeadline_{};
  int videoDecodeFailures_ = 0;

  AVCodecContext* adec_ = nullptr;
  std::unique_ptr<GpuDecoder> dec_;
  SwrContext* swr_ = nullptr;
  AVFrame* frame_ = nullptr;
  AVPacket* packet_ = nullptr;
};
}  // namespace bc
