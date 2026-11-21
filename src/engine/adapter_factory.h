#pragma once
#include <memory>

#include "core/show.h"
#include "gpu/device.h"
#include "gpu/texture_pool.h"
#include "io/input.h"
#include "io/output.h"

namespace bc {
class BreadCallRooms;

// Builds adapters from show config. Both methods throw std::invalid_argument with a
// user-readable message for unknown kinds or bad params.
class AdapterFactory {
 public:
  virtual ~AdapterFactory() = default;
  // The SDI outputs need the camera's own rate to pick their fixed format. The camera passes it
  // with every makeOutput call; it is not a show-wide rate.
  virtual std::unique_ptr<Input> makeInput(const InputConfig& cfg) = 0;
  virtual std::unique_ptr<Output> makeOutput(const OutputConfig& cfg, const CameraConfig& cam, Rate videoRate) = 0;
  // The show's BreadCall rooms. `prune` drops rooms the show no longer holds; it
  // must only run once their cameras are torn down (end of Engine::apply).
  virtual void syncBreadCallRooms(const std::vector<BreadCallRoomSource>& rooms, bool prune) {
    (void)rooms;
    (void)prune;
  }
};

class DefaultAdapterFactory final : public AdapterFactory {
 public:
  DefaultAdapterFactory(GpuDevice& gpu, TexturePool& pool, BreadCallRooms* rooms = nullptr)
      : gpu_(gpu), pool_(pool), rooms_(rooms) {}
  std::unique_ptr<Input> makeInput(const InputConfig& cfg) override;
  std::unique_ptr<Output> makeOutput(const OutputConfig& cfg, const CameraConfig& cam, Rate videoRate) override;
  void syncBreadCallRooms(const std::vector<BreadCallRoomSource>& rooms, bool prune) override;

 private:
  GpuDevice& gpu_;
  TexturePool& pool_;
  BreadCallRooms* rooms_;
};
}  // namespace bc
