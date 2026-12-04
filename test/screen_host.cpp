#include "diagnostic_display.h"
#include "i18n.h"
#include "screen_host_panel.h"
#include <cassert>
#include <cstdio>
SerialStub Serial;
SPIStub SPI;
DisplayPanel *DisplayPanel::instance=nullptr;
bool FlightJournal::begin(){ready_=true;return true;}
bool FlightJournal::start(uint32_t now,int64_t utc,bool trusted,int zone,float qnh,float height){
  flightlog::Record r;r.id=1;r.startUtc=utc;r.clockTrusted=trusted;r.zoneMinutes=zone;r.qnh=qnh;r.startAltitude=r.maxAltitude=height;
  r.maxAltitude=1320;r.maxGain=340;r.maxClimb=5.7;r.minClimb=-3.1;r.durationMs=136000;
  session_.begin(r,now);records_[0]=r;count_=1;return true;
}
const flightlog::Record &FlightJournal::record(size_t)const{return records_[0];}
int main(){
  screen::begin();
  FlightJournal journal;journal.begin();journal.start(0,1792411200,true,180,1013.25,980);
  DeviceClock clock;battery::State battery;battery.updateIna(3.9,0.35,1,10000);
  vario::Filter f;for(uint32_t t=0;t<=10000;t+=100)f.update(100000-t*0.01,t);
  screen::set(screen::Rtc,"2026-10-19 15:30:45");
  screen::drawVario(f,10000,true,journal,true);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/vario.bmp");
  FlightJournal noFlights;noFlights.begin();
  screen::drawVario(f,10000,true,noFlights,true);screen::drawBattery(battery);
  DisplayPanel::instance->save(".pio/ui/vario_no_flights.bmp");
  screen::drawVario(f,10000,true,journal,true);screen::drawBattery(battery);
  screen::drawVario(f,10000,true,journal,false,5);screen::drawBattery(battery);
  DisplayPanel::instance->save(".pio/ui/vario_volume.bmp");
  // Scale grows up/down from zero, caps at 2 m/s, clears on stale input.
  const int gx=320-43+5,gy=(80+266)/2;
  f.velocity=1;screen::drawVario(f,10000,true,journal,false);
  assert(DisplayPanel::instance->pixel(gx,gy-20)==0&&DisplayPanel::instance->pixel(gx,gy-70)==0xFFFF);
  f.velocity=2;screen::drawVario(f,10000,true,journal,false);
  assert(DisplayPanel::instance->pixel(gx,90)==0);
  DisplayPanel::instance->save(".pio/ui/vario_climb.bmp");
  f.velocity=5;screen::drawVario(f,10000,true,journal,false);
  assert(DisplayPanel::instance->pixel(gx,90)==0);
  f.velocity=-1;screen::drawVario(f,10000,true,journal,false);
  assert(DisplayPanel::instance->pixel(gx,gy+20)==0&&DisplayPanel::instance->pixel(gx,gy-20)==0xFFFF);
  f.velocity=-2;screen::drawVario(f,10000,true,journal,false);
  assert(DisplayPanel::instance->pixel(gx,256)==0);
  DisplayPanel::instance->save(".pio/ui/vario_sink.bmp");
  f.velocity=0;screen::drawVario(f,10000,true,journal,false);
  assert(DisplayPanel::instance->pixel(gx,gy-20)==0xFFFF&&DisplayPanel::instance->pixel(gx,gy+20)==0xFFFF);
  f.velocity=2;screen::drawVario(f,50000,true,journal,false);
  assert(DisplayPanel::instance->pixel(gx,90)==0xFFFF);
  compass::Heading heading;heading.update(0,100,10000);screen::drawCompass(heading,10000,true);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/compass.bmp");
  buttons::Menu menu;menu.mode=buttons::Mode::List;
  auto draw=[&](const char *path){screen::drawMenu(menu,1013.25,10,true,"",false,journal,0,clock,battery,true);screen::drawBattery(battery);DisplayPanel::instance->save(path);};
  draw(".pio/ui/menu.bmp");
  DisplayPanel::instance->drawn=0;
  auto changedBattery=battery;changedBattery.updateIna(3.7,0.1,1,11000);
  screen::drawMenu(menu,1013.25,10,true,"",false,journal,0,clock,changedBattery,false);
  assert(DisplayPanel::instance->drawn==0); // Live battery must not repaint the settings list.
  menu.selected=1;
  screen::drawMenu(menu,1013.25,10,true,"",false,journal,0,clock,changedBattery,false);
  assert(DisplayPanel::instance->drawn>0&&DisplayPanel::instance->drawn<30000); // Only two rows.
  screen::drawBattery(changedBattery);DisplayPanel::instance->save(".pio/ui/menu_selection.bmp");
  menu.selected=10;draw(".pio/ui/menu_last.bmp");
  menu.mode=buttons::Mode::Clock;menu.date.year=2026;menu.date.month=10;menu.date.day=19;menu.dateField=4;draw(".pio/ui/clock.bmp");
  screen::drawJournal(journal,0,clock,"",true);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/journal.bmp");
  FlightJournal empty;empty.begin();screen::drawJournal(empty,0,clock,"",true);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/journal_empty.bmp");
  screen::drawJournal(journal,0,clock,"ЗАПИСЬ ПОЛЁТА НАЧАТА",false);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/journal_updated.bmp");
  menu.mode=buttons::Mode::Timezone;menu.draft=330;draw(".pio/ui/timezone.bmp");
  menu.mode=buttons::Mode::BatteryCells;menu.draft=1;draw(".pio/ui/battery.bmp");
  battery.update(0x0011,49920,25600,10000);
  menu.mode=buttons::Mode::BatteryCells;draw(".pio/ui/battery_max17048.bmp");
  assert(std::fabs(battery.percent-75)<0.01f&&battery.gaugePercent==100);
  battery.update(0x0011,47360,25600,11000);
  screen::drawMenu(menu,1013.25,10,true,"",false,journal,0,clock,battery,false);
  screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/battery_max17048_discharge.bmp");
  menu.mode=buttons::Mode::ConfirmFlight;draw(".pio/ui/flight_confirm.bmp");
  menu.mode=buttons::Mode::ConfirmClearLogs;draw(".pio/ui/clear_logs.bmp");
  screen::draw(true);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/diagnostics.bmp");
  screen::drawVario(f,10000,true,journal,true);
  screen::drawVario(f,50000,false,journal,false); // Erase old values onto white when readings go stale.
  screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/vario_stale.bmp");
  heading.update(100,0,10100);screen::drawCompass(heading,10100,true);
  heading.update(0,-100,10200);screen::drawCompass(heading,10200,false);
  screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/compass_updated.bmp");
  menu.mode=buttons::Mode::Language;menu.draft=1;draw(".pio/ui/language_ru.bmp");
  i18n::setLanguage(1);
  screen::drawVario(f,10000,true,journal,false,5);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/vario_en.bmp");
  screen::drawCompass(heading,10200,false);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/compass_en.bmp");
  screen::draw(false);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/diagnostics_en.bmp");
  screen::drawJournal(journal,0,clock,"",false);screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/journal_en.bmp");
  menu.mode=buttons::Mode::List;menu.selected=0;draw(".pio/ui/menu_en.bmp");
  menu.selected=9;draw(".pio/ui/menu_language_en.bmp");
  menu.mode=buttons::Mode::Language;menu.draft=0;draw(".pio/ui/language_en.bmp");
  menu.mode=buttons::Mode::Clock;draw(".pio/ui/clock_en.bmp");
  menu.mode=buttons::Mode::BatteryCells;menu.draft=1;draw(".pio/ui/battery_en.bmp");
  menu.mode=buttons::Mode::ConfirmClearLogs;draw(".pio/ui/clear_logs_en.bmp");
  i18n::setLanguage(0);menu.mode=buttons::Mode::List;menu.selected=9;
  screen::drawMenu(menu,1013.25,10,true,"",false,journal,0,clock,battery,false);
  screen::drawBattery(battery);DisplayPanel::instance->save(".pio/ui/menu_ru_again.bmp");
  assert(DisplayPanel::instance->clipped==0);
  std::puts("PASS: actual screen renderer, 320x480 pages, white background / black text / grey selection, no clipped pixels; BMP previews in .pio/ui");
}
