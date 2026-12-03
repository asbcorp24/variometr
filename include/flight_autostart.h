#pragma once
#include <cmath>
#include <cstdint>

namespace flightlog {
class AutoStart {
 public:
  static constexpr double Speed = 2.0, Height = 5.0;
  void stopped() {
    waitingForRest_ = true; anchored_ = resting_ = wasRecording_ = false;
    attempted_ = false;
  }
  void attempted(uint32_t now) { attempted_ = true; attemptTime_ = now; }
  bool update(bool valid, double height, double speed, bool recording, uint32_t now) {
    if(recording){wasRecording_=true;return false;}
    if(wasRecording_)stopped(); // Includes storage-full and I/O termination.
    if(!valid||!std::isfinite(height)||!std::isfinite(speed)){
      anchored_=resting_=false;return false;
    }
    if(waitingForRest_){
      if(std::fabs(speed)>=0.5){resting_=false;return false;}
      if(!resting_){resting_=true;restTime_=now;}
      if(uint32_t(now-restTime_)<2000)return false;
      waitingForRest_=false;anchored_=true;reference_=height;
      return false;
    }
    if(!anchored_){reference_=height;anchored_=true;return false;}
    if(attempted_&&uint32_t(now-attemptTime_)<5000)return false;
    return std::fabs(speed)>=Speed && std::fabs(height-reference_)>=Height;
  }
 private:
  double reference_ = 0;
  bool anchored_=false,waitingForRest_=false,resting_=false,wasRecording_=false,attempted_=false;
  uint32_t restTime_=0,attemptTime_=0;
};
}
