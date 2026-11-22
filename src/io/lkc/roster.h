#pragma once
#include <string>
#include <vector>

namespace bc::lkc {
// The remote identities present in the room, as reported by LiveKit's
// ParticipantInfo. Only the room worker thread touches it (see Client::
// onParticipants); the client copies the list under its mutex to deliver.
class Roster {
 public:
  // state is LiveKit ParticipantInfo.State: 0 joining, 1 joined, 2 active,
  // 3 disconnected. Anything but 3 keeps the participant present.
  // Returns true when the set changed.
  bool update(const std::string& identity, int state);
  const std::vector<std::string>& identities() const { return identities_; }
  void clear() { identities_.clear(); }

 private:
  std::vector<std::string> identities_;
};
}  // namespace bc::lkc