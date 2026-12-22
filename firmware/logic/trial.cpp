#include "logic/trial.h"

namespace logic {

Trial::Step Trial::step(uint32_t now, bool onWifi, bool promOnline, bool paused) {
  if (!started_) {
    started_ = true;
    last_ = now;
  }
  if (!paused) trialMs_ += now - last_;      // unsigned: fine across the millis() wrap
  last_ = now;

  if (!onWifi) onWifi_ = false;
  else if (!onWifi_) {
    onWifi_ = true;
    wifiSince_ = now;
  }
  const uint32_t wifiFor = onWifi_ ? now - wifiSince_ : 0;
  if (wifiFor >= r_.confirmMs) wifiOk_ = true;
  if (promOnline) promOk_ = true;

  if (wifiFor >= r_.confirmMs && promShown() && checkShown()) return Step::Confirm;
  if (trialMs_ >= r_.giveUpMs) return Step::GiveUp;
  if (!checkShown() && wifiFor >= r_.checkAfterMs && (!checkTried_ || now - checkAt_ >= r_.checkEveryMs)) {
    checkTried_ = true;
    checkAt_ = now;
    return Step::RunCheck;
  }
  return Step::Wait;
}

}  // namespace logic
