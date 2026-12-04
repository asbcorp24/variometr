#include "buttons.h"
#include <Bounce2.h>
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace buttons;
static uint32_t clockMs;
static bool pinDown;
unsigned long millis() { return clockMs; }
int digitalRead(int) { return pinDown ? LOW : HIGH; }
void pinMode(int, int) {}
// Exercise the real Bounce2 source with simulated GPIO and time.
class TestButton {
 public:
  void begin(bool down, uint32_t now) {
    pinDown = down; clockMs = now;
    input.attach(32, INPUT_PULLUP);
    input.interval(30);
    input.setPressedState(LOW);
    gestures.begin(input.isPressed(), now);
  }
  Event update(bool down, uint32_t now, bool repeat) {
    pinDown = down; clockMs = now;
    input.update();
    return gestures.update(input.isPressed(), now, repeat);
  }
 private:
  Bounce2::Button input;
  Gestures gestures;
};
int main() {
  TestButton b;
  b.begin(false, 0);
  assert(b.update(true, 10, false) == Event::None);
  assert(b.update(false, 15, false) == Event::None);
  assert(b.update(true, 20, false) == Event::None);
  assert(b.update(true, 49, false) == Event::None);
  assert(b.update(true, 50, false) == Event::None);
  assert(b.update(false, 100, false) == Event::None);
  assert(b.update(false, 130, false) == Event::Short);
  assert(b.update(false, 200, false) == Event::None);
  b.begin(false, 0);
  b.update(true, 10, true); b.update(true, 40, true);
  assert(b.update(true, 839, true) == Event::None);
  assert(b.update(true, 840, true) == Event::Long);
  assert(b.update(true, 959, true) == Event::None);
  assert(b.update(true, 960, true) == Event::Repeat);
  b.update(false, 980, true);
  assert(b.update(false, 1010, true) == Event::None); // No short after hold.
  b.begin(true, 0);
  assert(b.update(true, 1000, false) == Event::None); // Held at boot is ignored.
  b.update(false, 1100, false);
  assert(b.update(false, 1130, false) == Event::None);
  b.update(true, 1200, false); b.update(true, 1230, false);
  b.update(false, 1250, false);
  assert(b.update(false, 1280, false) == Event::Short);
  const uint32_t wrap = UINT32_MAX - 10;
  b.begin(false, wrap - 100); b.update(true, wrap, false);
  b.update(true, wrap + 30, false);
  assert(b.update(true, wrap + 830, false) == Event::Long);
  assert(b.update(true, wrap + 1000, false) == Event::None);

  Menu m;
  const double qnh=1013.25,avg=10;
  assert(m.handle(Key::Back,Event::Short,qnh,avg)==Action::Page);
  assert(m.handle(Key::Back,Event::Long,qnh,avg)==Action::ToggleSound);
  m.handle(Key::Ok,Event::Long,qnh,avg);assert(m.mode==Mode::List);
  m.handle(Key::Ok,Event::Short,qnh,avg);assert(m.mode==Mode::Average&&m.draft==10);
  m.handle(Key::Up,Event::Repeat,qnh,avg);assert(m.draft==11);
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::SaveAverage);
  m.selected=1;assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::ToggleSound);
  m.selected=2;assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::StartBuzzerTest);
  assert(m.handle(Key::Back,Event::Long,qnh,avg)==Action::StopBuzzerTest&&m.mode==Mode::List);
  m.selected=3;assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::OpenClock);
  m.date.year=2024;m.date.month=1;m.date.day=31;m.dateField=1;
  m.handle(Key::Up,Event::Short,qnh,avg);assert(m.date.month==2&&m.date.day==29);
  m.dateField=5;assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::SaveClock);
  m.handle(Key::Back,Event::Short,qnh,avg);m.selected=4;
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::OpenTimezone);
  m.draft=840;m.handle(Key::Up,Event::Repeat,qnh,avg);assert(m.draft==840);
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::SaveTimezone);
  m.handle(Key::Back,Event::Short,qnh,avg);m.selected=5;
  m.handle(Key::Ok,Event::Short,qnh,avg);assert(m.mode==Mode::ConfirmFlight&&!m.confirm);
  m.handle(Key::Ok,Event::Short,qnh,avg);assert(m.mode==Mode::List);
  m.handle(Key::Ok,Event::Short,qnh,avg);m.handle(Key::Up,Event::Short,qnh,avg);
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::ToggleFlight);
  m.finishFlightDialog();assert(m.mode==Mode::List);
  m.selected=6;assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::OpenJournal&&m.mode==Mode::Closed);
  assert(m.handle(Key::Up,Event::Short,qnh,avg,true)==Action::JournalPrevious);
  assert(m.handle(Key::Down,Event::Repeat,qnh,avg,true)==Action::JournalNext);
  m.handle(Key::Ok,Event::Short,qnh,avg,true);assert(m.mode==Mode::ConfirmFlight&&!m.confirm);
  m.handle(Key::Back,Event::Short,qnh,avg,true);assert(m.mode==Mode::Closed);
  m.handle(Key::Ok,Event::Short,qnh,avg,true);m.handle(Key::Up,Event::Short,qnh,avg,true);
  assert(m.handle(Key::Ok,Event::Short,qnh,avg,true)==Action::ToggleFlight);
  m.finishFlightDialog();assert(m.mode==Mode::Closed);
  m.handle(Key::Ok,Event::Long,qnh,avg,true);assert(m.mode==Mode::List);
  m.selected=7;assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::OpenBatteryCells);
  m.draft=1;m.handle(Key::Up,Event::Repeat,qnh,avg);assert(m.draft==1);
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::None&&m.mode==Mode::List);
  m.selected=8;m.handle(Key::Ok,Event::Short,qnh,avg);assert(m.mode==Mode::ConfirmClearLogs&&!m.confirm);
  m.handle(Key::Up,Event::Long,qnh,avg);assert(!m.confirm);
  m.handle(Key::Ok,Event::Short,qnh,avg);assert(m.mode==Mode::List);
  m.handle(Key::Ok,Event::Short,qnh,avg);m.handle(Key::Down,Event::Short,qnh,avg);
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::ClearLogs);
  m.selected=10;m.handle(Key::Down,Event::Short,qnh,avg);assert(m.selected==0);
  m.handle(Key::Up,Event::Short,qnh,avg);assert(m.selected==10);
  m.handle(Key::Ok,Event::Short,qnh,avg);assert(m.mode==Mode::Closed);
  m.mode=Mode::List;m.selected=9;
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::OpenLanguage&&m.mode==Mode::Language);
  m.draft=0;m.handle(Key::Up,Event::Short,qnh,avg);assert(m.draft==1);
  m.handle(Key::Up,Event::Repeat,qnh,avg);assert(m.draft==1);
  assert(m.handle(Key::Ok,Event::Short,qnh,avg)==Action::SaveLanguage);
  m.handle(Key::Back,Event::Short,qnh,avg);assert(m.mode==Mode::List);
  m.handle(Key::Ok,Event::Short,qnh,avg);m.draft=1;
  m.handle(Key::Down,Event::Short,qnh,avg);assert(m.draft==0);
  m.handle(Key::Back,Event::Short,qnh,avg);assert(m.mode==Mode::List);
  // Every visible item is free of QNH, zero-altitude and battery-cell editing.
  for(int item=0;item<MenuCount;++item){
    Menu u;u.mode=Mode::List;u.selected=item;
    auto action=u.handle(Key::Ok,Event::Short,qnh,avg);
    assert(u.mode!=Mode::Qnh&&u.mode!=Mode::ConfirmZero);
    assert(action!=Action::SaveQnh&&action!=Action::Zero&&action!=Action::SaveBatteryCells);
  }
  assert(nextPage(0)==1&&nextPage(1)==2&&nextPage(2)==JournalPage&&nextPage(JournalPage)==0);
  for(Mode mode:{Mode::Closed,Mode::List,Mode::Clock,Mode::BuzzerTest,Mode::ConfirmFlight,Mode::ConfirmClearLogs}) {
    Menu stop;stop.mode=mode;
    assert(stop.handle(Key::StopFlight,Event::Short,qnh,avg)==Action::StopFlight);
    assert(stop.handle(Key::StopFlight,Event::Long,qnh,avg)==Action::StopFlight);
    assert(stop.handle(Key::StopFlight,Event::Repeat,qnh,avg)==Action::None);
  }
  Menu volume;
  assert(volume.handle(Key::Up,Event::Short,qnh,avg,false,true)==Action::VolumeUp);
  assert(volume.handle(Key::Down,Event::Repeat,qnh,avg,false,true)==Action::VolumeDown);
  assert(volume.handle(Key::Up,Event::Short,qnh,avg,false,false)==Action::None);
  assert(volume.handle(Key::Up,Event::Short,qnh,avg,true,false)==Action::JournalPrevious);
  volume.mode=Mode::List;volume.selected=0;
  assert(volume.handle(Key::Down,Event::Short,qnh,avg,false,true)==Action::None&&volume.selected==1);
  std::puts("PASS: Bounce2, gestures, eleven-item user menu, RU/EN selection, calibration hidden, battery read-only, clock, flight and journal controls");
}
