// The test runner extracts the actual driver functions from src/main.cpp.
#include "compass.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
constexpr int QMC5883P_MODE_SUSPEND=0,QMC5883P_MODE_CONTINUOUS=3,QMC5883P_ODR_50HZ=1;
constexpr int QMC5883P_OSR_8=0,QMC5883P_DSR_1=0,QMC5883P_RANGE_8G=2,QMC5883P_SETRESET_ON=0;
constexpr int QMC5883P_REG_CONTROL1=0x0a,QMC5883P_REG_STATUS=9;
constexpr uint8_t QMCP_ADDRESS=0x2c,QMC_ADDRESS=0x0d,HMC_ADDRESS=0x1e;
static uint32_t now=1000;
unsigned long millis(){return now;}
void delay(int){}
struct Bus{bool present=true;void beginTransmission(uint8_t a){assert(a==QMCP_ADDRESS);}int endTransmission(){return present?0:2;}}magnetWire;
struct Logger{void println(const char*){}template<class... T>void printf(const char*,T...) {}}Serial;
static uint8_t id=0x80,status=1,ctrl1=0,ctrl2=0;
static int failReg=-1;
static bool blockWrites=false;
bool readBytes(uint8_t a,uint8_t reg,uint8_t *bytes,size_t n,Bus&){
  assert(a==QMCP_ADDRESS);if(reg==failReg)return false;
  if(reg==0){assert(n==1);*bytes=id;}
  else if(reg==9){assert(n==1);*bytes=status;}
  else if(reg==10){assert(n==2);bytes[0]=ctrl1;bytes[1]=ctrl2;}
  else assert(false);
  return true;
}
struct Sensor{
  int calls=0,reads=0;bool beginOk=true,dataOk=true;
  int16_t x=100,y=0,z=-300;
  bool begin(int addr,Bus*){assert(addr==QMCP_ADDRESS);++calls;return beginOk;}
  void setMode(int v){if(!blockWrites)ctrl1=(ctrl1&~3)|v;}
  void setODR(int v){if(!blockWrites)ctrl1=(ctrl1&~12)|(v<<2);}
  void setOSR(int v){if(!blockWrites)ctrl1=(ctrl1&~48)|(v<<4);}
  void setDSR(int v){if(!blockWrites)ctrl1=(ctrl1&~192)|(v<<6);}
  void setRange(int v){if(!blockWrites)ctrl2=(ctrl2&~12)|(v<<2);}
  void setSetResetMode(int v){if(!blockWrites)ctrl2=(ctrl2&~3)|v;}
  bool getRawMagnetic(int16_t *a,int16_t *b,int16_t *c){++reads;if(!dataOk)return false;*a=x;*b=y;*c=z;return true;}
}qmcP;
bool qmcPReady=false,qmcReady=false,hmcReady=false;
int currentPage=1,soundStep=-1;uint32_t compassTime=0;
compass::Heading magneticHeading;
#include "qmcp_impl.inc"
int main(){
  magnetWire.present=false;assert(!detectQmcP()&&qmcP.calls==0);
  magnetWire.present=true;id=0;assert(!detectQmcP()&&qmcP.calls==0);
  id=0x80;failReg=0;assert(!detectQmcP()&&qmcP.calls==0);failReg=-1;
  qmcP.beginOk=false;assert(!detectQmcP());qmcP.beginOk=true;
  blockWrites=true;assert(!detectQmcP()&&!qmcPReady);blockWrites=false;
  failReg=10;assert(!detectQmcP()&&!qmcPReady);failReg=-1;
  assert(detectQmcP()&&qmcPReady&&ctrl1==7&&(ctrl2&15)==8);
  int16_t x=0,y=0,z=0;
  status=0;int reads=qmcP.reads;assert(readQmcP(x,y,z)==QmcPRead::NoData&&qmcP.reads==reads);
  status=2;assert(readQmcP(x,y,z)==QmcPRead::Overflow&&qmcP.reads==reads+1);
  status=1;assert(readQmcP(x,y,z)==QmcPRead::Ok&&x==100&&z==-300);
  qmcP.dataOk=false;assert(readQmcP(x,y,z)==QmcPRead::Error);qmcP.dataOk=true;
  failReg=9;assert(readQmcP(x,y,z)==QmcPRead::Error);failReg=-1;
  compassTick(now);assert(magneticHeading.fresh(now));
  status=0;now+=100;compassTick(now);assert(magneticHeading.fresh(now));
  now+=600;compassTick(now);assert(!magneticHeading.fresh(now));
  status=1;compassTick(now+=100);assert(magneticHeading.fresh(now));
  status=2;compassTick(now+=100);assert(!magneticHeading.valid);
  status=1;compassTick(now+=100);assert(magneticHeading.fresh(now));
  failReg=9;compassTick(now+=100);assert(!magneticHeading.valid);
  std::puts("PASS: actual QMC5883P init/read/compass branch; ID, missing chip, I2C faults, readback, signed XYZ, overflow, stale heading");
}
