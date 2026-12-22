// The trial of a new firmware after an update (fwupdate.*): what it has to
// show before it is kept, and when it gives up. Pure logic, see text.h.
//
// A new firmware counts as good once, on this boot:
//   - it has been on Wi-Fi for confirmMs without a break,
//   - Prometheus answered, if it did before the update (needProm),
//   - an update check worked (needCheck), i.e. it can still be updated.
// It runs that check itself (RunCheck) once on Wi-Fi for checkAfterMs, and
// again every checkEveryMs while it fails. If it hasn't shown all of it
// after giveUpMs, it gives up: the old firmware starts again. Time while
// paused (someone is setting up Wi-Fi) doesn't count towards giveUpMs.
#pragma once
#include <stdint.h>

namespace logic {

struct TrialRules {
  bool needProm = true;
  bool needCheck = true;
  uint32_t confirmMs = 30000;
  uint32_t giveUpMs = 300000;
  uint32_t checkAfterMs = 10000;
  uint32_t checkEveryMs = 60000;
};

class Trial {
 public:
  enum class Step { Wait, RunCheck, Confirm, GiveUp };

  Trial() = default;
  explicit Trial(const TrialRules& rules) : r_(rules) {}

  // Every loop(), with millis() and what is true right now.
  Step step(uint32_t now, bool onWifi, bool promOnline, bool paused);
  // An update check finished (the one RunCheck asked for, or one from the
  // settings page). Only ok=true counts.
  void checkDone(bool ok) { checkOk_ |= ok; }

  // What it has shown so far (for the log when it gives up)
  bool wifiShown() const { return wifiOk_; }
  bool promShown() const { return !r_.needProm || promOk_; }
  bool checkShown() const { return !r_.needCheck || checkOk_; }
  const TrialRules& rules() const { return r_; }

 private:
  TrialRules r_;
  bool started_ = false;
  uint32_t last_ = 0;          // now of the last step()
  uint32_t trialMs_ = 0;       // time not paused, towards giveUpMs
  bool onWifi_ = false;
  uint32_t wifiSince_ = 0;
  bool wifiOk_ = false;        // was on Wi-Fi for confirmMs at some point
  bool promOk_ = false;
  bool checkOk_ = false;
  bool checkTried_ = false;
  uint32_t checkAt_ = 0;       // last RunCheck
};

}  // namespace logic
