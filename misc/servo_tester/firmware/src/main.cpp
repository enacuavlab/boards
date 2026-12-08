#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_SSD1306.h>
#include <driver/gpio.h>
#include "pwm_output.h"
#include <esp_sleep.h>
#include <esp_system.h>
#include <sys/time.h>
#include "config.h"
#include "model.h"
#include "retention.h"
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include "captive_dns.h"
#include "web_page.h"
WebServer http(80);
WiFiUDP dns;
// Not a private address: Android skips its portal probe, and shows "no
// Internet" instead of the sign-in prompt, when the probe host resolves to one.
const IPAddress ApAddress(4,3,2,1);
bool network=false,routesReady=false;
using namespace servo;
State state;
Adafruit_SSD1306 oled(128,64,&Wire,-1);
bool displayReady=false,powerOn=false,sleepPending=false;
uint32_t lastActivity=0,sleepRequested=0,lastDraw=0,lastBattery=0,revision=0;
float batteryVoltage=0;
Button buttons[3];
const int buttonPins[]={ENC_SW,M1,M2};
EncoderClicks encoderClicks;
Chord memoryChord;
portMUX_TYPE encoderMux=portMUX_INITIALIZER_UNLOCKED;
volatile int encoderDelta=0;volatile uint8_t encoderPrevious=0;
int encoderRemainder=0;
RTC_DATA_ATTR Saved retained;
int64_t wallUs(){timeval t;gettimeofday(&t,nullptr);return int64_t(t.tv_sec)*1000000+t.tv_usec;}
void IRAM_ATTR encoderISR(){
 static const int8_t table[]={0,-1,1,0,1,0,0,-1,-1,0,0,1,0,1,-1,0};
 uint8_t next=(digitalRead(ENC_A)<<1)|digitalRead(ENC_B);
 portENTER_CRITICAL_ISR(&encoderMux);encoderDelta+=table[(encoderPrevious<<2)|next];encoderPrevious=next;portEXIT_CRITICAL_ISR(&encoderMux);
}
void setPower(bool on){digitalWrite(ENABLE_5V,on==EnableActiveHigh?HIGH:LOW);powerOn=on;}
void updatePWM(){setPwmWaveform(waveform(state));}

void command(Action a,int n=0,bool activity=true){if(sleepPending)return;int oldPulse=state.pulse,oldFrequency=state.frequency;apply(state,a,n);if(activity)lastActivity=millis();++revision;if(oldPulse!=state.pulse||oldFrequency!=state.frequency)updatePWM();}
void requestSleep(){if(!sleepPending){sleepPending=true;sleepRequested=millis();++revision;}}
void batteryRead(){
 if(BATTERY_DIVIDER_RATIO<=0)return;
 uint32_t sum=0;for(int i=0;i<8;i++)sum+=analogReadMilliVolts(BATTERY);
 float value=sum/8000.0f*BATTERY_DIVIDER_RATIO*BATTERY_CALIBRATION;
 batteryVoltage=batteryVoltage==0?value:batteryVoltage*0.75f+value*0.25f;++revision;
}
// 13 x 8 px between the mode labels: WiFi arcs, struck through when off.
void drawWifiIcon(){
 const int x=69,y=7;
 oled.drawPixel(x,y,SSD1306_WHITE);oled.drawPixel(x,y-1,SSD1306_WHITE);
 oled.drawCircleHelper(x,y,3,1|2,SSD1306_WHITE);oled.drawCircleHelper(x,y,6,1|2,SSD1306_WHITE);
 if(!network)oled.drawLine(x-6,y,x+6,y-7,SSD1306_WHITE);
}
void draw(){if(!displayReady)return;oled.clearDisplay();oled.setTextColor(SSD1306_WHITE);oled.setTextSize(1);oled.setCursor(0,0);oled.print(state.frequencyMode?"FREQUENCE":"DUREE");oled.setCursor(85,0);oled.print(state.coarse?"RAPIDE":"PRECIS");drawWifiIcon();oled.setCursor(0,14);oled.setTextSize(3);oled.print(state.frequencyMode?state.frequency:state.pulse);oled.setTextSize(1);oled.print(state.frequencyMode?" Hz":" us");oled.setCursor(0,42);oled.printf("M1:%d  M2:%d",state.m1,state.m2);oled.setCursor(0,55);if(batteryVoltage>0)oled.printf("Bat:%.2fV",batteryVoltage);else oled.print("Bat: --");oled.setCursor(77,55);oled.printf("%dHz",state.frequency);oled.display();}
String jsonState(){String s;s.reserve(260);s="{\"pulse\":"+String(state.pulse)+",\"frequency\":"+String(state.frequency)+",\"m1\":"+String(state.m1)+",\"m2\":"+String(state.m2)+",\"frequencyMode\":"+(state.frequencyMode?"true":"false")+",\"coarse\":"+(state.coarse?"true":"false")+",\"power\":"+(powerOn?"true":"false")+",\"sleeping\":"+(sleepPending?"true":"false")+",\"revision\":"+String(revision)+",\"battery\":"+(batteryVoltage>0?String(batteryVoltage,3):String("null"))+"}";return s;}
void sendState(){http.sendHeader("Cache-Control","no-store");http.send(200,"application/json",jsonState());}
void apiCommand(){
 if(sleepPending){http.send(409,"text/plain","Mise en veille en cours");return;}
 String a=http.arg("action"),value=http.arg("value");Action action;bool numeric=false;
 if(a=="sleep"){requestSleep();sendState();return;}
 if(a=="pulse"){action=Action::Pulse;numeric=true;}else if(a=="frequency"){action=Action::Frequency;numeric=true;}else if(a=="step"){action=Action::Step;numeric=true;}
 else if(a=="precision")action=Action::Precision;else if(a=="selection")action=Action::Selection;
 else if(a=="recall1")action=Action::Recall1;else if(a=="recall2")action=Action::Recall2;else if(a=="store1")action=Action::Store1;else if(a=="store2")action=Action::Store2;
 else{http.send(400,"text/plain","Commande inconnue");return;}
 int n=0;if(numeric){char*end=nullptr;long parsed=strtol(value.c_str(),&end,10);if(value.isEmpty()||*end||parsed < -10000||parsed>10000||(action==Action::Step&&parsed!=-1&&parsed!=1)){http.send(400,"text/plain","Valeur invalide");return;}n=int(parsed);}
 command(action,n);sendState();
}
void serviceDns(){
 static uint8_t query[CaptiveDns::MaxPacketBytes],reply[CaptiveDns::MaxPacketBytes];
 const uint8_t ip[4]={ApAddress[0],ApAddress[1],ApAddress[2],ApAddress[3]};
 // A phone joining fires a burst of lookups: answer all that are waiting.
 for(int i=0;i<8;i++){
  const int size=dns.parsePacket();if(size<=0)return;
  const int length=dns.read(query,sizeof(query));
  if(size>int(sizeof(query))||length<=0)continue;
  const size_t n=CaptiveDns::reply(query,size_t(length),reply,sizeof(reply),ip);
  if(!n)continue;
  dns.beginPacket(dns.remoteIP(),dns.remotePort());dns.write(reply,n);dns.endPacket();
 }
}
void startNetwork(){
 if(network)return;
 WiFi.persistent(false);WiFi.mode(WIFI_AP);WiFi.softAPConfig(ApAddress,ApAddress,IPAddress(255,255,255,0));
 if(!WiFi.softAP("ServoTester",nullptr,1,false,4)){WiFi.mode(WIFI_OFF);return;}
 if(!routesReady){
  routesReady=true;
  http.on("/api/state",HTTP_GET,sendState);http.on("/api/command",HTTP_POST,apiCommand);
  http.on("/",HTTP_GET,[]{http.sendHeader("Cache-Control","no-store");http.send_P(200,"text/html; charset=utf-8",PAGE);});
  // Known captive probes and unknown hosts land on the local control page.
  http.onNotFound([]{http.sendHeader("Location","http://"+ApAddress.toString()+"/",true);http.send(302,"text/plain","");});
 }
 dns.begin(53);http.begin();network=true;++revision;
}
void stopNetwork(){
 if(!network)return;
 http.stop();dns.stop();WiFi.softAPdisconnect(true);WiFi.mode(WIFI_OFF);network=false;++revision;
}
// M1+M2 held together.
void toggleWifi(){
 lastActivity=millis();
 if(network)stopNetwork();else startNetwork();
 lastDraw=0; // show the new state at once
}
void sleepNow(){
 // Do not enter level-triggered sleep with a wake button still held.
 if(digitalRead(M1)==LOW||digitalRead(M2)==LOW)return;
 retained={0x53525632,1,state.pulse,state.frequency,state.m1,state.m2,0,0};
 setPower(false);
 if(displayReady){oled.clearDisplay();oled.display();oled.ssd1306_command(SSD1306_DISPLAYOFF);}
 stopNetwork();
 stopPwmOutput();
 gpio_pullup_en(GPIO_NUM_2);gpio_pullup_en(GPIO_NUM_3);
 ESP_ERROR_CHECK(esp_deep_sleep_enable_gpio_wakeup((1ULL<<M1)|(1ULL<<M2),ESP_GPIO_WAKEUP_GPIO_LOW));
 gpio_hold_en(GPIO_NUM_5);gpio_deep_sleep_hold_en();
 // Timestamp immediately before sleep, excluding radio/display shutdown.
 retained.sleepUs=wallUs();retained.checksum=checksum(retained);esp_deep_sleep_start();
}
void setup(){
 // Preload inactive level before enabling GPIO output; release deep-sleep hold.
 digitalWrite(ENABLE_5V,EnableActiveHigh?LOW:HIGH);pinMode(ENABLE_5V,OUTPUT);gpio_hold_dis(GPIO_NUM_5);gpio_deep_sleep_hold_dis();setPower(false);
 state=restore(retained,esp_reset_reason()==ESP_RST_DEEPSLEEP,wallUs());
 retained.magic=0;
 for(int i=0;i<3;i++){pinMode(buttonPins[i],INPUT_PULLUP);buttons[i].begin(digitalRead(buttonPins[i])==LOW,millis());}
 pinMode(ENC_A,INPUT_PULLUP);pinMode(ENC_B,INPUT_PULLUP);encoderPrevious=(digitalRead(ENC_A)<<1)|digitalRead(ENC_B);attachInterrupt(ENC_A,encoderISR,CHANGE);attachInterrupt(ENC_B,encoderISR,CHANGE);
 updatePWM();delay(2);Wire.begin(SDA_PIN,SCL_PIN);Wire.setTimeOut(20);displayReady=oled.begin(SSD1306_SWITCHCAPVCC,0x3c);analogReadResolution(12);analogSetPinAttenuation(BATTERY,ADC_11db);batteryRead();draw();setPower(true);
 // WiFi starts off, also after wake-up: M1+M2 held together turns it on.
 lastActivity=millis();
}
void loop(){
 uint32_t now=millis();
 if(!sleepPending){
 portENTER_CRITICAL(&encoderMux);int delta=encoderDelta;encoderDelta=0;portEXIT_CRITICAL(&encoderMux);
 if(delta){lastActivity=now;encoderRemainder+=delta;while(encoderRemainder>=EncoderTransitionsPerDetent){command(Action::Step,1,false);encoderRemainder-=EncoderTransitionsPerDetent;}while(encoderRemainder<=-EncoderTransitionsPerDetent){command(Action::Step,-1,false);encoderRemainder+=EncoderTransitionsPerDetent;}}
 int events[3];
 for(int i=0;i<3;i++){events[i]=buttons[i].poll(digitalRead(buttonPins[i])==LOW,now);if(events[i]==1)lastActivity=now;}
 const int click=encoderClicks.poll(events[0],buttons[0].down,now);
 if(click==1)command(Action::Precision,0,false);
 else if(click==2)command(Action::Selection,0,false);
 else if(click==3)requestSleep();
 // Releases that end the chord are still part of it: check before and after.
 const bool chordBefore=memoryChord.active;
 if(memoryChord.poll(buttons[1].held(),buttons[2].held(),now))toggleWifi();
 if(!chordBefore&&!memoryChord.active)for(int i=1;i<3;i++){
   if(events[i]==2)command(i==1?Action::Recall1:Action::Recall2,0,false);
   else if(events[i]==3)command(i==1?Action::Store1:Action::Store2,0,false);
 }
 if(now-lastActivity>=IdleMs)requestSleep();
 }
 if(network){serviceDns();http.handleClient();}
 if(sleepPending&&millis()-sleepRequested>=250)sleepNow();
 if(!sleepPending&&now-lastBattery>=2000){lastBattery=now;batteryRead();}
 if(!sleepPending&&now-lastDraw>=100){lastDraw=now;draw();}
 delay(1);
}
