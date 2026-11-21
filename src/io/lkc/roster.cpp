#include "io/lkc/roster.h"

#include <algorithm>

namespace bc::lkc {
bool Roster::update(const std::string& identity, int state) {
  if (identity.empty()) return false;
  auto it = std::find(identities_.begin(), identities_.end(), identity);
  if (state == 3) {  // DISCONNECTED
    if (it == identities_.end()) return false;
    identities_.erase(it);
    return true;
  }
  if (it != identities_.end()) return false;
  identities_.push_back(identity);
  return true;
}
}  // namespace bc::lkc