#pragma once
#include <cstdint>
#include "calendar.h"

namespace buttons {
enum class Event { None, Short, Long, Repeat };
enum class Key { Back, Up, Down, Ok, StopFlight };

// Receives the already debounced state from Bounce2; only classifies gestures.
class Gestures {
 public:
  void begin(bool down, uint32_t now) {
    stable = down; blocked = down; pressed = repeated = now; longSent = false;
  }
  Event update(bool down, uint32_t now, bool repeat) {
    if (down != stable) {
      stable = down;
      if (blocked) { if (!stable) blocked = false; return Event::None; }
      if (stable) { pressed = repeated = now; longSent = false; }
      else return longSent ? Event::None : Event::Short;
    }
    if (!stable || blocked) return Event::None;
    if (!longSent && uint32_t(now - pressed) >= 800) {
      longSent = true; repeated = now; return Event::Long;
    }
    if (longSent && repeat && uint32_t(now - repeated) >= 120) {
      repeated = now; return Event::Repeat;
    }
    return Event::None;
  }
 private:
  bool stable = false, blocked = false, longSent = false;
  uint32_t pressed = 0, repeated = 0;
};

enum class Mode { Closed, List, Qnh, Average, ConfirmZero, BuzzerTest, Clock, Timezone, ConfirmFlight, BatteryCells, ConfirmClearLogs, Language };
enum class Action { None, Page, ToggleSound, SaveQnh, SaveAverage, Zero, StartBuzzerTest, StopBuzzerTest,
  OpenClock, SaveClock, OpenTimezone, SaveTimezone, ToggleFlight, OpenJournal, JournalPrevious, JournalNext,
  OpenBatteryCells, SaveBatteryCells, ClearLogs, StopFlight, VolumeUp, VolumeDown, OpenLanguage, SaveLanguage };
constexpr int MenuCount = 11;
constexpr uint8_t JournalPage = 3;
constexpr uint8_t PageCount = 4;
inline uint8_t nextPage(uint8_t current) { return (current + 1) % PageCount; }
struct Menu {
  Mode mode = Mode::Closed;
  int selected = 0;
  double draft = 0;
  bool confirm = false;
  calendar::DateTime date;
  int dateField = 0;
  bool flightFromJournal = false;
  void close() { mode = Mode::Closed; }
  void finishFlightDialog() { mode = flightFromJournal ? Mode::Closed : Mode::List; }
  Action handle(Key key, Event event, double /*qnh*/, double average, bool journalPage = false, bool mainPage = false) {
    if (event == Event::None) return Action::None;
    if (key == Key::StopFlight)
      return event==Event::Short || event==Event::Long ? Action::StopFlight : Action::None;
    if (mode == Mode::BuzzerTest) {
      if ((key == Key::Back || key == Key::Ok) &&
          (event == Event::Short || event == Event::Long)) {
        mode = Mode::List;
        return Action::StopBuzzerTest;
      }
      return Action::None;
    }
    if (key == Key::Back && event == Event::Long) return Action::ToggleSound;
    if (mode == Mode::Closed) {
      if (key == Key::Back && event == Event::Short) return Action::Page;
      if (journalPage) {
        if (key == Key::Up) return Action::JournalPrevious;
        if (key == Key::Down) return Action::JournalNext;
        if (key == Key::Ok && event == Event::Short) {
          mode = Mode::ConfirmFlight; confirm = false; flightFromJournal = true;
          return Action::None;
        }
      }
      if(mainPage&&key==Key::Up)return Action::VolumeUp;
      if(mainPage&&key==Key::Down)return Action::VolumeDown;
      if (key == Key::Ok && (event == Event::Short || event == Event::Long)) {
        mode = Mode::List; selected = 0; flightFromJournal = false;
      }
      return Action::None;
    }
    if (key == Key::Back && event == Event::Short) {
      if (mode == Mode::ConfirmFlight) finishFlightDialog();
      else mode = mode == Mode::List ? Mode::Closed : Mode::List;
      return Action::None;
    }
    if (mode == Mode::Clock) {
      if (key == Key::Up || key == Key::Down) calendar::adjust(date, dateField, key == Key::Up ? 1 : -1);
      if (key == Key::Ok && event == Event::Short) {
        if (dateField < 5) ++dateField;
        else return Action::SaveClock;
      }
      return Action::None;
    }
    if (key == Key::Up || key == Key::Down) {
      const int direction = key == Key::Up ? 1 : -1;
      if (mode == Mode::List) selected = (selected - direction + MenuCount) % MenuCount;
      if (mode == Mode::Language) {
        draft += direction;
        if(draft<0)draft=0;
        if(draft>1)draft=1;
      }
      if (mode == Mode::Timezone) {
        draft += direction * 15;
        if (draft < -720) draft = -720;
        if (draft > 840) draft = 840;
      }
      if (mode == Mode::Qnh) {
        draft += direction * 0.1;
        if (draft < 800) draft = 800;
        if (draft > 1100) draft = 1100;
      }
      if (mode == Mode::Average) {
        draft += direction;
        if (draft < 1) draft = 1;
        if (draft > 30) draft = 30;
      }
      if ((mode == Mode::ConfirmZero || mode == Mode::ConfirmFlight || mode == Mode::ConfirmClearLogs) && event == Event::Short) confirm = !confirm;
      return Action::None;
    }
    if (key != Key::Ok || event != Event::Short) return Action::None;
    if (mode == Mode::Qnh) { mode = Mode::List; return Action::SaveQnh; }
    if (mode == Mode::Average) { mode = Mode::List; return Action::SaveAverage; }
    if (mode == Mode::Language) return Action::SaveLanguage;
    if (mode == Mode::Timezone) return Action::SaveTimezone;
    if (mode == Mode::BatteryCells) { mode = Mode::List; return Action::None; }
    if (mode == Mode::ConfirmFlight) {
      if (confirm) return Action::ToggleFlight;
      finishFlightDialog(); return Action::None;
    }
    if (mode == Mode::ConfirmClearLogs) {
      mode = Mode::List;
      return confirm ? Action::ClearLogs : Action::None;
    }
    if (mode == Mode::ConfirmZero) {
      mode = Mode::List;
      return confirm ? Action::Zero : Action::None;
    }
    switch (selected) {
      case 0: draft = average; mode = Mode::Average; break;
      case 1: return Action::ToggleSound;
      case 2: mode = Mode::BuzzerTest; return Action::StartBuzzerTest;
      case 3: mode = Mode::Clock; dateField = 0; return Action::OpenClock;
      case 4: mode = Mode::Timezone; return Action::OpenTimezone;
      case 5: mode = Mode::ConfirmFlight; confirm = false; flightFromJournal = false; break;
      case 6: close(); return Action::OpenJournal;
      case 7: mode = Mode::BatteryCells; return Action::OpenBatteryCells; // Read-only battery info.
      case 8: mode = Mode::ConfirmClearLogs; confirm = false; break;
      case 9: mode=Mode::Language;return Action::OpenLanguage;
      case 10: close(); break;
    }
    return Action::None;
  }
};
}
