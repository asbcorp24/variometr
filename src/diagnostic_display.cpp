#include "i18n.h"
#include "diagnostic_display.h"
#include "russian_gfx.h"
#include "display_panel.h"
#include "hardware_config.h"
#include <Arduino.h>
#include <Adafruit_ILI9341.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace screen {
namespace {
constexpr uint16_t Background = ILI9341_WHITE;
constexpr uint16_t Foreground = ILI9341_BLACK;
constexpr uint16_t Selection = 0xDEFB; // Light grey keeps black labels readable.
ru::Display<DisplayPanel> tft;
bool started = false;
int page = -1;
char values[RowCount][96] = {"ОЖИДАНИЕ","ОЖИДАНИЕ","ОЖИДАНИЕ","ОЖИДАНИЕ","ОЖИДАНИЕ","ЗАПУСК"};
char cache[24][192] = {};
char batteryPrevious[80] = {};
char menuPrevious[384] = {};
const char *labels[RowCount] = {i18n::tr("ДАВЛЕНИЕ / ТЕМПЕРАТУРА"), i18n::tr("BMI160 УСКОРЕНИЕ XYZ"), i18n::tr("BMI160 ВРАЩЕНИЕ XYZ"),
  i18n::tr("МАГНИТНОЕ ПОЛЕ XYZ"), i18n::tr("ЧАСЫ (! = НУЖНА НАСТРОЙКА)"), i18n::tr("ДИАГНОСТИКА")};
bool large() { return tft.width() >= 320; }
void text(int x, int y, int size, uint16_t color, const char *value) {
  value=i18n::tr(value);
  while(size>1&&ru::length(value)*6*size>unsigned(tft.width()-x-8))--size;
  tft.setTextSize(size); tft.setTextColor(color); tft.setCursor(x,y); tft.print(value);
}
void clear() {
  tft.fillScreen(Background);
  memset(cache,0,sizeof(cache)); batteryPrevious[0] = menuPrevious[0] = 0;
}
bool header(int target, const char *title, bool force) {
  static i18n::Language paintedLanguage=i18n::Language::Russian;
  if(paintedLanguage!=i18n::language()){force=true;paintedLanguage=i18n::language();}
  if (page != target) force = true;
  page = target;
  if (force) {
    clear(); text(8,8,ru::length(i18n::tr(title))*12>unsigned(tft.width()-100)?1:2,Foreground,title);
    tft.drawFastHLine(8,large()?37:25,tft.width()-16,Foreground);
  }
  return force;
}
void footer(const char *value) { text(8,tft.height()-15,1,Foreground,value); }
void field(int key, int x, int y, int w, int h, int size, uint16_t color, const char *value, bool force) {
  value=i18n::tr(value);
  if (!force && strcmp(cache[key],value)==0) return;
  snprintf(cache[key],sizeof(cache[key]),"%s",value);
  tft.fillRect(x,y,w,h,Background);
  while (size > 1 && ru::length(value)*6*size > unsigned(w)) --size;
  text(x,y,size,color,value);
}
void speedGauge(float velocity,bool valid,bool force) {
  const bool big=large();
  const int x=tft.width()-43,top=big?80:46,bottom=big?266:196;
  const int mid=(top+bottom)/2,half=(bottom-top)/2-2;
  const float limited=valid?fmaxf(-2.0f,fminf(2.0f,velocity)):0;
  const int level=lroundf(limited*half/2.0f);
  static int previous=0;static bool previousValid=false;
  if(!force&&previous==level&&previousValid==valid)return;
  previous=level;previousValid=valid;
  tft.fillRect(x-1,top-10,43,bottom-top+23,Background);
  tft.drawRect(x,top,14,bottom-top+1,Foreground);
  if(valid&&level>0)tft.fillRect(x+2,mid-level,10,level,Foreground);
  if(valid&&level<0)tft.fillRect(x+2,mid+1,10,-level,Foreground);
  for(int i=-2;i<=2;++i){const int y=mid-i*(bottom-top)/4;tft.drawFastHLine(x+14,y,4,Foreground);}
  tft.drawFastHLine(x-2,mid,20,Foreground);
  text(x+20,top-3,1,Foreground,"+2");
  text(x+20,mid-3,1,Foreground,valid?"0":"?");
  text(x+20,bottom-3,1,Foreground,"-2");
  text(x,top-12,1,Foreground,i18n::tr("м/с"));
}
void duration(char *out, size_t size, uint64_t ms) {
  const unsigned long seconds=ms/1000;
  snprintf(out,size,"%02lu:%02lu:%02lu",seconds/3600,(seconds/60)%60,seconds%60);
}
const char *ending(flightlog::End end) {
  switch(end) {
    case flightlog::End::Active: return i18n::tr("ИДЁТ ЗАПИСЬ");
    case flightlog::End::Manual: return i18n::tr("ЗАВЕРШЁН");
    case flightlog::End::PowerLoss: return i18n::tr("ОБРЫВ ПИТАНИЯ / НЕ ЗАВЕРШЁН");
    case flightlog::End::StorageFull: return i18n::tr("ПАМЯТЬ ЗАПОЛНЕНА");
    default: return i18n::tr("ОШИБКА ЗАПИСИ");
  }
}
void zoneText(char *out,size_t size,int minutes) {
  const int a=minutes<0?-minutes:minutes;
  snprintf(out,size,"UTC%c%02d:%02d",minutes<0?'-':'+',a/60,a%60);
}
}
void set(Row row,const char *format,...) {
  va_list args; va_start(args,format); vsnprintf(values[row],sizeof(values[row]),i18n::tr(format),args); va_end(args);
}
void drawBattery(const battery::State &state) {
  if(!started) return;
  const bool bad=state.mode==battery::Mode::Error;
  const bool known=state.mode==battery::Mode::Measured && std::isfinite(state.percent);
  char percent[20],detail[32],signature[80];
  if(known) snprintf(percent,sizeof(percent),"%s%d%%",state.estimated?"~":"",int(state.percent+0.5f));
  else strcpy(percent,"--%");
  if(bad) strcpy(detail,i18n::tr("ОШИБКА"));
  else if(!std::isfinite(state.voltage)) strcpy(detail,i18n::tr("НЕТ ДАННЫХ"));
  else snprintf(detail,sizeof(detail),i18n::tr("%.2f В"),state.voltage);
  snprintf(signature,sizeof(signature),"%s %s",percent,detail);
  if(strcmp(signature,batteryPrevious)==0) return;
  strcpy(batteryPrevious,signature);
  const int x=tft.width()-86;
  const uint16_t color=Foreground;
  tft.fillRect(x,2,84,22,Background);
  tft.drawRect(x+2,4,19,10,color); tft.fillRect(x+21,7,2,4,color);
  if(known) { const int w=int(state.percent*15/100+0.5f); if(w>0)tft.fillRect(x+4,6,w,6,color); }
  text(x+27,4,1,color,percent); text(x+27,15,1,color,detail);
}
void draw(bool force) {
  if(!started)return;
  force=header(0,i18n::tr("ДИАГНОСТИКА"),force);
  const int top=large()?56:35,step=large()?60:40;
  if(force) {
    for(int i=0;i<RowCount;++i) text(8,top+i*step,1,Foreground,labels[i]);
    footer(i18n::tr("НАЗАД: ЭКРАН  ОК: НАСТРОЙКИ"));
  }
  for(int i=0;i<RowCount;++i)
    field(i,8,top+14+i*step,tft.width()-16,large()?24:16,large()?2:1,Foreground,values[i],force);
}
void drawVario(const vario::Filter &f,uint32_t now,bool sound,const FlightJournal &journal,bool force,uint8_t volume) {
  if(!started)return;
  force=header(1,"",force); // Keep top right battery, omit the old title.
  const bool big=large(),fresh=f.fresh(now),ready=f.ready(now);
  const int contentRight=tft.width()-50,secondColumn=big?144:100;
  char s[11][128] = {};
  if(ready) { snprintf(s[0],sizeof(s[0]),"%+.1f",f.velocity); snprintf(s[1],sizeof(s[1]),"%+.1f",f.average); }
  else { strcpy(s[0],fresh?i18n::tr("ЖДИТЕ"):"---"); strcpy(s[1],"---"); }
  if(fresh)snprintf(s[2],sizeof(s[2]),"%.0f",f.height);else strcpy(s[2],"---");
  const auto &r=journal.active()?journal.current():journal.record(0);
  const bool recorded=r.id!=0;
  if(recorded){
    snprintf(s[3],sizeof(s[3]),"%+.1f",r.maxClimb);
    snprintf(s[4],sizeof(s[4]),"%+.1f",r.minClimb);
  }else{strcpy(s[3],"---");strcpy(s[4],"---");}
  snprintf(s[5],sizeof(s[5]),i18n::tr("t = %.0f с"),f.averageSeconds);
  snprintf(s[6],sizeof(s[6]),"%s",values[Rtc]);
  snprintf(s[7],sizeof(s[7]),"%s | %s",ready?i18n::tr("ГОТОВ"):fresh?i18n::tr("ПРОГРЕВ"):i18n::tr("ОШИБКА БАРО"),sound?i18n::tr("ЗВУК ВКЛ"):i18n::tr("БЕЗ ЗВУКА"));
  char time[24];duration(time,sizeof(time),recorded?r.durationMs:0);
  snprintf(s[8],sizeof(s[8]),i18n::tr("ВРЕМЯ ПОЛЁТА %s"),time);
  if(!journal.ready() || journal.error()[0])snprintf(s[9],sizeof(s[9]),"%s",journal.error());
  strcpy(s[10],journal.active()?i18n::tr("ИДЁТ ЗАПИСЬ"):recorded?i18n::tr("ПОСЛЕДНИЙ ПОЛЁТ"):i18n::tr("ПОЛЁТ НЕ НАЧАТ"));
  if(force){
    text(8,big?71:45,big?2:1,Foreground,i18n::tr("ВЕРТ. СКОРОСТЬ м/с"));
    text(8,big?158:112,big?2:1,Foreground,i18n::tr("Vt, м/с"));
    text(8,big?202:144,big?2:1,Foreground,i18n::tr("ВЫСОТА, м"));
    text(8,big?286:208,1,Foreground,i18n::tr("МАКС., м/с"));
    text(big?164:124,big?286:208,1,Foreground,i18n::tr("МИН., м/с"));
    footer(i18n::tr("НАЗАД: ЭКРАН  ОК: НАСТРОЙКИ"));
  }
  const int x[11]={8,secondColumn,8,8,big?164:124,8,8,8,8,8,8};
  const int y[11]={big?99:62,big?155:109,big?226:160,big?306:221,big?306:221,big?350:246,big?421:280,big?48:28,big?384:262,big?447:292,big?369:251};
  const int w[11]={contentRight-8,contentRight-secondColumn,contentRight-8,big?140:110,big?148:108,tft.width()-16,tft.width()-16,tft.width()-16,tft.width()-16,tft.width()-16,tft.width()-16};
  const int sizes[11]={big?5:4,big?3:2,big?6:5,big?3:2,big?3:2,big?2:1,big?2:1,1,big?2:1,1,1};
  for(int i=0;i<11;++i){
    // On the smaller legacy display, t and recording status share one row.
    if(!big&&i==10)continue;
    field(i,x[i],y[i],w[i],sizes[i]*8,sizes[i],Foreground,s[i],force);
  }
  char volumeText[48];snprintf(volumeText,sizeof(volumeText),i18n::tr("ГРОМКОСТЬ %u%%"),unsigned(volume)*10);
  field(11,8,6,tft.width()-100,16,big?2:1,Foreground,volumeText,force);
  speedGauge(f.velocity,ready,force);
}
void drawJournal(const FlightJournal &journal,size_t index,const DeviceClock &clock,const char *notice,bool force) {
  if(!started)return;
  force=header(4,i18n::tr("ЖУРНАЛ"),force);
  const bool big=large();
  const int top=big?56:37,dy=big?31:22,w=tft.width()-16;
  char rows[13][160]={},time[32];
  if(journal.active()) {
    duration(time,sizeof(time),journal.current().durationMs);
    snprintf(rows[0],sizeof(rows[0]),i18n::tr("ЗАПИСЬ #%lu  %s"),static_cast<unsigned long>(journal.current().id),time);
  } else strcpy(rows[0],i18n::tr("ЗАПИСЬ ОСТАНОВЛЕНА"));
  uint64_t total=0;unsigned complete=0;
  for(size_t i=0;i<journal.count();++i){total+=journal.record(i).durationMs;if(journal.record(i).end==flightlog::End::Manual)++complete;}
  snprintf(rows[1],sizeof(rows[1]),i18n::tr("ВСЕГО: %u  ЗАВЕРШЕНО: %u"),unsigned(journal.count()),complete);
  duration(time,sizeof(time),total);
  snprintf(rows[2],sizeof(rows[2]),i18n::tr("ОБЩЕЕ ВРЕМЯ: %s"),time);
  if(!journal.ready())strcpy(rows[3],i18n::tr("ПАМЯТЬ НЕДОСТУПНА"));
  else if(!journal.count())strcpy(rows[3],i18n::tr("ПОЛЁТОВ ПОКА НЕТ"));
  else {
    if(index>=journal.count())index=journal.count()-1;
    const auto &r=journal.record(index);
    snprintf(rows[3],sizeof(rows[3]),i18n::tr("ПОЛЁТ #%lu  %u/%u"),static_cast<unsigned long>(r.id),unsigned(index+1),unsigned(journal.count()));
    if(r.clockTrusted) {
      const auto d=calendar::civil(r.startUtc+int64_t(clock.zoneMinutes)*60);
      char zone[24];zoneText(zone,sizeof(zone),clock.zoneMinutes);
      snprintf(rows[4],sizeof(rows[4]),"%04d-%02d-%02d %02d:%02d:%02d %s",d.year,d.month,d.day,d.hour,d.minute,d.second,zone);
    } else strcpy(rows[4],i18n::tr("ДАТА НЕ ЗАДАНА"));
    duration(time,sizeof(time),r.durationMs);snprintf(rows[5],sizeof(rows[5]),i18n::tr("ДЛИТЕЛЬНОСТЬ %s"),time);
    snprintf(rows[6],sizeof(rows[6]),i18n::tr("МАКС. ВЫСОТА %.1f м"),r.maxAltitude);
    snprintf(rows[7],sizeof(rows[7]),i18n::tr("МАКС. НАБОР %.1f м"),r.maxGain);
    snprintf(rows[8],sizeof(rows[8]),i18n::tr("НАБОР %+.1f / СПУСК %+.1f м/с"),r.maxClimb,r.minClimb);
    snprintf(rows[9],sizeof(rows[9]),"%s",ending(r.end));
  }
  strcpy(rows[10],i18n::tr("ВВЕРХ/ВНИЗ: ДРУГОЙ ПОЛЁТ"));
  snprintf(rows[11],sizeof(rows[11]),"%s",journal.error()[0]?journal.error():notice?notice:"");
  strcpy(rows[12],journal.active()?i18n::tr("ОК: ЗАВЕРШИТЬ ЗАПИСЬ"):i18n::tr("ОК: НАЧАТЬ ЗАПИСЬ"));
  for(int i=0;i<13;++i) {
    const int y=i<3?top+i*17:i<10?top+60+(i-3)*dy:i==10?tft.height()-81:i==11?tft.height()-65:tft.height()-49;
    const int size=big&&((i>=3&&i<=9)||i==12)?2:1;
    const uint16_t color=Foreground;
    field(i,8,y,w,size*8,size,color,rows[i],force);
  }
  if(force){text(8,tft.height()-33,1,Foreground,i18n::tr("ДОЛГОЕ ОК: НАСТРОЙКИ"));footer(i18n::tr("НАЗАД: СЛЕДУЮЩИЙ ЭКРАН"));}
}
void drawMenu(const buttons::Menu &menu,double /*qnh*/,double average,bool sound,const char *notice,bool testRunning,
              const FlightJournal &journal,size_t /*journalIndex*/,const DeviceClock &clock,const battery::State &battery,bool force) {
  if(!started)return;
  const bool big=large();
  static i18n::Language menuLanguage=i18n::Language::Russian;
  if(menuLanguage!=i18n::language()){force=true;menuLanguage=i18n::language();}
  char signature[384];
  snprintf(signature,sizeof(signature),"%d/%d/%.2f/%d/%d/%d/%d/%.0f/%s",int(menu.mode),menu.selected,
           menu.draft,menu.confirm,sound,testRunning,journal.active(),average,notice);
  size_t used=strlen(signature);
  if(menu.mode==buttons::Mode::Clock)
    snprintf(signature+used,sizeof(signature)-used,"/%d/%d/%d/%d/%d/%d/%d",menu.date.year,
             menu.date.month,menu.date.day,menu.date.hour,menu.date.minute,menu.date.second,menu.dateField);
  if(menu.mode==buttons::Mode::BatteryCells)
    snprintf(signature+used,sizeof(signature)-used,"/%d/%.2f/%.1f/%.1f/%.3f",int(battery.source),
             battery.voltage,battery.percent,battery.gaugePercent,battery.currentAmps);
  if(page!=2)force=true;
  if(!force&&strcmp(signature,menuPrevious)==0)return;
  static buttons::Mode paintedMode=buttons::Mode::Closed;
  static int paintedWindow=-1,paintedSelection=-1;
  static char paintedRows[buttons::MenuCount][80]={};
  const int visible=big?9:6,window=menu.selected/visible;
  if(menu.mode!=paintedMode||(menu.mode==buttons::Mode::List&&window!=paintedWindow))force=true;
  paintedMode=menu.mode;paintedWindow=window;
  const char *title=menu.mode==buttons::Mode::Clock?i18n::tr("ДАТА И ВРЕМЯ"):i18n::tr("НАСТРОЙКИ");
  // Sensor samples, clock ticks and journal checkpoints cannot clear the list.
  const bool partialList=menu.mode==buttons::Mode::List||menu.mode==buttons::Mode::BatteryCells;
  header(2,title,force||!partialList);strcpy(menuPrevious,signature);
  const int top=big?60:42,step=big?38:30;
  if(menu.mode==buttons::Mode::List) {
    char rows[buttons::MenuCount][80];
    snprintf(rows[0],sizeof(rows[0]),i18n::tr("t = %.0f с"),average);
    snprintf(rows[1],sizeof(rows[1]),i18n::tr("ЗВУК %s"),sound?i18n::tr("ВКЛ"):i18n::tr("ВЫКЛ"));
    strcpy(rows[2],i18n::tr("ТЕСТ ПИЩАЛКИ"));strcpy(rows[3],i18n::tr("ДАТА И ВРЕМЯ"));strcpy(rows[4],i18n::tr("ЧАСОВОЙ ПОЯС"));
    strcpy(rows[5],journal.active()?i18n::tr("ЗАВЕРШИТЬ ПОЛЁТ"):i18n::tr("НАЧАТЬ ПОЛЁТ"));strcpy(rows[6],i18n::tr("ЖУРНАЛ ПОЛЁТОВ"));
    strcpy(rows[7],i18n::tr("АККУМУЛЯТОР"));strcpy(rows[8],i18n::tr("ОЧИСТИТЬ ЛОГИ"));strcpy(rows[9],i18n::tr("ЯЗЫК / LANGUAGE"));strcpy(rows[10],i18n::tr("НАЗАД"));
    const int first=window*visible;
    for(int i=first;i<buttons::MenuCount&&i<first+visible;++i) {
      const int y=top+(i-first)*step;
      if(!force&&i!=menu.selected&&i!=paintedSelection&&strcmp(paintedRows[i],rows[i])==0)continue;
      if(!force&&i==menu.selected&&i==paintedSelection&&strcmp(paintedRows[i],rows[i])==0)continue;
      tft.fillRect(4,y-4,tft.width()-8,28,i==menu.selected?Selection:Background);
      text(8,y,2,Foreground,rows[i]);
      strcpy(paintedRows[i],rows[i]);
    }
    char position[40];snprintf(position,sizeof(position),i18n::tr("%d/%d  ВВЕРХ/ВНИЗ: ВЫБОР"),menu.selected+1,buttons::MenuCount);
    field(23,8,tft.height()-49,tft.width()-16,8,1,Foreground,position,force);
    field(22,8,tft.height()-33,tft.width()-16,8,1,Foreground,notice?notice:"",force);
    if(force)footer(i18n::tr("ОК: ПРИНЯТЬ  НАЗАД: ОТМЕНА"));
    paintedSelection=menu.selected;
    return;
  } else if(menu.mode==buttons::Mode::Language) {
    text(8,top,2,Foreground,i18n::tr("ЯЗЫК / LANGUAGE"));
    const char *choices[]={i18n::tr("РУССКИЙ"),"English"};
    for(int i=0;i<2;++i){
      if(int(menu.draft)==i)tft.fillRect(4,top+44+i*40,tft.width()-8,30,Selection);
      text(12,top+50+i*40,2,Foreground,choices[i]);
    }
  } else if(menu.mode==buttons::Mode::Clock) {
    const char *names[]={i18n::tr("ГОД"),i18n::tr("МЕСЯЦ"),i18n::tr("ДЕНЬ"),i18n::tr("ЧАСЫ"),i18n::tr("МИНУТЫ"),i18n::tr("СЕКУНДЫ")};
    const int v[]={menu.date.year,menu.date.month,menu.date.day,menu.date.hour,menu.date.minute,menu.date.second};
    for(int i=0;i<6;++i) {
      if(i==menu.dateField)tft.fillRect(4,top+i*step-4,tft.width()-8,28,Selection);
      char row[64];snprintf(row,sizeof(row),"%s: %02d",names[i],v[i]);text(8,top+i*step,2,Foreground,row);
    }
    text(8,tft.height()-49,1,Foreground,i18n::tr("ОК: СЛЕДУЮЩЕЕ / СОХРАНИТЬ"));
  } else if(menu.mode==buttons::Mode::Timezone) {
    text(8,top,2,Foreground,i18n::tr("ЧАСОВОЙ ПОЯС"));
    char zone[32];zoneText(zone,sizeof(zone),int(menu.draft));text(8,top+48,big?3:2,Foreground,zone);
    text(8,top+100,1,Foreground,i18n::tr("ВВЕРХ/ВНИЗ: ШАГ 15 МИНУТ"));
    text(8,top+122,1,Foreground,"UTC -12:00 ... +14:00");
    text(8,top+144,1,Foreground,i18n::tr("ВРЕМЯ В ЖУРНАЛЕ ХРАНИТСЯ В UTC"));
  } else if(menu.mode==buttons::Mode::ConfirmZero||menu.mode==buttons::Mode::ConfirmFlight||menu.mode==buttons::Mode::ConfirmClearLogs) {
    const char *prompt=menu.mode==buttons::Mode::ConfirmClearLogs?i18n::tr("ОЧИСТИТЬ ЖУРНАЛ?"):menu.mode==buttons::Mode::ConfirmZero?i18n::tr("ОБНУЛИТЬ ВЫСОТУ?"):journal.active()?i18n::tr("ЗАВЕРШИТЬ ПОЛЁТ?"):i18n::tr("НАЧАТЬ ПОЛЁТ?");
    text(8,top,2,Foreground,prompt);
    if(menu.mode==buttons::Mode::ConfirmFlight&&!clock.trusted(millis()))text(8,top+40,1,Foreground,i18n::tr("ДАТА НЕ ЗАДАНА: ЖУРНАЛ БЕЗ ДАТЫ"));
    if(menu.mode==buttons::Mode::ConfirmClearLogs) {
      text(8,top+40,1,Foreground,i18n::tr("ВСЕ ПОЛЁТЫ БУДУТ УДАЛЕНЫ"));
      text(8,top+58,1,Foreground,i18n::tr("ВОССТАНОВЛЕНИЕ НЕВОЗМОЖНО"));
    }
    tft.fillRect(menu.confirm?tft.width()/2+4:4,top+88,tft.width()/2-8,32,Selection);
    text(20,top+96,2,Foreground,i18n::tr("НЕТ"));text(tft.width()/2+20,top+96,2,Foreground,i18n::tr("ДА"));
  } else if(menu.mode==buttons::Mode::BuzzerTest) {
    text(8,top,2,Foreground,i18n::tr("ТЕСТ ПИЩАЛКИ"));text(8,top+42,2,Foreground,testRunning?i18n::tr("ЗВУЧИТ..."):i18n::tr("ТЕСТ ЗАВЕРШЁН"));
    text(8,top+90,1,Foreground,i18n::tr("ИМПУЛЬС, ЗАТЕМ 700/1400/2100 Гц"));
    text(8,top+112,1,Foreground,i18n::tr("ПОСЛЕ ТЕСТА ЗВУК ВАРИО ВЫКЛЮЧЕН"));
  } else {
    const bool cells=menu.mode==buttons::Mode::BatteryCells,q=menu.mode==buttons::Mode::Qnh;
    text(8,top,2,Foreground,cells?i18n::tr("АККУМУЛЯТОР"):q?i18n::tr("QNH / гПа"):i18n::tr("t / с"));
    char value[40];snprintf(value,sizeof(value),cells?"%.0fS":q?"%.2f":"%.0f",menu.draft);
    text(8,top+40,4,Foreground,value);
    text(8,top+92,1,Foreground,cells?i18n::tr("ПАРАМЕТРЫ ТОЛЬКО ДЛЯ ПРОСМОТРА"):q?i18n::tr("ШАГ 0.1 гПа, 800..1100"):i18n::tr("ШАГ 1 с, 1..30"));
    if(cells){
      text(8,top+114,1,Foreground,i18n::tr("ТОЛЬКО Li-ion 4.2 В НА ЯЧЕЙКУ"));
      text(8,top+136,1,Foreground,i18n::tr("ПРОЦЕНТ ~: ОЦЕНКА ПО НАПРЯЖЕНИЮ"));
      if(!std::isfinite(battery.voltage))strcpy(value,i18n::tr("НЕТ ДАННЫХ ДАТЧИКА"));
      else if(std::isfinite(battery.currentAmps))snprintf(value,sizeof(value),i18n::tr("%.2f В  %.3f А"),battery.voltage,battery.currentAmps);
      else snprintf(value,sizeof(value),i18n::tr("%.2f В / ТОК НЕ ЗАДАН"),battery.voltage);
      field(0,8,top+158,tft.width()-16,8,1,Foreground,value,force);
      snprintf(value,sizeof(value),i18n::tr("ЁМКОСТЬ: %u мАч"),BATTERY_CAPACITY_MAH);
      text(8,top+180,1,Foreground,value);
      snprintf(value,sizeof(value),i18n::tr("ДАТЧИК: %s"),battery::sourceName(battery.source));
      field(1,8,top+202,tft.width()-16,8,1,Foreground,value,force);
      if(battery.source==battery::Source::MAX17048&&std::isfinite(battery.gaugePercent)) {
        snprintf(value,sizeof(value),i18n::tr("SOC ДАТЧИКА: %.1f%%"),battery.gaugePercent);
      }else value[0]=0;
      field(2,8,top+218,tft.width()-16,8,1,Foreground,value,force);
    }
  }
  if(notice&&notice[0])text(8,tft.height()-33,1,Foreground,notice);
  footer(menu.mode==buttons::Mode::BatteryCells?i18n::tr("ОК/НАЗАД: ВОЗВРАТ"):menu.mode==buttons::Mode::BuzzerTest?i18n::tr("ОК/НАЗАД: СТОП И ВОЗВРАТ"):i18n::tr("ОК: ПРИНЯТЬ  НАЗАД: ОТМЕНА"));
}
void drawCompass(const compass::Heading &heading,uint32_t now,bool force) {
  if(!started)return;
  force=header(3,i18n::tr("КОМПАС"),force);
  const bool big=large(),fresh=heading.fresh(now);
  const int degrees=fresh?int(heading.degrees+0.5f)%360:-1;
  static int oldDegrees=-2;
  if(force){text(8,big?48:30,1,Foreground,i18n::tr("БЕЗ КАЛИБРОВКИ. ДЕРЖИТЕ РОВНО."));footer(i18n::tr("НАЗАД: ЭКРАН  ОК: НАСТРОЙКИ"));}
  if(!force&&degrees==oldDegrees)return;
  oldDegrees=degrees;
  static ru::Display<GFXcanvas1> dial(big?256:176,big?256:176);
  if(!dial.getBuffer()){text(8,70,1,Foreground,i18n::tr("НЕТ ПАМЯТИ ДЛЯ КОМПАСА"));return;}
  const int D=dial.width(),c=D/2,R=c-9;
  dial.fillScreen(0);dial.drawCircle(c,c,R,1);dial.fillTriangle(c-6,1,c+6,1,c,10,1);
  if(fresh){
    for(int bearing=0;bearing<360;bearing+=15){const float a=(bearing-degrees)*PI/180;
      const int inner=R-(bearing%90==0?12:6);
      dial.drawLine(c+lroundf(sinf(a)*inner),c-lroundf(cosf(a)*inner),c+lroundf(sinf(a)*(R-1)),c-lroundf(cosf(a)*(R-1)),1);}
    const char *names[]={i18n::tr("С"),i18n::tr("В"),i18n::tr("Ю"),i18n::tr("З")};dial.setTextSize(big?3:2);dial.setTextColor(1);
    for(int i=0;i<4;++i){const float a=(i*90-degrees)*PI/180;dial.setCursor(c-(big?9:6)+lroundf(sinf(a)*(R-25)),c-(big?12:8)-lroundf(cosf(a)*(R-25)));dial.print(names[i]);}
    dial.drawLine(c,c+14,c,c-15,1);dial.fillTriangle(c,c-22,c-6,c-11,c+6,c-11,1);
  }else{dial.setTextSize(1);dial.setTextColor(1);dial.setCursor(c-30,c-4);dial.print(i18n::tr("НЕТ ДАННЫХ"));}
  uint16_t line[256];const auto *bits=dial.getBuffer();
  for(int y=0;y<D;++y){for(int x=0;x<D;++x)line[x]=(bits[y*(D/8)+x/8]&(0x80>>(x%8)))?Foreground:Background;
    tft.drawRGBBitmap((tft.width()-D)/2,(big?74:58)+y,line,D,1);}
  char value[48];const char *names[]={i18n::tr("С"),i18n::tr("СВ"),i18n::tr("В"),i18n::tr("ЮВ"),i18n::tr("Ю"),i18n::tr("ЮЗ"),i18n::tr("З"),i18n::tr("СЗ")};
  if(fresh)snprintf(value,sizeof(value),i18n::tr("%03d гр.  %s"),degrees,names[((degrees+22)/45)%8]);else strcpy(value,i18n::tr("--- гр."));
  field(20,16,big?365:263,tft.width()-32,big?32:24,big?3:2,Foreground,value,true);
}
void geometryTest(uint8_t rotation){
  if(!started)return;
  tft.setRotation(rotation);clear();page=-1;
  const int w=tft.width(),h=tft.height();
  tft.drawRect(0,0,w,h,Foreground);
  for(int y=20;y<h-1;y+=20)tft.drawFastHLine(1,y,w-2,ILI9341_BLUE);
  tft.fillRect(2,2,12,12,ILI9341_RED);tft.fillRect(w-14,2,12,12,ILI9341_GREEN);
  tft.fillRect(2,h-14,12,12,ILI9341_BLUE);tft.fillRect(w-14,h-14,12,12,ILI9341_YELLOW);
  char value[40];snprintf(value,sizeof(value),"R%u: %d x %d",rotation%4,w,h);
  text(20,36,2,Foreground,i18n::tr("ТЕСТ ЭКРАНА"));text(20,66,2,Foreground,value);footer(i18n::tr("g: ПОВОРОТ  t: ВОЗВРАТ"));
  Serial.printf("Display R%u: width=%d height=%d\n",rotation%4,w,h);
}
void endGeometryTest(){tft.setRotation(DisplayPanel::DefaultRotation);page=-1;}
void begin(){
  SPI.begin(18,19,23,27);tft.begin(DisplayPanel::SpiFrequency);tft.setRotation(DisplayPanel::DefaultRotation);tft.setTextWrap(false);
  Serial.printf("Display: width=%d height=%d rotation=%u\n",tft.width(),tft.height(),DisplayPanel::DefaultRotation);
  started=true;draw(true);
}
}
