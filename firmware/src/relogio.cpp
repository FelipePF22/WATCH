/*
  =====================================================================
   RelogioSmart — firmware de relógio inteligente
   Placas: Waveshare ESP32-S3-Touch-LCD-1.28 (padrão) ou ESP32 1.28" genérica
           — tela GC9A01 240x240 + touch CST816 (pinagem em config.h)
  =====================================================================
   Recursos
   - Mostrador elegante em fundo preto: hora, dia da semana, data,
     bateria (%), cidade atual e anel de segundos.
   - Ajuste manual de hora/data e escolha manual do fuso horário.
   - Wi-Fi com portal de configuração pelo celular (até 5 redes salvas).
   - Hora automática por NTP e fuso automático por geolocalização (IP),
     atualizados periodicamente: ao mudar de cidade/fuso o relógio se ajusta.
   - Tela apaga sozinha e o ESP32 dorme (light sleep); toque acorda.

   Gestos no mostrador
   - Deslizar para cima ou tocar e segurar: menu
   - Deslizar para a esquerda: tela de status
   - Nas outras telas: deslizar para a direita/baixo volta
   - Botão BOOT (S3) / SW1 (ESP32): volta ao mostrador / acorda

   Bibliotecas: TFT_eSPI (configurada para esta placa). O resto vem com o
   core ESP32 do Arduino (WiFi, WebServer, DNSServer, HTTPClient, Preferences).
*/

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Wire.h>
#include <WiFi.h>
#include <WiFiMulti.h>
#include <WiFiUdp.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <vector>
#include <climits>
#ifndef SONO_REAL
#define SONO_REAL 0
#endif
#if SONO_REAL
#include "esp_pm.h"
#include "driver/gpio.h"
#endif
#include <Adafruit_NeoPixel.h>
#include <NimBLEDevice.h>
#include <sys/time.h>
#include <time.h>
#include "esp_sleep.h"
#include "esp_system.h"
#include "driver/gpio.h"

#include "config.h"
#include "fonts.h"
#include "timezones.h"

#define FW_VERSION "1.0"

// Confere se o TFT_eSPI está configurado para esta placa (erro de compilação ajuda mais que tela preta)
#if defined(BOARD_JXL_S3_128)
// Pinos da tela ainda nao confirmados: definidos no platformio.ini (env jxl_s3).
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#if !defined(GC9A01_DRIVER) || TFT_MOSI != 11 || TFT_SCLK != 10 || TFT_CS != 9 || TFT_DC != 8
#error "TFT_eSPI nao esta configurado para a Waveshare ESP32-S3-Touch-LCD-1.28. Veja LEIAME.md."
#endif
#else
#if !defined(GC9A01_DRIVER) || TFT_MOSI != 15 || TFT_SCLK != 14 || TFT_CS != 5 || TFT_DC != 27
#error "TFT_eSPI nao esta configurado para esta placa. Veja LEIAME.md (Setup_RelogioESP32_GC9A01.h)."
#endif
#endif

#ifndef ESP_ARDUINO_VERSION_MAJOR
#define ESP_ARDUINO_VERSION_MAJOR 2
#endif

// ---------------------------------------------------------------------
//  Objetos globais
// ---------------------------------------------------------------------
TFT_eSPI tft;
TFT_eSprite spr(&tft);
Preferences prefs;
WebServer web(80);
DNSServer dns;

static const int CX = 120, CY = 120;

enum Screen { S_WATCH, S_STATUS, S_MENU, S_TIME, S_TZ, S_WIFI, S_PORTAL, S_DISPLAY, S_NOTIF, S_MUSIC, S_STEPS, S_CLOCK, S_ALARM, S_RING, S_POWER };
Screen screen = S_WATCH;
bool needRedraw = true;
void goTo(Screen s);
void requestSync(bool manual = false);
void screenWake();
void bleBegin();

// ---- notificações recebidas do celular (Gadgetbridge) ----
struct Notif { long id; String app, title, body; time_t t; bool call; };
const int MAX_NOTIF = 10;
Notif notifs[MAX_NOTIF];
int notifCount = 0, notifIdx = 0, notifUnread = 0;
volatile bool bleConnected = false;
int notifScroll = 0;                    // linha inicial do texto da notificação
// música tocando no celular
String musicTrack = "", musicArtist = "";
bool musicPlaying = false;
// quando o celular mandou dados pela última vez (epoch)
time_t phoneTimeAt = 0, phoneWxAt = 0;
void bleSetEnabled(bool on);
String fmtThousands(uint32_t v);
void imuBegin();
// LEDs / alarme / som
bool callActive = false; uint32_t callSince = 0;
bool notifLed = false; uint32_t notifLedColor = 0, notifLedSince = 0;
bool alarmRinging = false; uint32_t ringSince = 0; time_t snoozeUntil = 0;
void ledsBegin();
void powerOff();
void pmBegin();
void pmUpdate();
void bleSlowLink(bool slow);
uint32_t lastMotionAt = 0;
uint32_t sleepSlices = 0, bleDrops = 0;
#ifndef RAISE_Z_SIGN
#define RAISE_Z_SIGN 1.0f   // troque para -1.0f se o "levantar o pulso" não funcionar
#endif
void toast(const String &m, uint32_t ms = 2500);
bool batteryFull();
#ifndef BAT_CUTOFF_V
#define BAT_CUTOFF_V 3.40f
#endif
#ifndef BAT_LOAD_COMP
#define BAT_LOAD_COMP 0.05f
#endif
void applyEco();
bool syncBusy();
void powerCheckAtBoot();
void ledsOff();
uint32_t appColor(const String &app);
uint32_t stepsToday = 0;
int stepsDay = -1;                       // dia do ano a que stepsToday se refere
void tcaBegin();

// ---------------------------------------------------------------------
//  Configuração persistente
// ---------------------------------------------------------------------
struct Settings {
  uint8_t  brightness = DEFAULT_BRIGHTNESS;
  uint16_t screenTimeout = DEFAULT_SCREEN_TIMEOUT;   // s (0 = sempre ligada)
  uint16_t syncMinutes = DEFAULT_SYNC_MINUTES;
  bool     tzAuto = true;                            // fuso pela internet
  int      tzManual = 0;                             // índice em TZ_TABLE
  bool     timeAuto = true;                          // hora por NTP
  String   autoPosix = "<-03>3";                     // último fuso detectado
  String   autoIana = "";
  String   city = "", region = "", country = "";
  float    lat = 0, lon = 0;                         // coordenadas (para o clima)
  bool     locManual = false;                        // cidade digitada pelo usuário
  String   locQuery = "";                            // o que foi digitado (ex.: "São Carlos, SP")
  bool     locPending = false;                       // falta procurar a cidade na internet
  bool     showSec = true;                           // anel dos segundos no mostrador
  uint8_t  theme = 0;                                // cor de destaque (THEMES)
  bool     weatherOn = true;                         // mostrar o clima
  bool     airplane = false;                         // modo avião: sem Bluetooth e sem Wi-Fi
  bool     wifiSync = true;                          // sincronizar pelo Wi-Fi (além do celular)
  bool     stepsOn = true;                           // contar passos (IMU)
  uint16_t stepGoal = 8000;                          // meta diária
  bool     ledsOn = true;                            // LEDs RGB
  bool     eco = true;                               // modo economia: 80 MHz e 1 quadro/s
  bool     cpuSleep = false;                         // "Eco máx": processador dorme com a tela apagada
  uint8_t  dimAfter = 10;                            // escurece a tela após N s parado (0 = nunca)
  bool     raiseWake = true;                         // levantar o pulso acende
  bool     soundOn = true;                           // apitos (se houver alto-falante)
  bool     alarmOn = false;                          // despertador
  uint8_t  alarmH = 7, alarmM = 0;
  bool     alarmWeekdays = false;                    // só seg–sex
  int      netCount = 0;
  String   ssid[MAX_WIFI_NETS], pass[MAX_WIFI_NETS];
} cfg;

// ---- Temas de cor (destaque: anel, dia da semana, ":" e botões) ----
struct Theme { const char *name; uint8_t r, g, b; };
static const Theme THEMES[] = {
  {"Dourado", 224, 176, 96}, {"Amarelo", 255, 210, 40}, {"Laranja", 255, 140, 60},
  {"Vermelho", 255, 90, 90}, {"Rosa", 255, 110, 175}, {"Roxo", 180, 130, 255},
  {"Azul", 80, 160, 255},    {"Ciano", 60, 215, 225}, {"Verde", 90, 215, 120},
  {"Branco", 235, 235, 235},
};
static const int THEME_COUNT = sizeof(THEMES) / sizeof(THEMES[0]);
uint16_t ACC = C_GOLD, ACC_DK = C_GOLD_DK;
static uint16_t rgb565(int r, int g, int b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
void applyTheme() {
  if (cfg.theme >= THEME_COUNT) cfg.theme = 0;
  const Theme &t = THEMES[cfg.theme];
  ACC = rgb565(t.r, t.g, t.b);
  ACC_DK = rgb565(t.r * 45 / 100, t.g * 45 / 100, t.b * 45 / 100);
}

void loadSettings() {
  prefs.begin("relogio", true);
  cfg.brightness    = prefs.getUChar("bri", DEFAULT_BRIGHTNESS);
  cfg.screenTimeout = prefs.getUShort("tmo2", 0);   // 0 = nunca apaga
  if (cfg.screenTimeout != 0 && cfg.screenTimeout != 30 && cfg.screenTimeout != 60 && cfg.screenTimeout != 300)
    cfg.screenTimeout = 0;
  cfg.syncMinutes   = prefs.getUShort("sync", DEFAULT_SYNC_MINUTES);
  cfg.tzAuto        = prefs.getBool("tzA", true);
  cfg.tzManual      = prefs.getInt("tzI", 0);
  cfg.timeAuto      = prefs.getBool("tA", true);
  cfg.autoPosix     = prefs.getString("tzP", "<-03>3");
  cfg.autoIana      = prefs.getString("iana", "");
  cfg.city          = prefs.getString("city", "");
  cfg.region        = prefs.getString("reg", "");
  cfg.country       = prefs.getString("ctry", "");
  cfg.lat           = prefs.getFloat("lat", 0);
  cfg.lon           = prefs.getFloat("lon", 0);
  cfg.locManual     = prefs.getBool("locM", false);
  cfg.locQuery      = prefs.getString("locQ", "");
  cfg.locPending    = prefs.getBool("locP", false);
  cfg.showSec       = prefs.getBool("sec", true);
  cfg.theme         = prefs.getUChar("thm", 0);
  cfg.weatherOn     = prefs.getBool("wx", true);
  cfg.airplane      = prefs.getBool("air", false);
  cfg.wifiSync      = prefs.getBool("wsy", true);
  cfg.stepsOn       = false;   // passos desativados por enquanto (sensor de movimento desligado)
  cfg.stepGoal      = prefs.getUShort("goal", 8000);
  cfg.ledsOn        = true;   // sem botão na tela: LEDs sempre ativos (se tinham sido desligados antes, voltam)
  cfg.eco           = prefs.getBool("eco", true);
  cfg.cpuSleep      = prefs.getBool("slp", false);
  cfg.dimAfter      = prefs.getUChar("dim", 10);
  cfg.raiseWake     = false;   // levantar o pulso desativado (acende tocando na tela)
  cfg.soundOn       = prefs.getBool("snd", true);
  cfg.alarmOn       = prefs.getBool("alOn", false);
  cfg.alarmH        = prefs.getUChar("alH", 7);
  cfg.alarmM        = prefs.getUChar("alM", 0);
  cfg.alarmWeekdays = prefs.getBool("alWd", false);
  cfg.netCount      = constrain(prefs.getInt("n", 0), 0, MAX_WIFI_NETS);
  for (int i = 0; i < cfg.netCount; i++) {
    cfg.ssid[i] = prefs.getString(("s" + String(i)).c_str(), "");
    cfg.pass[i] = prefs.getString(("p" + String(i)).c_str(), "");
  }
  prefs.end();
  if (cfg.tzManual < 0 || cfg.tzManual >= TZ_COUNT) cfg.tzManual = 0;
  if (cfg.brightness < 10) cfg.brightness = 10;
}

void saveSettings() {
  prefs.begin("relogio", false);
  prefs.putUChar("bri", cfg.brightness);
  prefs.putUShort("tmo2", cfg.screenTimeout);
  prefs.putUShort("sync", cfg.syncMinutes);
  prefs.putBool("tzA", cfg.tzAuto);
  prefs.putInt("tzI", cfg.tzManual);
  prefs.putBool("tA", cfg.timeAuto);
  prefs.putString("tzP", cfg.autoPosix);
  prefs.putString("iana", cfg.autoIana);
  prefs.putString("city", cfg.city);
  prefs.putString("reg", cfg.region);
  prefs.putString("ctry", cfg.country);
  prefs.putFloat("lat", cfg.lat);
  prefs.putFloat("lon", cfg.lon);
  prefs.putBool("locM", cfg.locManual);
  prefs.putString("locQ", cfg.locQuery);
  prefs.putBool("locP", cfg.locPending);
  prefs.putBool("sec", cfg.showSec);
  prefs.putUChar("thm", cfg.theme);
  prefs.putBool("wx", cfg.weatherOn);
  prefs.putBool("air", cfg.airplane);
  prefs.putBool("wsy", cfg.wifiSync);
  prefs.putBool("stp", cfg.stepsOn);
  prefs.putUShort("goal", cfg.stepGoal);
  prefs.putBool("led", cfg.ledsOn);
  prefs.putBool("eco", cfg.eco);
  prefs.putBool("slp", cfg.cpuSleep);
  prefs.putUChar("dim", cfg.dimAfter);
  prefs.putBool("rais", cfg.raiseWake);
  prefs.putBool("snd", cfg.soundOn);
  prefs.putBool("alOn", cfg.alarmOn);
  prefs.putUChar("alH", cfg.alarmH);
  prefs.putUChar("alM", cfg.alarmM);
  prefs.putBool("alWd", cfg.alarmWeekdays);
  prefs.putInt("n", cfg.netCount);
  for (int i = 0; i < MAX_WIFI_NETS; i++) {
    String ks = "s" + String(i), kp = "p" + String(i);
    if (i < cfg.netCount) { prefs.putString(ks.c_str(), cfg.ssid[i]); prefs.putString(kp.c_str(), cfg.pass[i]); }
    else if (prefs.isKey(ks.c_str())) { prefs.remove(ks.c_str()); prefs.remove(kp.c_str()); }
  }
  prefs.end();
}

void addNetwork(const String &ssid, const String &pass) {
  for (int i = 0; i < cfg.netCount; i++)
    if (cfg.ssid[i] == ssid) { cfg.pass[i] = pass; saveSettings(); return; }
  if (cfg.netCount == MAX_WIFI_NETS) {           // lista cheia: descarta a mais antiga
    for (int i = 1; i < MAX_WIFI_NETS; i++) { cfg.ssid[i - 1] = cfg.ssid[i]; cfg.pass[i - 1] = cfg.pass[i]; }
    cfg.netCount--;
  }
  cfg.ssid[cfg.netCount] = ssid;
  cfg.pass[cfg.netCount] = pass;
  cfg.netCount++;
  saveSettings();
}

void removeNetwork(int idx) {
  if (idx < 0 || idx >= cfg.netCount) return;
  for (int i = idx + 1; i < cfg.netCount; i++) { cfg.ssid[i - 1] = cfg.ssid[i]; cfg.pass[i - 1] = cfg.pass[i]; }
  cfg.netCount--;
  saveSettings();
}

// ---------------------------------------------------------------------
//  Tempo e fuso horário
// ---------------------------------------------------------------------
bool timeValid() { return time(nullptr) > 1700000000; }   // depois de nov/2023

const char *currentPosix() {
  return cfg.tzAuto ? cfg.autoPosix.c_str() : TZ_TABLE[cfg.tzManual].posix;
}

void applyTz() {
  setenv("TZ", currentPosix(), 1);
  tzset();
}

// dias desde 1970-01-01 para uma data civil (algoritmo de H. Hinnant)
static long daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}

// deslocamento (s) em relação ao UTC de uma regra POSIX agora
long offsetOfPosix(const char *posix) {
  time_t now = timeValid() ? time(nullptr) : 1767225600;   // 2026-01-01 se sem hora
  String old = getenv("TZ") ? String(getenv("TZ")) : String("UTC0");
  setenv("TZ", posix, 1); tzset();
  struct tm lt; localtime_r(&now, &lt);
  setenv("TZ", old.c_str(), 1); tzset();
  long local = daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400L
               + lt.tm_hour * 3600L + lt.tm_min * 60L + lt.tm_sec;
  return local - (long)now;
}

String formatOffset(long off) {
  char b[32];
  long a = labs(off);
  if (a % 3600) snprintf(b, sizeof(b), "UTC%s%ld:%02ld", off < 0 ? "−" : "+", a / 3600, (a % 3600) / 60);
  else          snprintf(b, sizeof(b), "UTC%s%ld", off < 0 ? "−" : "+", a / 3600);
  return String(b);
}

static const char *DIAS[]  = {"DOMINGO", "SEGUNDA", "TERÇA", "QUARTA", "QUINTA", "SEXTA", "SÁBADO"};
static const char *MESES[] = {"JAN", "FEV", "MAR", "ABR", "MAI", "JUN", "JUL", "AGO", "SET", "OUT", "NOV", "DEZ"};

// ---------------------------------------------------------------------
//  Bateria
// ---------------------------------------------------------------------
float batVolts = 0;          // filtrado
int   batPct = -1;           // -1 = desconhecido
bool  onUsb = false, noBattery = false;
extern bool tcaCharging;
uint32_t lastBatRead = 0;

float readBatteryRaw() {
  if (PIN_BAT < 0) return 0;          // placa sem leitura de bateria configurada
  uint32_t mv = 0;
  for (int i = 0; i < 16; i++) mv += analogReadMilliVolts(PIN_BAT);
  return (mv / 16.0f) / 1000.0f * BAT_DIVIDER + BAT_DIODE_DROP;
}

// Tabela medida na bateria do Felipe (LiPo 602030, 300 mAh), teste de descarga de 07–08/dez/2026:
// tensão COM o relógio ligado (modo Eco máx) -> % de carga restante. Pesa o consumo maior da
// noite anterior ao sono (uso + medições) em relação à madrugada (relógio parado).
int lipoPercent(float v) {
  static const float V[] = {3.40, 3.51, 3.61, 3.68, 3.72, 3.76, 3.81, 3.85, 3.89, 3.92, 3.97, 4.00, 4.03, 4.10, 4.16};
  static const float P[] = {   0,    6,   26,   41,   46,   52,   57,   62,   68,   73,   79,   84,   89,   95,  100};
  const int N = sizeof(V) / sizeof(V[0]);
  if (v <= V[0]) return 0;
  if (v >= V[N - 1]) return 100;
  for (int i = 1; i < N; i++)
    if (v < V[i]) return (int)(P[i - 1] + (P[i] - P[i - 1]) * (v - V[i - 1]) / (V[i] - V[i - 1]) + 0.5f);
  return 100;
}

void updateBattery(bool force = false) {
  if (!force && millis() - lastBatRead < 5000) return;
  lastBatRead = millis();
  if (PIN_BAT < 0) { noBattery = false; onUsb = false; batPct = -1; return; }
  // durante o Wi-Fi a tensão "afunda" uns décimos (pico de consumo): não mede nessa hora
  if (!force && syncBusy()) return;
  float v = readBatteryRaw();
  // sem bateria: a leitura fica perto de 0 V (só sobra a compensação do diodo)
  noBattery = (v - BAT_DIODE_DROP) < BAT_NONE_VOLTS;
  onUsb = v > BAT_USB_VOLTS || tcaCharging;
  // média bem lenta (~2 min): a tensão da LiPo oscila com o consumo do momento
  batVolts = (batVolts <= 0.1f || force) ? v : batVolts * 0.96f + v * 0.04f;
  Serial.printf("[bat] leitura %.3f V | media %.3f V\n", v, batVolts);
  if (noBattery || onUsb) { batPct = -1; return; }
  // a tabela é de bateria "em repouso"; com o relógio ligado a tensão cai ~0,05 V
  // (resistência interna da LiPo pequena), então compensa antes de converter
  // proteção da bateria: abaixo de ~3,40 V (com carga) desliga sozinho para não descarregar demais
  static uint32_t lowSince = 0;
  if (batVolts < BAT_CUTOFF_V && !noBattery) {
    if (!lowSince) { lowSince = millis(); toast("Bateria muito fraca"); }
    else if (millis() - lowSince > 30000) {
      Serial.printf("[bat] %.2f V: desligando para proteger a bateria\n", batVolts);
      powerOff();
    }
  } else lowSince = 0;
  int p = lipoPercent(batVolts);   // tabela já medida com o relógio ligado (sem compensação)
  // só muda a porcentagem quando a diferença passa de 2 pontos (evita ficar pulando)
  if (batPct < 0 || abs(p - batPct) >= 2) batPct = p;
}

// ---------------------------------------------------------------------
//  Backlight e energia da tela
// ---------------------------------------------------------------------
bool blAttached = false;
void setBacklight(uint8_t level) {
  if (level == 0) {
    if (blAttached) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
      ledcDetach(PIN_TFT_BL);
#else
      ledcDetachPin(PIN_TFT_BL);
#endif
      blAttached = false;
    }
    pinMode(PIN_TFT_BL, OUTPUT);
    digitalWrite(PIN_TFT_BL, LOW);
    return;
  }
  if (!blAttached) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PIN_TFT_BL, 5000, 8);
#else
    ledcSetup(0, 5000, 8);
    ledcAttachPin(PIN_TFT_BL, 0);
#endif
    blAttached = true;
  }
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_TFT_BL, level);
#else
  ledcWrite(0, level);
#endif
}

bool screenOn = true;
bool swallowTouch = false;      // descarta o toque que acordou a tela
bool dimmed = false;            // tela escurecida para economizar (continua ligada)
#define DIM_LEVEL 6             // brilho quando escurecida (~2%)
uint32_t wakeTime = 0;
bool wakePending = false;       // acender o backlight depois de desenhar o 1º quadro
uint32_t lastActivity = 0;

// ---------------------------------------------------------------------
//  Touch (CST816S/D) — driver próprio, polling disparado pela interrupção
// ---------------------------------------------------------------------
enum Gesture { G_NONE, G_TAP, G_LONG, G_LEFT, G_RIGHT, G_UP, G_DOWN };
volatile bool tpIrq = false;
void IRAM_ATTR tpIsr() { tpIrq = true; }

struct {
  bool down = false, longFired = false;
  int x0 = 0, y0 = 0, x = 0, y = 0;
  uint32_t t0 = 0, tLast = 0, tPoll = 0;
} tp;

void touchReset() {
  if (PIN_TP_RST < 0) { delay(50); return; }   // placa sem reset do touch ligado a GPIO
  pinMode(PIN_TP_RST, OUTPUT);
  digitalWrite(PIN_TP_RST, LOW);
  delay(10);
  digitalWrite(PIN_TP_RST, HIGH);
  delay(60);
#if BUTTON_SHARES_TP_RST
  // Solta o pino: o RST do touch também é o botão SW1 (evita curto ao apertar)
  pinMode(PIN_TP_RST, INPUT_PULLUP);
#endif
}

void touchBegin() {
  Wire.begin(PIN_TP_SDA, PIN_TP_SCL);
  Wire.setClock(400000);
  pinMode(PIN_TP_INT, INPUT_PULLUP);
  if (PIN_BUTTON >= 0) pinMode(PIN_BUTTON, INPUT_PULLUP);
  touchReset();
  tcaBegin();
  imuBegin();
  prefs.begin("relogio", true);
  stepsToday = prefs.getUInt("steps", 0);
  stepsDay = prefs.getShort("stpd", -1);
  prefs.end();
#if !SONO_REAL
  attachInterrupt(digitalPinToInterrupt(PIN_TP_INT), tpIsr, FALLING);
#endif
}

// ---- TCA6408 (placa JXL nova): botões laterais e "carregando" ----
#ifndef HAS_TCA6408
#define HAS_TCA6408 0
#endif
uint8_t tcaAddr = 0;                 // 0 = não encontrado
uint8_t tcaIn = 0xFF;                // último valor lido (bits ativos em LOW)
bool tcaCharging = false;

void tcaBegin() {
#if HAS_TCA6408
  for (uint8_t a : {0x20, 0x21}) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { tcaAddr = a; break; }
  }
  if (tcaAddr) {
    Wire.beginTransmission(tcaAddr); Wire.write(0x03); Wire.write(0xFF); Wire.endTransmission(); // todos entrada
    Serial.printf("[tca] TCA6408 em 0x%02X\n", tcaAddr);
  } else Serial.println("[tca] TCA6408 nao encontrado");
#endif
}

uint8_t tcaRead() {
  if (!tcaAddr) return 0xFF;
  Wire.beginTransmission(tcaAddr);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0) return tcaIn;
  if (Wire.requestFrom(tcaAddr, (uint8_t)1) != 1) return tcaIn;
  return Wire.read();
}

// ---- IMU QMI8658: contador de passos (por software) ----
uint8_t imuAddr = 0;

void imuWrite(uint8_t reg, uint8_t v) { Wire.beginTransmission(imuAddr); Wire.write(reg); Wire.write(v); Wire.endTransmission(); }

void imuBegin() {
  for (uint8_t a : {0x6B, 0x6A}) {
    Wire.beginTransmission(a); Wire.write(0x00);
    if (Wire.endTransmission(false) != 0) continue;
    if (Wire.requestFrom(a, (uint8_t)1) == 1 && Wire.read() == 0x05) { imuAddr = a; break; }
  }
  if (!imuAddr) { Serial.println("[imu] QMI8658 nao encontrado"); return; }
  imuWrite(0x60, 0xB0); delay(20);       // reset
  imuWrite(0x02, 0x40);                  // CTRL1: endereço auto-incremento, little-endian
  imuWrite(0x03, 0x16);                  // CTRL2: acelerômetro ±4 g, ~125 Hz
  imuWrite(0x08, (cfg.stepsOn || cfg.raiseWake) ? 0x01 : 0x00);   // CTRL7: liga só o acelerômetro
  if (!cfg.stepsOn && !cfg.raiseWake) imuWrite(0x02, 0x41);         // CTRL1 bit0: desliga o oscilador (sensor dormindo)
  Serial.printf("[imu] QMI8658 em 0x%02X\n", imuAddr);
}

void imuEnable(bool on) { if (imuAddr) imuWrite(0x08, on ? 0x01 : 0x00); }
void imuRefresh() { imuEnable(cfg.stepsOn || cfg.raiseWake); }

bool imuReadAccel(float &ax, float &ay, float &az) {
  if (!imuAddr) return false;
  Wire.beginTransmission(imuAddr); Wire.write(0x35);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(imuAddr, (uint8_t)6) != 6) return false;
  int16_t v[3];
  for (int i = 0; i < 3; i++) { uint8_t lo = Wire.read(), hi = Wire.read(); v[i] = (int16_t)(lo | (hi << 8)); }
  ax = v[0] / 8192.0f; ay = v[1] / 8192.0f; az = v[2] / 8192.0f;
  return true;
}

// detecção de passo: pico na aceleração total, com intervalo de passo humano (0,25–2 s)
// e só conta depois de 4 passos seguidos (evita contar um balanço do braço isolado)
void stepUpdate() {
  static uint32_t last = 0, lastStep = 0;
  static float avg = 1.0f, smooth = 1.0f, prev = 1.0f;
  static bool rising = false;
  static int pending = 0;
  if (!(cfg.stepsOn || cfg.raiseWake) || !imuAddr || millis() - last < 40) return;   // 25 Hz
  last = millis();
  float ax, ay, az;
  if (!imuReadAccel(ax, ay, az)) return;
  // levantar o pulso: a tela passa de "de lado" (z ~ 0) para "virada para cima" (z alto)
  if (cfg.raiseWake) {
    static uint32_t lowAt = 0, highSince = 0;
    float z = az * RAISE_Z_SIGN;
    if (z < 0.40f) lowAt = millis();
    if (z > 0.75f && fabsf(ax) < 0.6f) {
      if (!highSince) highSince = millis();
      if ((dimmed || !screenOn) && lowAt && millis() - lowAt < 1200 && millis() - highSince > 120) {
        Serial.println("[imu] pulso levantado");
        screenWake();
        lowAt = 0;
      }
    } else highSince = 0;
  }
  if (!cfg.stepsOn) return;
  float m = sqrtf(ax * ax + ay * ay + az * az);
  if (fabsf(m - 1.0f) > 0.12f) lastMotionAt = millis();      // está se mexendo (andando etc.)
  smooth = smooth * 0.6f + m * 0.4f;
  avg = avg * 0.97f + smooth * 0.03f;
  bool peak = rising && smooth < prev && prev > avg + 0.12f;
  rising = smooth > prev;
  prev = smooth;
  if (!peak) {
    if (pending && millis() - lastStep > 2000) pending = 0;      // parou: zera a sequência
    return;
  }
  uint32_t dt = millis() - lastStep;
  if (dt < 250) return;
  lastStep = millis();
  if (dt > 2000) { pending = 1; return; }
  if (pending < 4) { if (++pending == 4) stepsToday += 4; return; }
  stepsToday++;
}

// zera à meia-noite e guarda de tempos em tempos
void stepsHousekeeping() {
  static uint32_t lastSave = 0;
  if (!timeValid()) return;
  time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
  if (stepsDay < 0) stepsDay = t.tm_yday;
  if (t.tm_yday != stepsDay) { stepsDay = t.tm_yday; stepsToday = 0; }
  if (millis() - lastSave > 300000) {
    lastSave = millis();
    prefs.begin("relogio", false);
    prefs.putUInt("steps", stepsToday);
    prefs.putShort("stpd", stepsDay);
    prefs.end();
  }
}

// lê nº de dedos e coordenadas (registradores 0x02..0x06)
bool touchRead(int &x, int &y, uint8_t &points) {
  Wire.beginTransmission(TP_ADDR);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(TP_ADDR, 5) != 5) return false;
  points = Wire.read() & 0x0F;
  uint8_t xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
  int rx = ((xh & 0x0F) << 8) | xl, ry = ((yh & 0x0F) << 8) | yl;
#if TOUCH_SWAP_XY
  int t = rx; rx = ry; ry = t;
#endif
#if TOUCH_INVERT_X
  rx = 239 - rx;
#endif
#if TOUCH_INVERT_Y
  ry = 239 - ry;
#endif
  rx = constrain(rx, 0, 239);
  ry = constrain(ry, 0, 239);
  // acompanha o giro da tela (SCREEN_ROT em config.h)
#if SCREEN_ROT == 1
  x = ry;        y = 239 - rx;
#elif SCREEN_ROT == 2
  x = 239 - rx;  y = 239 - ry;
#elif SCREEN_ROT == 3
  x = 239 - ry;  y = rx;
#else
  x = rx;        y = ry;
#endif
  return true;
}

Gesture pollTouch(int &gx, int &gy) {
  uint32_t now = millis();
  bool irq = tpIrq;
  tpIrq = false;
  bool active = irq || digitalRead(PIN_TP_INT) == LOW;
  Gesture g = G_NONE;

  if (active || (tp.down && now - tp.tPoll >= 20)) {
    tp.tPoll = now;
    int x, y; uint8_t n = 0;
    bool ok = touchRead(x, y, n);
    if (ok && n > 0) {
      if (!tp.down) { tp.down = true; tp.longFired = false; tp.x0 = x; tp.y0 = y; tp.t0 = now; }
      tp.x = x; tp.y = y; tp.tLast = now;
    } else if (ok && n == 0 && tp.down) {
      tp.tLast = 0;          // força a soltura abaixo
    }
  }
  if (!tp.down) return G_NONE;

  int dx = tp.x - tp.x0, dy = tp.y - tp.y0;
  bool still = abs(dx) < 18 && abs(dy) < 18;
  if (!tp.longFired && still && now - tp.t0 > 650) {
    tp.longFired = true;
    gx = tp.x0; gy = tp.y0;
    return G_LONG;
  }
  if (now - tp.tLast > 90) {          // dedo saiu
    tp.down = false;
    gx = tp.x0; gy = tp.y0;
    if (tp.longFired) return G_NONE;
    if (abs(dx) > 40 || abs(dy) > 40) {
      if (abs(dx) > abs(dy)) g = dx < 0 ? G_LEFT : G_RIGHT;
      else                   g = dy < 0 ? G_UP : G_DOWN;
    } else if (still || (abs(dx) < 30 && abs(dy) < 30)) {
      g = G_TAP;
    }
  }
  return g;
}

// ---------------------------------------------------------------------
//  Sincronização (Wi-Fi + geolocalização + NTP) em tarefa separada
// ---------------------------------------------------------------------
enum SyncPhase : uint8_t { SP_IDLE, SP_WIFI, SP_GEO, SP_NTP, SP_WX };
volatile SyncPhase syncPhase = SP_IDLE;
volatile bool syncDone = false;     // resultado pronto para o loop principal
TaskHandle_t syncTaskHandle = nullptr;
SemaphoreHandle_t syncMutex;

struct SyncRequest {
  int n; String ssid[MAX_WIFI_NETS], pass[MAX_WIFI_NETS];
  bool geo, ntp;
  bool geocode; String query;       // procurar a cidade digitada
  bool wx; float lat, lon;          // buscar o clima
} syncReq;

struct SyncResult {
  bool wifiOk = false, geoOk = false, ntpOk = false;
  bool geocodeTried = false, geocodeOk = false;
  String ssid, ip, city, region, country, iana;
  long offset = 0;
  float lat = 0, lon = 0;
  bool wxOk = false; float temp = 0, tmax = 0, tmin = 0; int code = -1; bool isDay = true;
} syncRes;

// clima atual (preenchido pela sincronização)
struct { bool ok = false; float temp, tmax, tmin; int code; bool isDay; time_t at = 0; } wx;

// estado mostrado na interface
String lastSsid = "", lastIp = "", lastSyncMsg = "nunca";
time_t lastSyncOk = 0;           // última sincronização com sucesso (epoch)
uint32_t nextSyncAt = 0;         // millis()
bool portalActive = false;

// extrai "chave":"texto" de um JSON simples (com \uXXXX -> UTF-8)
String jsonStr(const String &js, const char *key) {
  String k = String("\"") + key + "\":";
  int i = js.indexOf(k);
  if (i < 0) return "";
  i += k.length();
  while (i < (int)js.length() && js[i] == ' ') i++;
  if (i >= (int)js.length() || js[i] != '"') return "";
  String out;
  for (i++; i < (int)js.length() && js[i] != '"'; i++) {
    char c = js[i];
    if (c == '\\' && i + 1 < (int)js.length()) {
      char e = js[++i];
      if (e == 'u' && i + 4 < (int)js.length()) {
        long cp = strtol(js.substring(i + 1, i + 5).c_str(), nullptr, 16);
        i += 4;
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
        else { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
      } else if (e == 'x' && i + 2 < (int)js.length()) {
        long cp = strtol(js.substring(i + 1, i + 3).c_str(), nullptr, 16);
        i += 2;
        if (cp < 0x80) out += (char)cp;
        else { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
      } else out += (e == 'n' || e == 'r' || e == 't') ? ' ' : e;
    } else out += c;
  }
  return out;
}

long jsonLong(const String &js, const char *key, long def) {
  String k = String("\"") + key + "\":";
  int i = js.indexOf(k);
  if (i < 0) return def;
  return strtol(js.c_str() + i + k.length(), nullptr, 10);
}

bool jsonNum(const String &js, const char *section, const char *key, float &out);
bool geolocate(SyncResult &r) {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(6000);
  if (!http.begin(client, GEO_URL)) return false;
  int code = http.GET();
  String body = code == 200 ? http.getString() : String();
  http.end();
  if (code != 200 || jsonStr(body, "status") != "success") {
    Serial.printf("[geo] falhou (HTTP %d) %s\n", code, body.c_str());
    return false;
  }
  r.city = jsonStr(body, "city");
  r.region = jsonStr(body, "regionName");
  r.country = jsonStr(body, "country");
  r.iana = jsonStr(body, "timezone");
  r.offset = jsonLong(body, "offset", 0);
  jsonNum(body, nullptr, "lat", r.lat);
  jsonNum(body, nullptr, "lon", r.lon);
  Serial.printf("[geo] %s, %s, %s | %s (%ld s)\n", r.city.c_str(), r.region.c_str(),
                r.country.c_str(), r.iana.c_str(), r.offset);
  return r.iana.length() > 0;
}

// número depois de "chave": procurando a partir de uma seção (ex.: "\"current\":{")
bool jsonNum(const String &js, const char *section, const char *key, float &out) {
  int from = 0;
  if (section) { from = js.indexOf(section); if (from < 0) return false; }
  String k = String("\"") + key + "\":";
  int i = js.indexOf(k, from);
  if (i < 0) return false;
  const char *p = js.c_str() + i + k.length();
  if (*p == '[') p++;
  char *end;
  out = strtof(p, &end);
  return end != p;
}

String urlEncode(const String &s) {
  String o; char b[4];
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = s[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)c;
    else { snprintf(b, sizeof(b), "%%%02X", c); o += b; }
  }
  return o;
}

bool httpsGet(const String &url, String &body) {
  HTTPClient http;
  http.setTimeout(8000);
  bool ok;
  WiFiClient plain;
  WiFiClientSecure *tls = nullptr;
  if (url.startsWith("https://")) {          // só usa TLS se precisar (gasta ~40 KB de memória)
    tls = new WiFiClientSecure();
    tls->setInsecure();
    ok = http.begin(*tls, url);
  } else ok = http.begin(plain, url);
  if (!ok) { delete tls; return false; }
  int code = http.GET();
  body = code == 200 ? http.getString() : String();
  http.end();
  delete tls;
  if (code != 200) Serial.printf("[http] %s -> HTTP %d (memoria livre %u)\n", url.c_str(), code, (unsigned)ESP.getFreeHeap());
  return code == 200;
}

static const char *UF[][2] = {
  {"AC","Acre"},{"AL","Alagoas"},{"AP","Amapá"},{"AM","Amazonas"},{"BA","Bahia"},{"CE","Ceará"},
  {"DF","Distrito Federal"},{"ES","Espírito Santo"},{"GO","Goiás"},{"MA","Maranhão"},{"MT","Mato Grosso"},
  {"MS","Mato Grosso do Sul"},{"MG","Minas Gerais"},{"PA","Pará"},{"PB","Paraíba"},{"PR","Paraná"},
  {"PE","Pernambuco"},{"PI","Piauí"},{"RJ","Rio de Janeiro"},{"RN","Rio Grande do Norte"},
  {"RS","Rio Grande do Sul"},{"RO","Rondônia"},{"RR","Roraima"},{"SC","Santa Catarina"},{"SP","São Paulo"},
  {"SE","Sergipe"},{"TO","Tocantins"}};

// "São Carlos, SP" -> procura a cidade e escolhe a que bate com o estado/país (se informado)
bool geocodeCity(const String &query, SyncResult &r) {
  String name = query, qual = "";
  int c = query.indexOf(',');
  if (c >= 0) { name = query.substring(0, c); qual = query.substring(c + 1); }
  name.trim(); qual.trim();
  if (qual.length() == 2) {
    String up = qual; up.toUpperCase();
    for (auto &u : UF) if (up == u[0]) { qual = u[1]; break; }
  }
  String body;
  if (!httpsGet(String(GEOCODE_URL) + "?count=10&language=pt&format=json&name=" + urlEncode(name), body)) return false;
  int pos = body.indexOf("\"results\"");
  if (pos < 0) { Serial.printf("[cidade] nada encontrado para '%s'\n", query.c_str()); return false; }
  String q = qual; q.toLowerCase();
  String chosen;
  int i = pos;
  while ((i = body.indexOf("{\"id\"", i)) >= 0) {
    int j = body.indexOf("{\"id\"", i + 5);
    String item = body.substring(i, j < 0 ? body.length() : j);
    if (!chosen.length()) chosen = item;                         // padrão: a mais relevante
    if (q.length()) {
      String a = jsonStr(item, "admin1") + "|" + jsonStr(item, "country") + "|" + jsonStr(item, "country_code");
      a.toLowerCase();
      if (a.indexOf(q) >= 0) { chosen = item; break; }
    } else break;
    if (j < 0) break;
    i = j;
  }
  if (!chosen.length()) return false;
  r.city = jsonStr(chosen, "name");
  r.region = jsonStr(chosen, "admin1");
  r.country = jsonStr(chosen, "country");
  r.iana = jsonStr(chosen, "timezone");
  jsonNum(chosen, nullptr, "latitude", r.lat);
  jsonNum(chosen, nullptr, "longitude", r.lon);
  Serial.printf("[cidade] %s, %s, %s (%.3f, %.3f) %s\n", r.city.c_str(), r.region.c_str(), r.country.c_str(),
                r.lat, r.lon, r.iana.c_str());
  return r.city.length() > 0;
}

bool fetchWeather(float lat, float lon, SyncResult &r) {
  char url[260];
  snprintf(url, sizeof(url), WX_URL "?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code,is_day"
           "&daily=temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=1", lat, lon);
  String body;
  if (!httpsGet(url, body)) return false;
  float t, c, d, mx, mn;
  if (!jsonNum(body, "\"current\":{", "temperature_2m", t)) return false;
  if (!jsonNum(body, "\"current\":{", "weather_code", c)) return false;
  if (!jsonNum(body, "\"current\":{", "is_day", d)) d = 1;
  if (!jsonNum(body, "\"daily\":{", "temperature_2m_max", mx)) mx = t;
  if (!jsonNum(body, "\"daily\":{", "temperature_2m_min", mn)) mn = t;
  r.temp = t; r.code = (int)c; r.isDay = d > 0.5f; r.tmax = mx; r.tmin = mn;
  Serial.printf("[clima] %.1f C, codigo %d, max %.0f min %.0f\n", t, r.code, mx, mn);
  return true;
}

// Cliente SNTP mínimo (UDP) — independe da versão do core
bool ntpQuery(const char *host) {
  IPAddress ip;
  if (!WiFi.hostByName(host, ip)) return false;
  WiFiUDP udp;
  if (!udp.begin(40000 + (esp_random() % 2000))) return false;
  uint8_t pkt[48] = {0};
  pkt[0] = 0x1B;                       // LI=0, versão 3, modo cliente
  uint32_t t0 = millis();
  udp.beginPacket(ip, 123);
  udp.write(pkt, 48);
  udp.endPacket();
  bool ok = false;
  while (millis() - t0 < 2500) {
    if (udp.parsePacket() >= 48) {
      udp.read(pkt, 48);
      uint32_t rtt = millis() - t0;
      uint32_t secs = (uint32_t)pkt[40] << 24 | (uint32_t)pkt[41] << 16 | (uint32_t)pkt[42] << 8 | pkt[43];
      uint32_t frac = (uint32_t)pkt[44] << 24 | (uint32_t)pkt[45] << 16 | (uint32_t)pkt[46] << 8 | pkt[47];
      uint8_t stratum = pkt[1];
      if (secs > 2208988800UL && stratum > 0 && stratum < 16) {
        uint64_t us = ((uint64_t)frac * 1000000ULL) >> 32;
        us += (uint64_t)rtt * 500ULL;  // metade do tempo de ida e volta
        struct timeval tv;
        tv.tv_sec = (time_t)(secs - 2208988800UL) + (time_t)(us / 1000000ULL);
        tv.tv_usec = us % 1000000ULL;
        settimeofday(&tv, nullptr);
        ok = true;
      }
      break;
    }
    delay(10);
  }
  udp.stop();
  return ok;
}

void wifiOff() {
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
}

void syncTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    SyncRequest req;
    xSemaphoreTake(syncMutex, portMAX_DELAY);
    req = syncReq;
    xSemaphoreGive(syncMutex);

    SyncResult res;
    syncPhase = SP_WIFI;
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("relogio");
    WiFiMulti multi;
    for (int i = 0; i < req.n; i++) multi.addAP(req.ssid[i].c_str(), req.pass[i].c_str());
    res.wifiOk = multi.run(WIFI_CONNECT_TIMEOUT_MS) == WL_CONNECTED;

    if (res.wifiOk) {
      res.ssid = WiFi.SSID();
      res.ip = WiFi.localIP().toString();
      if (req.geocode) {
        syncPhase = SP_GEO;
        res.geocodeTried = true;
        res.geocodeOk = geocodeCity(req.query, res);
      } else if (req.geo) { syncPhase = SP_GEO; res.geoOk = geolocate(res); }
      if (req.ntp) {
        syncPhase = SP_NTP;
        uint32_t t0 = millis();
        const char *servers[] = {NTP_SERVER_1, NTP_SERVER_2, NTP_SERVER_3};
        for (int k = 0; !res.ntpOk && millis() - t0 < NTP_TIMEOUT_MS; k = (k + 1) % 3)
          res.ntpOk = ntpQuery(servers[k]);
      }
      if (req.wx) {
        float la = req.lat, lo = req.lon;
        if (res.geocodeOk || res.geoOk) { la = res.lat; lo = res.lon; }
        if (la != 0 || lo != 0) { syncPhase = SP_WX; res.wxOk = fetchWeather(la, lo, res); }
      }
    }
    if (!portalActive) wifiOff();

    xSemaphoreTake(syncMutex, portMAX_DELAY);
    syncRes = res;
    syncDone = true;
    xSemaphoreGive(syncMutex);
    syncPhase = SP_IDLE;
  }
}

bool syncBusy() { return syncPhase != SP_IDLE || syncDone; }

void requestSync(bool manual) {
  if (syncBusy() || portalActive || cfg.airplane) return;
  if (!manual && !cfg.wifiSync) return;
  if (cfg.netCount == 0) { lastSyncMsg = "sem rede salva"; return; }
  xSemaphoreTake(syncMutex, portMAX_DELAY);
  syncReq.n = cfg.netCount;
  for (int i = 0; i < cfg.netCount; i++) { syncReq.ssid[i] = cfg.ssid[i]; syncReq.pass[i] = cfg.pass[i]; }
  syncReq.geocode = cfg.locManual && cfg.locPending && cfg.locQuery.length();
  syncReq.query = cfg.locQuery;
  syncReq.geo = !cfg.locManual && (cfg.tzAuto || cfg.weatherOn);
  syncReq.ntp = cfg.timeAuto;
  syncReq.wx = cfg.weatherOn && !(phoneWxAt && time(nullptr) - phoneWxAt < PHONE_FRESH_S);   // o celular já manda
  syncReq.lat = cfg.lat; syncReq.lon = cfg.lon;
  xSemaphoreGive(syncMutex);
  syncPhase = SP_WIFI;   // marca ocupado já (a tarefa confirma)
  xTaskNotifyGive(syncTaskHandle);
}

String toastMsg; uint32_t toastUntil = 0;
void toast(const String &m, uint32_t ms) { toastMsg = m; toastUntil = millis() + ms; }

// aplica o resultado da sincronização no loop principal (TZ, preferências, mensagens)
void handleSyncResult() {
  if (!syncDone) return;
  SyncResult r;
  xSemaphoreTake(syncMutex, portMAX_DELAY);
  r = syncRes;
  syncDone = false;
  xSemaphoreGive(syncMutex);

  nextSyncAt = millis() + (uint32_t)cfg.syncMinutes * 60000UL;
  if (!r.wifiOk) { lastSyncMsg = "Wi-Fi indisponível"; nextSyncAt = millis() + 10UL * 60000UL; return; }
  lastSsid = r.ssid; lastIp = r.ip;

  if (r.geocodeTried) {
    if (r.geocodeOk) {
      cfg.city = r.city; cfg.region = r.region; cfg.country = r.country;
      cfg.lat = r.lat; cfg.lon = r.lon;
      cfg.locPending = false;
      if (cfg.tzAuto && r.iana.length()) {
        int idx = tzFindIana(r.iana);
        if (idx >= 0) { cfg.autoPosix = TZ_TABLE[idx].posix; cfg.autoIana = r.iana; applyTz(); }
      }
      saveSettings();
      toast("Local: " + r.city);
    } else toast("Cidade não encontrada");
  }
  if (r.geoOk && !cfg.locManual && (r.lat != cfg.lat || r.lon != cfg.lon)) {
    cfg.lat = r.lat; cfg.lon = r.lon; saveSettings();
  }
  if (r.wxOk) { wx.ok = true; wx.temp = r.temp; wx.tmax = r.tmax; wx.tmin = r.tmin; wx.code = r.code; wx.isDay = r.isDay; wx.at = time(nullptr); }

  if (r.geoOk && cfg.tzAuto && !cfg.locManual) {
    int idx = tzFindIana(r.iana);
    String posix = idx >= 0 ? String(TZ_TABLE[idx].posix) : tzFromOffset(r.offset);
    bool changed = posix != cfg.autoPosix || r.city != cfg.city || r.iana != cfg.autoIana;
    if (changed) {
      bool cityChanged = r.city != cfg.city;
      cfg.autoPosix = posix; cfg.autoIana = r.iana;
      cfg.city = r.city; cfg.region = r.region; cfg.country = r.country;
      saveSettings();
      applyTz();
      if (cityChanged && r.city.length()) toast("Local: " + r.city);
    }
  }
  if (r.ntpOk) { lastSyncOk = time(nullptr); lastSyncMsg = "ok"; }
  else if (cfg.timeAuto) lastSyncMsg = "falha no NTP";
  else { lastSyncOk = time(nullptr); lastSyncMsg = "ok (hora manual)"; }
}

// ---------------------------------------------------------------------
//  Portal de configuração (ponto de acesso + página web)
// ---------------------------------------------------------------------
String apName;
uint32_t portalStarted = 0;
String portalMsg = "";
int scanCount = -1;

String htmlEscape(const String &s) {
  String o; o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;";
    else if (c == '&') o += "&amp;"; else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

static const char PAGE_HEAD[] PROGMEM = R"HTML(<!DOCTYPE html><html lang="pt-BR"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Relógio</title><style>
body{font-family:system-ui,sans-serif;background:#0b0b0c;color:#e8e8e8;margin:0;padding:20px;max-width:480px;margin:auto}
h1{font-weight:300;letter-spacing:.08em;color:#e0b060;font-size:1.4em}h2{font-weight:400;font-size:1.05em;color:#aaa;margin-top:28px}
.card{background:#161618;border-radius:14px;padding:16px;margin:12px 0}
label{display:block;font-size:.85em;color:#999;margin:10px 0 4px}
input,select{width:100%;box-sizing:border-box;padding:11px;border-radius:10px;border:1px solid #333;background:#0f0f10;color:#eee;font-size:1em}
button{background:#e0b060;color:#111;border:0;border-radius:10px;padding:11px 16px;font-size:1em;margin-top:12px;width:100%}
.sec{background:#2a2a2d;color:#ddd}.row{display:flex;justify-content:space-between;align-items:center;padding:6px 0;border-bottom:1px solid #222}
.row:last-child{border:0}.small{font-size:.85em;color:#888}.del{width:auto;margin:0;padding:6px 12px;background:#3a2222;color:#f99}
.msg{color:#e0b060}</style></head><body><h1>RELÓGIO</h1>)HTML";

void sendPage(const String &body) {
  String p = FPSTR(PAGE_HEAD);
  p += body;
  p += F("</body></html>");
  web.send(200, "text/html; charset=utf-8", p);
}

void pageRoot() {
  String b;
  if (portalMsg.length()) b += "<p class='msg'>" + htmlEscape(portalMsg) + "</p>";

  b += F("<h2>Adicionar rede Wi-Fi</h2><div class='card'><form method='POST' action='/save'>"
         "<label>Rede</label><select name='ssid' onchange=\"document.getElementById('o').style.display=this.value=='*'?'block':'none'\">");
  int n = scanCount;
  for (int i = 0; i < n && i < 20; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) continue;
    bool dup = false;
    for (int j = 0; j < i; j++) if (WiFi.SSID(j) == s) { dup = true; break; }
    if (dup) continue;
    b += "<option value=\"" + htmlEscape(s) + "\">" + htmlEscape(s) + " (" + String(WiFi.RSSI(i)) + " dBm)</option>";
  }
  b += F("<option value='*'>Outra (digitar)…</option></select>"
         "<div id='o' style='display:none'><label>Nome da rede</label><input name='other'></div>"
         "<label>Senha</label><input name='pass' type='password'>"
         "<button>Salvar e conectar</button></form>"
         "<form method='POST' action='/rescan'><button class='sec'>Procurar redes de novo</button></form></div>");
  if (n < 0) b += F("<p class='small'>Procurando redes… recarregue em alguns segundos.</p>");

  b += F("<h2>Redes salvas</h2><div class='card'>");
  if (cfg.netCount == 0) b += F("<p class='small'>Nenhuma rede salva.</p>");
  for (int i = 0; i < cfg.netCount; i++)
    b += "<div class='row'><span>" + htmlEscape(cfg.ssid[i]) +
         "</span><form method='POST' action='/del' style='margin:0'><input type='hidden' name='i' value='" + String(i) +
         "'><button class='del'>remover</button></form></div>";
  b += F("</div>");

  b += F("<h2>Hora e fuso</h2><div class='card'><form method='POST' action='/tz'>"
         "<label>Fuso horário</label><select name='tz'>");
  b += String("<option value='-1'") + (cfg.tzAuto ? " selected" : "") + ">Automático (pela localização)</option>";
  for (int i = 0; i < TZ_COUNT; i++) {
    if (!TZ_TABLE[i].inMenu) continue;
    b += "<option value='" + String(i) + "'" + (!cfg.tzAuto && cfg.tzManual == i ? " selected" : "") + ">" +
         TZ_TABLE[i].label + " (" + formatOffset(offsetOfPosix(TZ_TABLE[i].posix)) + ")</option>";
  }
  b += F("</select><label>Hora</label><select name='ta'>");
  b += String("<option value='1'") + (cfg.timeAuto ? " selected" : "") + ">Automática (internet)</option>";
  b += String("<option value='0'") + (!cfg.timeAuto ? " selected" : "") + ">Manual (ajustada no relógio)</option>";
  b += F("</select><button>Salvar</button></form></div>");

  b += F("<h2>Localização e clima</h2><div class='card'><form method='POST' action='/loc'>"
         "<label>Localização</label><select name='m'>");
  b += String("<option value='0'") + (!cfg.locManual ? " selected" : "") + ">Automática (pela internet — aproximada)</option>";
  b += String("<option value='1'") + (cfg.locManual ? " selected" : "") + ">Cidade que eu digitar</option>";
  b += F("</select><label>Cidade (ex.: São Carlos, SP)</label>");
  b += "<input name='city' value=\"" + htmlEscape(cfg.locQuery) + "\" placeholder='São Carlos, SP'>";
  b += F("<label>Clima no mostrador</label><select name='wx'>");
  b += String("<option value='1'") + (cfg.weatherOn ? " selected" : "") + ">Mostrar</option>";
  b += String("<option value='0'") + (!cfg.weatherOn ? " selected" : "") + ">Esconder</option>";
  b += F("</select><button>Salvar</button></form>");
  if (cfg.city.length()) b += "<p class='small'>Local atual: " + htmlEscape(cfg.city + ", " + cfg.region + " — " + cfg.country) + "</p>";
  b += F("<p class='small'>A cidade é procurada na próxima sincronização (ao tocar em “Sair”).</p></div>"
         "<p class='small'>Ao terminar, toque em “Sair” no relógio.</p>");
  sendPage(b);
}

void redirectHome() {
  web.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
  web.send(302, "text/plain", "");
}

void pageSave() {
  String ssid = web.arg("ssid");
  if (ssid == "*") ssid = web.arg("other");
  ssid.trim();
  String pass = web.arg("pass");
  if (!ssid.length()) { portalMsg = "Escolha uma rede."; redirectHome(); return; }
  addNetwork(ssid, pass);
  portalMsg = "Rede “" + ssid + "” salva. Testando conexão…";
  WiFi.begin(ssid.c_str(), pass.c_str());     // o AP continua no ar (modo AP+STA)
  sendPage("<p class='msg'>" + htmlEscape(portalMsg) +
           "</p><p class='small'>O resultado aparece na tela do relógio. Se o celular desconectar, "
           "reconecte em <b>" + htmlEscape(apName) + "</b>.</p><p><a href='/' style='color:#e0b060'>Voltar</a></p>");
}

void startPortal() {
  if (portalActive) return;
  portalActive = true;
  portalStarted = millis();
  portalMsg = "";
  uint8_t mac[6];
  WiFi.mode(WIFI_AP_STA);
  WiFi.macAddress(mac);
  char nm[20]; snprintf(nm, sizeof(nm), "Relogio-%02X%02X", mac[4], mac[5]);
  apName = nm;
  WiFi.softAP(apName.c_str(), AP_PASSWORD);
  delay(100);
  dns.start(53, "*", WiFi.softAPIP());
  WiFi.scanNetworks(true);                    // varredura assíncrona
  scanCount = -1;

  web.on("/", HTTP_GET, pageRoot);
  web.on("/save", HTTP_POST, pageSave);
  web.on("/rescan", HTTP_POST, []() { WiFi.scanDelete(); WiFi.scanNetworks(true); scanCount = -1; redirectHome(); });
  web.on("/del", HTTP_POST, []() { removeNetwork(web.arg("i").toInt()); portalMsg = "Rede removida."; redirectHome(); });
  web.on("/tz", HTTP_POST, []() {
    int t = web.arg("tz").toInt();
    cfg.tzAuto = t < 0;
    if (t >= 0 && t < TZ_COUNT) cfg.tzManual = t;
    cfg.timeAuto = web.arg("ta") != "0";
    saveSettings(); applyTz();
    portalMsg = "Hora e fuso salvos.";
    redirectHome();
  });
  web.on("/loc", HTTP_POST, []() {
    String q = web.arg("city"); q.trim();
    bool manual = web.arg("m") == "1" && q.length();
    if (manual && (q != cfg.locQuery || !cfg.locManual)) cfg.locPending = true;
    cfg.locManual = manual;
    if (q.length()) cfg.locQuery = q;
    cfg.weatherOn = web.arg("wx") != "0";
    if (!manual) cfg.locPending = false;
    saveSettings();
    portalMsg = manual ? "Cidade salva: será procurada ao sair." : "Localização automática.";
    if (web.arg("m") == "1" && !q.length()) portalMsg = "Digite o nome da cidade.";
    redirectHome();
  });
  web.onNotFound(redirectHome);               // portal cativo (abre a página sozinho no celular)
  web.begin();
  Serial.printf("[portal] AP %s  senha %s  IP %s\n", apName.c_str(), AP_PASSWORD, WiFi.softAPIP().toString().c_str());
}

void stopPortal() {
  if (!portalActive) return;
  web.stop();
  dns.stop();
  WiFi.scanDelete();
  WiFi.softAPdisconnect(true);
  portalActive = false;
  wifiOff();
  requestSync(true);                          // já testa as redes novas
}

void handlePortal() {
  if (!portalActive) return;
  dns.processNextRequest();
  web.handleClient();
  int sc = WiFi.scanComplete();
  if (sc >= 0) scanCount = sc;
  if (WiFi.status() == WL_CONNECTED && portalMsg.indexOf("Testando") >= 0)
    portalMsg = "Conectado a “" + WiFi.SSID() + "”!";
  if (millis() - portalStarted > PORTAL_TIMEOUT_MS) {
    stopPortal();
    if (screen == S_PORTAL) goTo(S_WATCH);
  }
}

// ---------------------------------------------------------------------
//  Desenho
// ---------------------------------------------------------------------
const uint8_t *curFont = nullptr;
void useFont(const uint8_t *f) {
  if (curFont == f) return;
  if (curFont) spr.unloadFont();
  spr.loadFont(f);
  curFont = f;
}

void txt(const uint8_t *font, const String &s, int x, int y, uint16_t fg, uint16_t bg = C_BG, uint8_t datum = MC_DATUM) {
  useFont(font);
  spr.setTextDatum(datum);
  spr.setTextColor(fg, bg);
  spr.drawString(s, x, y);
}

int txtW(const uint8_t *font, const String &s) { useFont(font); return spr.textWidth(s); }

// meia-largura útil da tela redonda numa linha y
int chordHalf(int y, int margin = 10) {
  int dy = abs(y - CY);
  int r = 120 - margin;
  return dy >= r ? 0 : (int)sqrtf((float)(r * r - dy * dy));
}

// corta o texto com "…" para caber na largura
String fit(const uint8_t *font, String s, int maxW) {
  if (txtW(font, s) <= maxW) return s;
  while (s.length() > 1) {
    // remove o último caractere UTF-8 inteiro
    int i = s.length() - 1;
    while (i > 0 && ((uint8_t)s[i] & 0xC0) == 0x80) i--;
    s.remove(i);
    if (txtW(font, s + "…") <= maxW) return s + "…";
  }
  return s;
}

// botão arredondado; devolve a área para o teste de toque
struct Btn { int x, y, w, h; };
Btn pillAt(const String &label, int cx, int cy, int w, uint16_t bg, uint16_t fg);
void sendMusic(const char *cmd);
bool hit(const Btn &b, int x, int y) { return x >= b.x - 6 && x < b.x + b.w + 6 && y >= b.y - 6 && y < b.y + b.h + 6; }

Btn pill(const String &label, int cy, int w, bool primary = false, const uint8_t *font = fontText) {
  Btn b = {CX - w / 2, cy - 15, w, 30};
  uint16_t bg = primary ? ACC : C_PANEL;
  spr.fillSmoothRoundRect(b.x, b.y, b.w, b.h, 15, bg, C_BG);
  txt(font, label, CX, cy + 1, primary ? C_BG : C_TEXT, bg);
  return b;
}

void title(const String &t, int y = 34) { txt(fontSmall, t, CX, y, ACC); }

// O relógio não lê o fim da carga (o LED da placa vem direto do BQ25170). Deduz pela tensão:
// com o cabo ligado, acima de 4,08 V (o relógio lê ~4,12 V com a bateria cheia) e SEM subir
// mais de 0,01 V por 15 minutos seguidos = carga terminada.
bool batteryFull() {
  static uint32_t lastRise = 0;
  static float peak = 0;
  if (!(onUsb || tcaCharging) || batVolts < 4.08f) { lastRise = 0; peak = 0; return false; }
  if (!lastRise || batVolts > peak + 0.01f) { peak = batVolts; lastRise = millis(); }
  return millis() - lastRise > 15UL * 60 * 1000;
}

void drawBattery(int cx, int cy) {
  String label;
  uint16_t col = C_GREY, fillCol = C_GREY;
  int pct = batPct;
  if (noBattery)  { label = "USB"; pct = -1; }
  else if (onUsb && batteryFull()) { label = "carregado"; pct = 100; fillCol = C_GREEN; }
  else if (onUsb) { label = "carregando"; pct = -1; fillCol = C_GREEN; }
  else if (pct >= 0) { label = String(pct) + "%"; fillCol = pct <= 15 ? C_RED : (pct <= 30 ? C_GOLD : C_GREEN); }
  else label = "--";
  int lw = txtW(fontSmall, label);
  int total = 22 + 6 + lw;
  int x = cx - total / 2, y = cy - 5;
  spr.drawRoundRect(x, y, 19, 10, 2, col);
  spr.fillRect(x + 19, y + 3, 2, 4, col);
  if (pct >= 0) {
    int w = max(1, (15 * pct + 50) / 100);
    spr.fillRect(x + 2, y + 2, w, 6, fillCol);
  } else if (onUsb || noBattery) {   // raio
    spr.fillTriangle(x + 10, y + 1, x + 6, y + 5, x + 10, y + 5, onUsb ? C_GREEN : col);
    spr.fillTriangle(x + 9, y + 5, x + 13, y + 5, x + 9, y + 9, onUsb ? C_GREEN : col);
  }
  txt(fontSmall, label, x + 22 + 6, cy, C_GREY, C_BG, ML_DATUM);
}

void drawToast() {
  if (millis() > toastUntil || !toastMsg.length()) return;
  int w = min(txtW(fontSmall, toastMsg) + 28, 190);
  int y = 206;
  spr.fillSmoothRoundRect(CX - w / 2, y - 13, w, 26, 13, ACC, C_BG);
  txt(fontSmall, fit(fontSmall, toastMsg, w - 20), CX, y + 1, C_BG, ACC);
}

// ---------------------------------------------------------------------
//  Telas
// ---------------------------------------------------------------------
Btn btns[8]; int nBtns = 0;      // botões da tela atual (para o toque)
void addBtn(const Btn &b) { if (nBtns < 8) btns[nBtns++] = b; }

// estado de edição
struct tm editTm;
bool editTimeAuto;
int tzChoice;                    // -1 = automático

// ---- clima ----
const char *wxText(int c) {
  if (c == 0) return "Céu limpo";
  if (c == 1) return "Poucas nuvens";
  if (c == 2) return "Parc. nublado";
  if (c == 3) return "Nublado";
  if (c == 45 || c == 48) return "Neblina";
  if (c >= 51 && c <= 57) return "Garoa";
  if (c >= 61 && c <= 67) return "Chuva";
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return "Neve";
  if (c >= 80 && c <= 82) return "Pancadas";
  if (c >= 95) return "Tempestade";
  return "—";
}

void cloudShape(int x, int y, uint16_t col) {          // nuvem ~18x10 centrada em (x,y)
  spr.fillSmoothCircle(x - 4, y + 1, 4, col, C_BG);
  spr.fillSmoothCircle(x + 1, y - 2, 5, col, C_BG);
  spr.fillSmoothCircle(x + 6, y + 1, 4, col, C_BG);
  spr.fillRect(x - 4, y + 1, 10, 4, col);
}

void drawWxIcon(int x, int y, int c, bool day) {
  uint16_t sun = rgb565(255, 200, 60), cl = C_TEXT, rain = rgb565(90, 160, 255);
  bool clear = c == 0 || c == 1, partly = c == 1 || c == 2;
  if (clear || partly) {
    int sx = partly ? x - 3 : x, sy = partly ? y - 3 : y;
    if (day) {
      spr.fillSmoothCircle(sx, sy, 4, sun, C_BG);
      for (int k = 0; k < 8; k++) {
        float a = k * 45 * DEG_TO_RAD;
        spr.drawWideLine(sx + 6 * cosf(a), sy + 6 * sinf(a), sx + 8 * cosf(a), sy + 8 * sinf(a), 1.2f, sun, C_BG);
      }
    } else {
      spr.fillSmoothCircle(sx, sy, 6, C_WHITE, C_BG);
      spr.fillSmoothCircle(sx + 3, sy - 2, 5, C_BG, C_BG);
    }
    if (partly) cloudShape(x + 3, y + 3, cl);
    return;
  }
  if (c == 45 || c == 48) {
    for (int k = -1; k <= 1; k++) spr.drawWideLine(x - 8, y + 4 * k, x + 8, y + 4 * k, 1.5f, cl, C_BG);
    return;
  }
  cloudShape(x, y - 2, cl);
  if ((c >= 51 && c <= 67) || (c >= 80 && c <= 82))
    for (int k = -1; k <= 1; k++) spr.drawWideLine(x + 4 * k, y + 5, x + 4 * k - 2, y + 9, 1.3f, rain, C_BG);
  else if ((c >= 71 && c <= 77) || c == 85 || c == 86)
    for (int k = -1; k <= 1; k++) spr.fillSmoothCircle(x + 4 * k, y + 7, 1, C_WHITE, C_BG);
  else if (c >= 95) {
    spr.drawWideLine(x + 1, y + 3, x - 2, y + 7, 1.5f, sun, C_BG);
    spr.drawWideLine(x - 2, y + 7, x + 2, y + 7, 1.5f, sun, C_BG);
    spr.drawWideLine(x + 2, y + 7, x - 1, y + 11, 1.5f, sun, C_BG);
  }
}

void drawWeatherLine(int cx, int cy) {
  String s = String((int)lroundf(wx.temp)) + "°  " + wxText(wx.code);
  int w = 20 + 6 + txtW(fontSmall, s);
  int x = cx - w / 2;
  drawWxIcon(x + 10, cy, wx.code, wx.isDay);
  txt(fontSmall, s, x + 26, cy, C_TEXT, C_BG, ML_DATUM);
}

void drawWatch() {
  struct timeval tv; gettimeofday(&tv, nullptr);
  struct tm t; localtime_r(&tv.tv_sec, &t);
  bool valid = timeValid();

  // marcas dos minutos/horas
  for (int i = 0; i < 60; i++) {
    float a = i * 6 * DEG_TO_RAD, s = sinf(a), c = -cosf(a);
    bool hr = i % 5 == 0;
    float r1 = hr ? 103 : 109, r2 = 113;
    spr.drawWideLine(CX + r1 * s, CY + r1 * c, CX + r2 * s, CY + r2 * c, hr ? 2.0f : 1.0f, hr ? C_DIM : C_DARK, C_BG);
  }
  // anel de segundos (varredura suave) — pode ser desligado em Menu > Tela
  if (valid && cfg.showSec) {
    float sec = t.tm_sec + tv.tv_usec / 1e6f;
    uint32_t end = (180 + (uint32_t)(sec * 6)) % 360;
    if (sec >= 0.2f) spr.drawArc(CX, CY, 119, 117, 180, end, ACC, C_BG, true);
    float a = sec * 6 * DEG_TO_RAD;
    spr.fillSmoothCircle(CX + 118 * sinf(a), CY - 118 * cosf(a), 3, ACC, C_BG);
  }

  // cidade / estado da sincronização
  String top;
  uint16_t topCol = C_GREY;
  if (portalActive) top = "Configurando Wi-Fi";
  else if (syncPhase == SP_WIFI) top = "Conectando…";
  else if (syncPhase == SP_GEO)  top = "Localizando…";
  else if (syncPhase == SP_NTP)  top = "Acertando hora…";
  else if (syncPhase == SP_WX)   top = "Clima…";
  else if (cfg.airplane)         top = "Modo avião";
  else if (!cfg.tzAuto) top = TZ_TABLE[cfg.tzManual].label;
  else top = cfg.city.length() ? cfg.city : String("Fuso ") + formatOffset(offsetOfPosix(currentPosix()));
  txt(fontSmall, fit(fontSmall, top, 150), CX, 44, topCol);
  if (notifUnread > 0) {                      // bolinha com o nº de notificações novas
    String n = notifUnread > 9 ? String("9+") : String(notifUnread);
    int w = max(18, txtW(fontSmall, n) + 10);
    spr.fillSmoothRoundRect(CX - w / 2, 9, w, 18, 9, ACC, C_BG);
    txt(fontSmall, n, CX, 18, C_BG, ACC);
  }

  if (!valid) {
    txt(fontTime, "--:--", CX, 114, C_DIM);
    txt(fontSmall, cfg.netCount ? "Aguardando internet" : "Segure para ajustar", CX, 160, C_GREY);
  } else {
    txt(fontSmall, DIAS[t.tm_wday], CX, 72, ACC);
    char hh[3], mm[3];
    snprintf(hh, 3, "%02d", t.tm_hour);
    snprintf(mm, 3, "%02d", t.tm_min);
    int wh = txtW(fontTime, hh), wc = txtW(fontTime, ":"), wm = txtW(fontTime, mm);
    int x0 = CX - (wh + wc + wm) / 2;
    txt(fontTime, hh, x0, 114, C_WHITE, C_BG, ML_DATUM);
    txt(fontTime, ":", x0 + wh, 111, ACC, C_BG, ML_DATUM);
    txt(fontTime, mm, x0 + wh + wc, 114, C_WHITE, C_BG, ML_DATUM);
    char d[24];
    snprintf(d, sizeof(d), "%02d %s %d", t.tm_mday, MESES[t.tm_mon], t.tm_year + 1900);
    bool showWx = cfg.weatherOn && wx.ok && (time(nullptr) - wx.at) < WX_MAX_AGE_S;
    txt(fontText, d, CX, showWx ? 152 : 160, C_TEXT);
    if (showWx) drawWeatherLine(CX, 178);
  }
  bool showWx = valid && cfg.weatherOn && wx.ok && (time(nullptr) - wx.at) < WX_MAX_AGE_S;
  int by = showWx ? 202 : 190;
  if (millis() > toastUntil) {                  // o aviso ocupa esse espaço
    bool st = cfg.stepsOn && imuAddr;
    if (PIN_BAT >= 0) drawBattery(st ? CX - 38 : CX, by);
    if (st) {
      String s = fmtThousands(stepsToday);
      int x = PIN_BAT >= 0 ? CX + 14 : CX - (txtW(fontSmall, s) + 14) / 2;
      // pegadinha: dois pontos ovais
      spr.fillSmoothRoundRect(x, by - 6, 4, 7, 2, ACC, C_BG);
      spr.fillSmoothRoundRect(x + 5, by - 2, 4, 7, 2, ACC, C_BG);
      txt(fontSmall, s, x + 13, by, C_GREY, C_BG, ML_DATUM);
    }
  }
}

String agoText(time_t t) {
  if (!t || !timeValid()) return "nunca";
  long s = (long)(time(nullptr) - t);
  if (s < 60) return "agora";
  if (s < 3600) return "há " + String(s / 60) + " min";
  if (s < 86400) return "há " + String(s / 3600) + " h";
  return "há " + String(s / 86400) + " d";
}

void pair(const String &label, const String &value, int y) {
  int half = chordHalf(y, 14);
  int lw = txtW(fontSmall, label + "  ");
  String v = fit(fontSmall, value, 2 * half - lw);
  int vw = txtW(fontSmall, v);
  int x = CX - (lw + vw) / 2;
  txt(fontSmall, label, x, y, C_GREY, C_BG, ML_DATUM);
  txt(fontSmall, v, x + lw, y, C_TEXT, C_BG, ML_DATUM);
}

void drawStatus() {
  title("STATUS");
  String loc = cfg.tzAuto ? (cfg.city.length() ? cfg.city + (cfg.region.length() ? String(", ") + cfg.region : String()) : String("desconhecido"))
                          : String(TZ_TABLE[cfg.tzManual].label);
  pair("Local", loc, 62);
  pair("Fuso", formatOffset(offsetOfPosix(currentPosix())) + (cfg.tzAuto ? " (auto)" : " (manual)"), 84);
  String w = portalActive ? "modo configuração" : (cfg.netCount ? String(cfg.netCount) + " rede(s) salva(s)" : String("nenhuma rede"));
  pair("Wi-Fi", w, 106);
  pair("Última rede", lastSsid.length() ? lastSsid : String("—"), 128);
  String s = syncBusy() ? String("em andamento") : (lastSyncMsg == "ok" ? agoText(lastSyncOk) : lastSyncMsg);
  pair("Sinc.", s, 150);
  char b[32];
  if (PIN_BAT >= 0) snprintf(b, sizeof(b), "%.2f V%s", batVolts, onUsb ? " (USB)" : "");
  else snprintf(b, sizeof(b), "nao configurada");
  pair("Bateria", b, 172);
  addBtn(pill(syncBusy() ? "Sincronizando…" : "Sincronizar", 204, 150, true, fontSmall));
}

const char *MENU_ITEMS[] = {"Notificações", "Hora e alarme", "Conexões", "Tela", "Desligar", "Voltar"};
const int MENU_N = 6;
void drawMenu() {
  title("MENU", 26);
  for (int i = 0; i < MENU_N; i++) {
    int y = 56 + i * 31;
    int w = (i == MENU_N - 1) ? 100 : min(176, 2 * chordHalf(y, 6) - 10);
    Btn b = {CX - w / 2, y - 13, w, 26};
    spr.fillSmoothRoundRect(b.x, b.y, b.w, b.h, 13, C_PANEL, C_BG);
    txt(fontSmall, MENU_ITEMS[i], CX, y + 1, C_TEXT, C_PANEL);
    addBtn(b);
  }
}

void triangle(int cx, int cy, bool up, uint16_t col) {
  if (up) spr.fillTriangle(cx - 9, cy + 5, cx + 9, cy + 5, cx, cy - 6, col);
  else    spr.fillTriangle(cx - 9, cy - 5, cx + 9, cy - 5, cx, cy + 6, col);
}

// áreas de edição da tela de hora: [0]=hora [1]=min [2]=dia [3]=mês [4]=ano
const int EF_X[5] = {82, 158, 64, 110, 168};
const int EF_Y[5] = {110, 110, 172, 172, 172};

void drawSetTime() {
  title("AJUSTAR HORA", 30);
  addBtn(pill(editTimeAuto ? "Automática: sim" : "Automática: não", 58, 160, false, fontSmall));
  uint16_t c = editTimeAuto ? C_DIM : C_WHITE;
  char b[16];
  snprintf(b, sizeof(b), "%02d", editTm.tm_hour); txt(fontMid, b, EF_X[0], EF_Y[0], c);
  txt(fontMid, ":", CX, EF_Y[0] - 2, ACC);
  snprintf(b, sizeof(b), "%02d", editTm.tm_min);  txt(fontMid, b, EF_X[1], EF_Y[1], c);
  snprintf(b, sizeof(b), "%02d", editTm.tm_mday); txt(fontText, b, EF_X[2], EF_Y[2], c);
  snprintf(b, sizeof(b), "%02d", editTm.tm_mon + 1); txt(fontText, b, EF_X[3], EF_Y[3], c);
  snprintf(b, sizeof(b), "%d", editTm.tm_year + 1900); txt(fontText, b, EF_X[4], EF_Y[4], c);
  txt(fontText, "/", 87, 172, C_GREY); txt(fontText, "/", 134, 172, C_GREY);
  for (int i = 0; i < 5; i++) {
    int dy = i < 2 ? 27 : 17;
    triangle(EF_X[i], EF_Y[i] - dy, true, ACC_DK);
    triangle(EF_X[i], EF_Y[i] + dy, false, ACC_DK);
  }
  addBtn(pill("Salvar", 214, 100, true, fontSmall));
}

int tzMenuNext(int cur, int dir) {     // percorre só os fusos do menu (+ automático = -1)
  for (int k = 0; k < TZ_COUNT + 1; k++) {
    cur += dir;
    if (cur < -1) cur = TZ_COUNT - 1;
    if (cur >= TZ_COUNT) cur = -1;
    if (cur == -1 || TZ_TABLE[cur].inMenu) return cur;
  }
  return -1;
}

void drawSetTz() {
  title("FUSO HORÁRIO", 30);
  String name, sub;
  const char *posix;
  if (tzChoice < 0) {
    name = "Automático";
    sub = cfg.city.length() ? "agora: " + cfg.city : String("pela localização na internet");
    posix = cfg.autoPosix.c_str();
  } else {
    name = TZ_TABLE[tzChoice].label;
    sub = "";
    posix = TZ_TABLE[tzChoice].posix;
  }
  txt(fontText, fit(fontText, name, 160), CX, 78, C_WHITE);
  if (sub.length()) txt(fontSmall, fit(fontSmall, sub, 170), CX, 102, C_GREY);
  long off = offsetOfPosix(posix);
  txt(fontSmall, formatOffset(off), CX, 124, ACC);
  if (timeValid()) {
    time_t t = time(nullptr) + off;
    struct tm g; gmtime_r(&t, &g);
    char b[8]; snprintf(b, sizeof(b), "%02d:%02d", g.tm_hour, g.tm_min);
    txt(fontMid, b, CX, 160, C_TEXT);
  }
  txt(fontText, "‹", 22, 110, ACC);
  txt(fontText, "›", 218, 110, ACC);
  addBtn(pill("Salvar", 210, 110, true, fontSmall));
}

static const uint16_t SYNC_OPTS[] = {15, 30, 60, 180, 360};
void drawWifi() {
  title("CONEXÕES", 26);
  String st;
  if (cfg.airplane) st = "Bluetooth e Wi-Fi desligados";
  else st = String(bleConnected ? "Celular conectado" : "Celular desconectado") + " · " + String(cfg.netCount) + " rede(s)";
  txt(fontSmall, fit(fontSmall, st, 196), CX, 50, cfg.airplane ? ACC : C_TEXT);
  String s = syncBusy() ? String("Sincronizando…") : "Sinc.: " + (lastSyncMsg == "ok" ? agoText(lastSyncOk) : lastSyncMsg);
  if (!syncBusy() && phoneTimeAt && (!lastSyncOk || phoneTimeAt > lastSyncOk)) s = "Sinc.: celular, " + agoText(phoneTimeAt);
  txt(fontSmall, fit(fontSmall, s, 190), CX, 70, C_GREY);
  addBtn(pillAt(cfg.airplane ? "Modo avião: ligado" : "Modo avião: desl.", CX, 98, 196, cfg.airplane ? ACC : C_PANEL, cfg.airplane ? C_BG : C_TEXT));
  addBtn(pill("Configurar Wi-Fi", 130, 196, false, fontSmall));
  addBtn(pillAt(cfg.wifiSync ? "Wi-Fi: sim" : "Wi-Fi: não", 70, 162, 96, C_PANEL, C_TEXT));
  addBtn(pillAt(String(cfg.syncMinutes) + " min", 172, 162, 96, C_PANEL, C_TEXT));
  addBtn(pill(syncBusy() ? "Aguarde…" : "Sincronizar agora", 194, 170, false, fontSmall));
  addBtn(pill("Voltar", 224, 80, false, fontSmall));
}

void drawPortal() {
  title("CONFIGURAR WI-FI", 34);
  txt(fontSmall, "1. No celular, conecte em", CX, 64, C_GREY);
  txt(fontText, apName, CX, 86, ACC);
  txt(fontSmall, "senha: " AP_PASSWORD, CX, 108, C_TEXT);
  txt(fontSmall, "2. Abra 192.168.4.1", CX, 134, C_GREY);
  if (portalMsg.length()) txt(fontSmall, fit(fontSmall, portalMsg, 190), CX, 160, C_GREEN);
  addBtn(pill("Sair", 198, 100, true, fontSmall));
}

Btn pillAt(const String &label, int cx, int cy, int w, uint16_t bg, uint16_t fg) {
  Btn b = {cx - w / 2, cy - 15, w, 30};
  spr.fillSmoothRoundRect(b.x, b.y, b.w, b.h, 15, bg, C_BG);
  txt(fontSmall, label, cx, cy + 1, fg, bg);
  return b;
}

void drawDisplay() {
  title("TELA", 30);
  int pct = (cfg.brightness * 100 + 127) / 255;
  // [0] brilho  [1] segundos  [2] cor  [3] economia  [4] escurecer  [5] apagar  [6] voltar
  Btn br = pill("Brilho: " + String(pct) + "%", 66, 170, false, fontSmall);
  // barrinha de brilho dentro do botão
  spr.fillRect(br.x + 24, br.y + br.h - 6, (br.w - 48) * pct / 100, 2, ACC);
  addBtn(br);
  addBtn(pillAt(cfg.showSec ? "Seg.: sim" : "Seg.: não", 72, 101, 92, C_PANEL, C_TEXT));
  addBtn(pillAt(THEMES[cfg.theme].name, 168, 101, 92, ACC, C_BG));
  String eco = !cfg.eco ? String("Eco: não") : cfg.cpuSleep ? String("Eco: máx") : String("Eco: sim");
  addBtn(pillAt(eco, 72, 136, 92, cfg.eco ? ACC : C_PANEL, cfg.eco ? C_BG : C_TEXT));
  addBtn(pillAt(cfg.dimAfter ? "Escurecer " + String(cfg.dimAfter) + "s" : String("Sem escurecer"), 168, 136, 92, C_PANEL, C_TEXT));
  String off = cfg.screenTimeout == 0 ? String("Apagar: não")
             : cfg.screenTimeout < 60 ? "Apagar " + String(cfg.screenTimeout) + "s"
             : "Apagar " + String(cfg.screenTimeout / 60) + "min";
  addBtn(pillAt(off, CX, 171, 120, C_PANEL, C_TEXT));
  addBtn(pill("Voltar", 206, 84, false, fontSmall));
}

// ---- submenu Hora e alarme ----
void drawClockMenu() {
  title("HORA E ALARME", 40);
  addBtn(pill("Ajustar hora", 78, 180, false, fontSmall));
  addBtn(pill("Fuso horário", 112, 190, false, fontSmall));
  String al = cfg.alarmOn ? String("Alarme: ") + (cfg.alarmH < 10 ? "0" : "") + cfg.alarmH + ":" + (cfg.alarmM < 10 ? "0" : "") + cfg.alarmM
                          : String("Alarme: desligado");
  addBtn(pill(al, 146, 190, cfg.alarmOn, fontSmall));
  addBtn(pill("Voltar", 186, 100, false, fontSmall));
}

void drawAlarm() {
  title("ALARME", 34);
  char b[8];
  uint16_t c = cfg.alarmOn ? C_WHITE : C_DIM;
  snprintf(b, sizeof(b), "%02d", cfg.alarmH); txt(fontMid, b, 82, 104, c);
  txt(fontMid, ":", CX, 102, ACC);
  snprintf(b, sizeof(b), "%02d", cfg.alarmM); txt(fontMid, b, 158, 104, c);
  triangle(82, 77, true, ACC_DK);  triangle(82, 131, false, ACC_DK);
  triangle(158, 77, true, ACC_DK); triangle(158, 131, false, ACC_DK);
  // [0] liga/desliga  [1] dias  [2] voltar
  addBtn(pillAt(cfg.alarmOn ? "Ligado" : "Desligado", 72, 164, 92, cfg.alarmOn ? ACC : C_PANEL, cfg.alarmOn ? C_BG : C_TEXT));
  addBtn(pillAt(cfg.alarmWeekdays ? "Seg a sex" : "Todo dia", 168, 164, 92, C_PANEL, C_TEXT));
  addBtn(pill("Salvar", 204, 100, true, fontSmall));
}

// A placa tem chave de energia no botão do meio (documentação do fabricante):
// segurar 3 s liga/desliga de verdade (consumo desligado ~7 µA).
void drawPower() {
  spr.drawArc(CX, 62, 18, 15, 210, 150, ACC, C_BG, true);   // ícone de energia (aberto em cima)
  spr.fillRect(CX - 2, 38, 4, 22, ACC);
  txt(fontText, "Para desligar:", CX, 102, C_WHITE);
  txt(fontSmall, "segure o botão do meio", CX, 128, C_GREY);
  txt(fontSmall, "por 3 segundos", CX, 148, C_GREY);
  txt(fontSmall, "(o mesmo para ligar)", CX, 168, C_DIM);
  addBtn(pill("Voltar", 202, 100, false, fontSmall));
}

void drawRing() {
  time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
  bool blink = (millis() / 500) % 2;
  txt(fontSmall, "ALARME", CX, 50, blink ? ACC : C_WHITE);
  char b[8]; snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
  txt(fontTime, b, CX, 104, C_WHITE);
  addBtn(pill("Parar", 156, 150, true, fontText));
  addBtn(pill("Soneca 5 min", 196, 160, false, fontSmall));
}

// só mantém caracteres que existem na fonte (emojis etc. viram nada)
String cleanText(const String &in) {
  static const char *EXTRA = "°·ÀÁÂÃÇÉÊÍÓÔÕÚÜàáâãçéêíóôõúü–•…‹›←↑→↓−";
  String out;
  for (int i = 0; i < (int)in.length();) {
    uint8_t c = in[i];
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    String ch = in.substring(i, min((int)in.length(), i + n));
    if (n == 1) { if (c >= 32 && c < 127) out += (char)c; else if (c == '\n') out += ' '; }
    else if (strstr(EXTRA, ch.c_str())) out += ch;
    else if (ch == "è" || ch == "ë") out += 'e';
    else if (ch == "ì" || ch == "ï") out += 'i';
    else if (ch == "ò" || ch == "ö") out += 'o';
    else if (ch == "ù") out += 'u';
    else if (ch == "ñ") out += 'n';
    else if (ch == "’" || ch == "‘") out += '\'';
    else if (ch == "“" || ch == "”") out += '"';
    i += n;
  }
  out.trim();
  while (out.indexOf("  ") >= 0) out.replace("  ", " ");
  return out;
}

// quebra o texto em linhas respeitando a largura útil da tela redonda
int drawWrapped(const uint8_t *font, const String &text, int y, int lineH, int maxLines, uint16_t col) {
  String rest = text; int lines = 0;
  while (rest.length() && lines < maxLines) {
    int maxW = 2 * chordHalf(y, 14);
    String line = "";
    int cut = 0;
    while (true) {
      int sp = rest.indexOf(' ', cut);
      String cand = rest.substring(0, sp < 0 ? rest.length() : sp);
      if (txtW(font, cand) > maxW) break;
      line = cand; cut = sp < 0 ? rest.length() : sp + 1;
      if (sp < 0) break;
    }
    if (!line.length()) { line = fit(font, rest, maxW); cut = rest.length(); }   // palavra enorme
    if (lines == maxLines - 1 && cut < (int)rest.length()) line = fit(font, line + "…", maxW);
    txt(font, line, CX, y, col);
    rest = rest.substring(min(cut, (int)rest.length()));
    y += lineH; lines++;
  }
  return lines;
}

// quebra em linhas de largura fixa (para rolar o texto)
std::vector<String> wrapFixed(const uint8_t *font, const String &text, int maxW) {
  std::vector<String> out;
  String rest = text;
  while (rest.length()) {
    String line = ""; int cut = 0;
    while (true) {
      int sp = rest.indexOf(' ', cut);
      String cand = rest.substring(0, sp < 0 ? rest.length() : sp);
      if (txtW(font, cand) > maxW) break;
      line = cand; cut = sp < 0 ? rest.length() : sp + 1;
      if (sp < 0) break;
    }
    if (!line.length()) {                       // palavra maior que a linha: corta no meio
      int i = 1;
      while (i < (int)rest.length() && txtW(font, rest.substring(0, i + 1)) <= maxW) i++;
      while (i < (int)rest.length() && ((uint8_t)rest[i] & 0xC0) == 0x80) i++;
      line = rest.substring(0, i); cut = i;
    }
    out.push_back(line);
    rest = rest.substring(min(cut, (int)rest.length()));
  }
  return out;
}

const int NOTIF_LINES = 4;   // linhas do texto visíveis por vez
void drawNotif() {
  if (notifCount == 0) {
    title("NOTIFICAÇÕES", 40);
    txt(fontText, "Nada por aqui", CX, 100, C_TEXT);
    txt(fontSmall, cfg.airplane ? "Modo avião ligado" : (bleConnected ? "Celular conectado" : "Celular desconectado"),
        CX, 130, bleConnected ? C_GREEN : C_GREY);
    if (!bleConnected && !cfg.airplane) txt(fontSmall, "Abra o Gadgetbridge", CX, 152, C_GREY);
    return;
  }
  const Notif &n = notifs[notifIdx];
  txt(fontSmall, fit(fontSmall, n.call ? String("LIGAÇÃO") : n.app, 150), CX, 30, ACC);
  int y = 56;
  if (n.title.length()) { txt(fontText, fit(fontText, n.title, 2 * chordHalf(y, 12)), CX, y, C_WHITE); y += 28; }
  std::vector<String> lines = wrapFixed(fontSmall, n.body, 170);
  int maxScroll = max(0, (int)lines.size() - NOTIF_LINES);
  notifScroll = constrain(notifScroll, 0, maxScroll);
  for (int i = 0; i < NOTIF_LINES && notifScroll + i < (int)lines.size(); i++)
    txt(fontSmall, lines[notifScroll + i], CX, y + i * 21, C_TEXT);
  // setinhas indicando que dá para rolar
  if (notifScroll > 0) spr.fillTriangle(CX - 6, y - 8, CX + 6, y - 8, CX, y - 14, ACC);
  if (notifScroll < maxScroll) spr.fillTriangle(CX - 6, 176, CX + 6, 176, CX, 182, ACC);
  struct tm t; localtime_r(&n.t, &t);
  char f[48]; snprintf(f, sizeof(f), "%d/%d  ·  %02d:%02d", notifIdx + 1, notifCount, t.tm_hour, t.tm_min);
  txt(fontSmall, f, CX, 198, C_GREY);
  addBtn(pill("Limpar", 224, 80, false, fontSmall));
}

// ---- passos ----
String fmtThousands(uint32_t v) {
  String s = String(v);
  for (int i = s.length() - 3; i > 0; i -= 3) s = s.substring(0, i) + "." + s.substring(i);
  return s;
}

void drawSteps() {
  title("PASSOS", 34);
  float frac = cfg.stepGoal ? min(1.0f, stepsToday / (float)cfg.stepGoal) : 0;
  // arco de progresso colado na borda (abre embaixo)
  spr.drawArc(CX, CY, 118, 112, 40, 320, C_PANEL, C_BG, true);
  if (frac > 0) spr.drawArc(CX, CY, 118, 112, 40, 40 + (uint32_t)(280 * frac), ACC, C_BG, true);
  if (!imuAddr) {
    txt(fontText, "Sensor não", CX, 92, C_TEXT);
    txt(fontText, "encontrado", CX, 118, C_TEXT);
  } else {
    txt(fontMid, cfg.stepsOn ? fmtThousands(stepsToday) : String("—"), CX, 90, C_WHITE);
    txt(fontSmall, cfg.stepsOn ? "de " + fmtThousands(cfg.stepGoal) + " passos" : String("contagem desligada"), CX, 120, C_GREY);
  }
  addBtn(pillAt(cfg.stepsOn ? "Contar: sim" : "Contar: não", 78, 158, 84, cfg.stepsOn ? ACC : C_PANEL, cfg.stepsOn ? C_BG : C_TEXT));
  addBtn(pillAt("Meta", 162, 158, 76, C_PANEL, C_TEXT));
  addBtn(pill("Voltar", 194, 90, false, fontSmall));
}

// ---- música do celular ----
void drawPlayIcon(int cx, int cy, bool playing, uint16_t col) {
  if (playing) { spr.fillRect(cx - 8, cy - 10, 6, 20, col); spr.fillRect(cx + 2, cy - 10, 6, 20, col); }
  else spr.fillTriangle(cx - 6, cy - 11, cx - 6, cy + 11, cx + 11, cy, col);
}
void drawSkipIcon(int cx, int cy, bool next, uint16_t col) {
  int d = next ? 1 : -1;
  spr.fillTriangle(cx - 9 * d, cy - 8, cx - 9 * d, cy + 8, cx + 1 * d, cy, col);
  spr.fillTriangle(cx - 1 * d, cy - 8, cx - 1 * d, cy + 8, cx + 9 * d, cy, col);
  spr.fillRect(next ? cx + 9 : cx - 11, cy - 8, 2, 16, col);
}

void drawMusic() {
  title("MÚSICA", 34);
  if (!bleConnected) {
    txt(fontText, "Celular", CX, 100, C_TEXT);
    txt(fontText, "desconectado", CX, 126, C_TEXT);
    return;
  }
  txt(fontText, fit(fontText, musicTrack.length() ? musicTrack : String("Nada tocando"), 190), CX, 70, C_WHITE);
  txt(fontSmall, fit(fontSmall, musicArtist, 180), CX, 94, C_GREY);
  // [0] anterior  [1] tocar/pausar  [2] próxima  [3] vol −  [4] vol +
  addBtn({40, 118, 48, 44});  drawSkipIcon(64, 140, false, C_TEXT);
  spr.fillSmoothCircle(CX, 140, 26, ACC, C_BG);
  addBtn({CX - 28, 112, 56, 56}); drawPlayIcon(CX, 140, musicPlaying, C_BG);
  addBtn({152, 118, 48, 44}); drawSkipIcon(176, 140, true, C_TEXT);
  addBtn(pillAt("vol −", 84, 196, 66, C_PANEL, C_TEXT));
  addBtn(pillAt("vol +", 156, 196, 66, C_PANEL, C_TEXT));
}

// Reenvia a configuração da tela (formato de cor, orientação, modo normal).
// Se algum comando "perdido" chegar ao controlador, a imagem saía torta/listrada;
// com isso ela se corrige sozinha no quadro seguinte.
void displayRepair(bool force = false) {
  static uint32_t last = 0;
  if (!force && millis() - last < 1000) return;
  last = millis();
  tft.writecommand(0x13);                        // modo normal (sem área parcial)
  tft.writecommand(0x38);                        // sai do modo "idle"
  tft.writecommand(0x3A); tft.writedata(0x05);   // 16 bits por pixel
  tft.setRotation(SCREEN_ROT);                            // MADCTL
  tft.writecommand(0x21);                        // inversão (como no init do GC9A01)
  tft.writecommand(0x29);                        // tela ligada
}

void render() {
  nBtns = 0;
  spr.fillSprite(C_BG);
  switch (screen) {
    case S_WATCH:   drawWatch(); break;
    case S_STATUS:  drawStatus(); break;
    case S_MENU:    drawMenu(); break;
    case S_TIME:    drawSetTime(); break;
    case S_TZ:      drawSetTz(); break;
    case S_WIFI:    drawWifi(); break;
    case S_PORTAL:  drawPortal(); break;
    case S_DISPLAY: drawDisplay(); break;
    case S_NOTIF:   drawNotif(); break;
    case S_MUSIC:   drawMusic(); break;
    case S_STEPS:   drawSteps(); break;
    case S_CLOCK:   drawClockMenu(); break;
    case S_ALARM:   drawAlarm(); break;
    case S_RING:    drawRing(); break;
    case S_POWER:   drawPower(); break;
  }
  drawToast();
  displayRepair();
  spr.pushSprite(0, 0);
}

// ---------------------------------------------------------------------
//  Navegação e toque
// ---------------------------------------------------------------------
void goTo(Screen s) {
  screen = s;
  needRedraw = true;
  if (s == S_TIME) {
    time_t now = timeValid() ? time(nullptr) : 1767268800;   // 01/01/2026 12:00 se sem hora
    localtime_r(&now, &editTm);
    editTm.tm_sec = 0;
    editTimeAuto = cfg.timeAuto && cfg.netCount > 0;
  }
  if (s == S_TZ) tzChoice = cfg.tzAuto ? -1 : cfg.tzManual;
  if (s == S_PORTAL) startPortal();
  if (s == S_NOTIF) notifUnread = 0;
}

int daysInMonth(int m, int y) {
  static const int D[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  return (m == 1 && leap) ? 29 : D[m];
}

void editField(int f, int dir) {
  editTimeAuto = false;
  int y = editTm.tm_year + 1900;
  switch (f) {
    case 0: editTm.tm_hour = (editTm.tm_hour + dir + 24) % 24; break;
    case 1: editTm.tm_min  = (editTm.tm_min + dir + 60) % 60; break;
    case 2: { int dm = daysInMonth(editTm.tm_mon, y); editTm.tm_mday = (editTm.tm_mday - 1 + dir + dm) % dm + 1; } break;
    case 3: editTm.tm_mon  = (editTm.tm_mon + dir + 12) % 12; break;
    case 4: editTm.tm_year = constrain(y + dir, 2024, 2099) - 1900; break;
  }
  int dm = daysInMonth(editTm.tm_mon, editTm.tm_year + 1900);
  if (editTm.tm_mday > dm) editTm.tm_mday = dm;
}

void saveTime() {
  cfg.timeAuto = editTimeAuto;
  saveSettings();
  if (!editTimeAuto) {
    editTm.tm_isdst = -1;
    time_t t = mktime(&editTm);               // interpreta no fuso atual
    struct timeval tv = {t, 0};
    settimeofday(&tv, nullptr);
    lastSyncMsg = "ok (hora manual)";
    toast("Hora ajustada");
  } else {
    toast("Hora automática");
    requestSync(true);
  }
  goTo(S_WATCH);
}

void onGesture(Gesture g, int x, int y) {
  if (g == G_NONE) return;
  needRedraw = true;
  int b = -1;
  if (g == G_TAP) {                       // botão mais próximo do toque (entre os atingidos)
    long best = LONG_MAX;
    for (int i = 0; i < nBtns; i++)
      if (hit(btns[i], x, y)) {
        long dx = x - (btns[i].x + btns[i].w / 2), dy = y - (btns[i].y + btns[i].h / 2);
        long d = dx * dx / 4 + dy * dy;      // pesa mais a distância vertical
        if (d < best) { best = d; b = i; }
      }
  }

  switch (screen) {
    case S_WATCH:
      if (g == G_UP) goTo(S_MENU);
      else if (g == G_LONG) goTo(S_POWER);           // segurar o dedo no mostrador: desligar
      else if (g == G_LEFT) goTo(S_STATUS);
      else if (g == G_RIGHT) { notifIdx = 0; notifScroll = 0; goTo(S_NOTIF); }
      else if (g == G_DOWN) goTo(S_MUSIC);
      break;

    case S_STATUS:
      if (g == G_RIGHT || g == G_DOWN) goTo(S_WATCH);
      else if (b == 0) { requestSync(true); if (cfg.netCount == 0) toast("Configure o Wi-Fi"); }
      break;

    case S_MENU:
      if (g == G_RIGHT || g == G_DOWN) goTo(S_WATCH);
      else if (b == 0) { notifIdx = 0; goTo(S_NOTIF); }
      else if (b == 1) goTo(S_CLOCK);
      else if (b == 2) goTo(S_WIFI);
      else if (b == 3) goTo(S_DISPLAY);
      else if (b == 4) goTo(S_POWER);
      else if (b == 5) goTo(S_WATCH);
      break;

    case S_TIME:
      if (g == G_RIGHT || g == G_DOWN) { goTo(S_CLOCK); break; }
      if (b == 0) { editTimeAuto = !editTimeAuto; break; }
      if (b == 1) { saveTime(); break; }
      if (g == G_TAP)
        for (int f = 0; f < 5; f++) {
          int hw = f < 2 ? 32 : 22, hh = f < 2 ? 32 : 24;
          if (abs(x - EF_X[f]) <= hw && abs(y - EF_Y[f]) <= hh) {
            editField(f, y < EF_Y[f] ? +1 : -1);
            break;
          }
        }
      break;

    case S_TZ:
      if (g == G_DOWN) { goTo(S_CLOCK); break; }
      if (g == G_LEFT)  { tzChoice = tzMenuNext(tzChoice, +1); break; }
      if (g == G_RIGHT) { tzChoice = tzMenuNext(tzChoice, -1); break; }
      if (b == 0) {
        cfg.tzAuto = tzChoice < 0;
        if (tzChoice >= 0) cfg.tzManual = tzChoice;
        saveSettings(); applyTz();
        toast(cfg.tzAuto ? "Fuso automático" : "Fuso salvo");
        if (cfg.tzAuto) requestSync(true);
        goTo(S_WATCH);
      } else if (g == G_TAP && y > 60 && y < 180) {
        tzChoice = tzMenuNext(tzChoice, x < CX ? -1 : +1);
      }
      break;

    case S_WIFI:
      if (g == G_RIGHT || g == G_DOWN || b == 5) { goTo(S_MENU); break; }
      if (b == 0) {
        cfg.airplane = !cfg.airplane;
        saveSettings();
        bleSetEnabled(!cfg.airplane);
        toast(cfg.airplane ? "Modo avião ligado" : "Modo avião desligado");
      } else if (b == 1) {
        if (cfg.airplane) toast("Desligue o modo avião");
        else if (syncBusy()) toast("Aguarde a sincronização");
        else goTo(S_PORTAL);
      } else if (b == 2) {
        cfg.wifiSync = !cfg.wifiSync; saveSettings();
      } else if (b == 3) {
        int i = 0; while (i < 5 && SYNC_OPTS[i] != cfg.syncMinutes) i++;
        cfg.syncMinutes = SYNC_OPTS[(i + 1) % 5];
        saveSettings();
        nextSyncAt = millis() + (uint32_t)cfg.syncMinutes * 60000UL;
      } else if (b == 4) {
        if (cfg.airplane) toast("Desligue o modo avião");
        else { requestSync(true); if (cfg.netCount == 0) toast("Nenhuma rede salva"); }
      }
      break;

    case S_PORTAL:
      if (b == 0) { stopPortal(); goTo(S_WATCH); toast("Sincronizando…"); }
      break;

    case S_NOTIF:
      if (notifCount == 0) { if (g != G_NONE && g != G_TAP) goTo(S_WATCH); break; }
      if (b == 0) { notifCount = 0; notifIdx = 0; notifUnread = 0; toast("Notificações apagadas"); break; }
      if (g == G_UP) notifScroll++;                                       // rola o texto para baixo
      else if (g == G_DOWN) { if (notifScroll > 0) notifScroll--; else goTo(S_WATCH); }
      else if (g == G_LEFT) {                                             // mais antiga
        if (notifIdx + 1 < notifCount) { notifIdx++; notifScroll = 0; } else goTo(S_WATCH);
      } else if (g == G_RIGHT) {                                          // mais nova
        if (notifIdx > 0) { notifIdx--; notifScroll = 0; } else goTo(S_WATCH);
      } else if (g == G_TAP && y > 60 && y < 190) {                       // toque: próxima página do texto
        notifScroll += NOTIF_LINES - 1;
      }
      break;

    case S_STEPS:
      if (g == G_RIGHT || g == G_DOWN || b == 2) { saveSettings(); goTo(S_MENU); break; }
      if (b == 0) { cfg.stepsOn = !cfg.stepsOn; imuRefresh(); saveSettings(); }
      else if (b == 1) {
        static const uint16_t GOALS[] = {4000, 6000, 8000, 10000, 12000, 15000};
        int i = 0; while (i < 6 && GOALS[i] != cfg.stepGoal) i++;
        cfg.stepGoal = GOALS[(i + 1) % 6];
      }
      break;

    case S_MUSIC:
      if (g == G_UP || g == G_RIGHT || g == G_LEFT) { goTo(S_WATCH); break; }
      if (b == 0) sendMusic("previous");
      else if (b == 1) { sendMusic(musicPlaying ? "pause" : "play"); musicPlaying = !musicPlaying; }
      else if (b == 2) sendMusic("next");
      else if (b == 3) sendMusic("volumedown");
      else if (b == 4) sendMusic("volumeup");
      break;

    case S_DISPLAY:
      if (g == G_RIGHT || g == G_DOWN || b == 6) { saveSettings(); goTo(S_MENU); break; }
      if (b == 5) {
        static const uint16_t OFFS[] = {0, 30, 60, 300};
        int i = 0; while (i < 4 && OFFS[i] != cfg.screenTimeout) i++;
        cfg.screenTimeout = OFFS[(i + 1) % 4];
      }
      if (b == 4) {
        static const uint8_t DIMS[] = {5, 10, 20, 30, 0};
        int i = 0; while (i < 5 && DIMS[i] != cfg.dimAfter) i++;
        cfg.dimAfter = DIMS[(i + 1) % 5];
      } else if (b == 3) {                    // não -> sim -> máx (com sono do processador) -> não
        if (!cfg.eco) { cfg.eco = true; cfg.cpuSleep = false; }
        else if (!cfg.cpuSleep) cfg.cpuSleep = true;
        else { cfg.eco = false; cfg.cpuSleep = false; }
        applyEco(); saveSettings();
        toast(!cfg.eco ? "Economia desligada" : cfg.cpuSleep ? "Eco máx" : "Economia ligada");
      }
      else if (b == 0) {
        static const uint8_t BRIGHT_OPTS[] = {26, 64, 128, 191, 255};   // 10, 25, 50, 75, 100 %
        int i = 0; while (i < 5 && BRIGHT_OPTS[i] <= cfg.brightness) i++;
        cfg.brightness = BRIGHT_OPTS[i % 5];
        setBacklight(cfg.brightness);
      } else if (b == 1) {
        cfg.showSec = !cfg.showSec;
      } else if (b == 2) {
        cfg.theme = (cfg.theme + 1) % THEME_COUNT;
        applyTheme();
      }
      break;

    case S_CLOCK:
      if (g == G_RIGHT || g == G_DOWN || b == 3) { goTo(S_MENU); break; }
      if (b == 0) goTo(S_TIME);
      else if (b == 1) goTo(S_TZ);
      else if (b == 2) goTo(S_ALARM);
      break;

    case S_ALARM:
      if (g == G_RIGHT || g == G_DOWN || b == 2) {
        saveSettings();
        if (b == 2) toast(cfg.alarmOn ? "Alarme salvo" : "Alarme desligado");
        goTo(S_CLOCK); break;
      }
      if (b == 0) cfg.alarmOn = !cfg.alarmOn;
      else if (b == 1) cfg.alarmWeekdays = !cfg.alarmWeekdays;
      else if (g == G_TAP && y > 60 && y < 145) {
        bool up = y < 104;
        if (x < CX) cfg.alarmH = (cfg.alarmH + (up ? 1 : 23)) % 24;
        else        cfg.alarmM = (cfg.alarmM + (up ? 5 : 55)) % 60;
        cfg.alarmOn = true;
      }
      break;

    case S_POWER:
      if (b == 0 || g == G_RIGHT || g == G_DOWN) goTo(S_WATCH);
      break;

    case S_RING:
      if (b == 0) { alarmRinging = false; goTo(S_WATCH); }
      else if (b == 1) { alarmRinging = false; snoozeUntil = time(nullptr) + 300; toast("Soneca: 5 min"); goTo(S_WATCH); }
      break;
  }
}

// ---------------------------------------------------------------------
//  Energia: apagar/acender e light sleep
// ---------------------------------------------------------------------
void screenDim() {
  if (!screenOn || dimmed) return;
  dimmed = true;
  if (screen != S_WATCH && screen != S_PORTAL && screen != S_RING) goTo(S_WATCH);
  setBacklight(DIM_LEVEL);
  needRedraw = true;
}

void screenSleep() {
  setBacklight(0);
  // controlador da tela dormindo também (~2–5 mA). Antes isso parecia "travar" a tela,
  // mas o culpado era um erro na conta do tempo; ao acordar a configuração é reenviada.
  tft.writecommand(0x28);     // tela desligada
  tft.writecommand(0x10);     // controlador dormindo
  screenOn = false;
  dimmed = false;
  bleSlowLink(true);
  if (screen != S_PORTAL) screen = S_WATCH;
}

void screenWake() {
  lastActivity = millis();
  if (screenOn && dimmed) {                 // só estava escurecida: volta o brilho
    dimmed = false;
    wakeTime = millis();
    setBacklight(cfg.brightness);
    needRedraw = true;
    return;
  }
  if (screenOn) return;
  wakeTime = millis();
  tft.writecommand(0x11);     // acorda o controlador
  delay(120);                 // tempo exigido pelo GC9A01 após "sleep out"
  tft.writecommand(0x29);     // tela ligada
  displayRepair(true);
  screenOn = true;
  bleSlowLink(false);
  wakePending = true;         // backlight só depois do 1º quadro
  needRedraw = true;
  updateBattery(true);
}

void lightSleepIfIdle() {
#if ENABLE_LIGHT_SLEEP
  if (screenOn || portalActive || syncBusy() || tp.down) return;
  int32_t msToSync = (int32_t)(nextSyncAt - millis());
  if (msToSync < 50) return;
  uint64_t us = (uint64_t)min<int32_t>(msToSync, 60000) * 1000ULL;
  gpio_wakeup_enable((gpio_num_t)PIN_TP_INT, GPIO_INTR_LOW_LEVEL);
  if (PIN_BUTTON >= 0) gpio_wakeup_enable((gpio_num_t)PIN_BUTTON, GPIO_INTR_LOW_LEVEL);  // botão
  esp_sleep_enable_gpio_wakeup();
  esp_sleep_enable_timer_wakeup(us);
  Serial.flush();
  esp_light_sleep_start();
  gpio_wakeup_disable((gpio_num_t)PIN_TP_INT);
  if (PIN_BUTTON >= 0) gpio_wakeup_disable((gpio_num_t)PIN_BUTTON);
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO) {
    tpIrq = true;             // pode ter sido um toque: lê o touch
    swallowTouch = true;
    screenWake();
  }
#endif
}

// ---------------------------------------------------------------------
//  "Eco máx": com a tela APAGADA o processador fica ocioso a maior parte do
//  tempo (espera de 150 ms entre voltas do loop). O sono leve de verdade
//  derrubava o Bluetooth: o framework do Arduino para o ESP32-S3 vem sem
//  suporte a sono do Bluetooth (CONFIG_BT_CTRL_MODEM_SLEEP / CONFIG_PM_ENABLE).
// ---------------------------------------------------------------------
#define IDLE_WAIT_MS 150
extern QueueHandle_t bleLines;
bool canCpuSleep() {
  if (!cfg.eco || !cfg.cpuSleep || screenOn) return false;
  if (portalActive || syncBusy() || alarmRinging || callActive || tp.down) return false;
  if (millis() - lastMotionAt < 5000) return false;      // andando: ritmo normal para contar passos
  if (bleLines && uxQueueMessagesWaiting(bleLines)) return false;
  if (digitalRead(PIN_TP_INT) == LOW) return false;      // tem algo para ler no TCA (toque/botão)
  return true;
}

void cpuSleepSlice() {
  // espera interrompível: sai na hora se vier toque/botão (INT do TCA) ou mensagem do celular
  uint32_t t0 = millis();
  while (millis() - t0 < IDLE_WAIT_MS) {
    if (tpIrq || digitalRead(PIN_TP_INT) == LOW) break;
    if (bleLines && uxQueueMessagesWaiting(bleLines)) break;
    vTaskDelay(pdMS_TO_TICKS(10));                        // processador parado (instrução de espera)
  }
  sleepSlices++;
}

void sleepReport() {
  static uint32_t last = 0;
  if (millis() - last < 60000) return;
  last = millis();
  if (cfg.cpuSleep) Serial.printf("[eco max] esperas: %u | quedas do Bluetooth: %u\n", (unsigned)sleepSlices, (unsigned)bleDrops);
}

// ---------------------------------------------------------------------
//  SONO REAL (ESP-IDF): sono leve automático do processador + Bluetooth.
//  Uma "trava" mantém tudo acordado enquanto é preciso (tela acesa, USB,
//  Wi-Fi, alarme...). Sem a trava, o sistema dorme sozinho entre as
//  tarefas e acorda com o toque/botões (INT do TCA6408) e com o Bluetooth.
// ---------------------------------------------------------------------
#if SONO_REAL
esp_pm_lock_handle_t awakeLock = nullptr;
bool awakeHeld = false;

void pmBegin() {
  esp_log_level_set("*", ESP_LOG_WARN);   // sem as mensagens "I (...) gpio:" do ESP-IDF a cada leitura
  esp_pm_config_esp32s3_t pm = {};
  pm.max_freq_mhz = 80;
  pm.min_freq_mhz = 40;
  pm.light_sleep_enable = true;
  esp_err_t e = esp_pm_configure(&pm);
  Serial.printf("[sono] gerenciamento de energia: %s\n", e == ESP_OK ? "ligado" : esp_err_to_name(e));
  esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "acordado", &awakeLock);
  esp_pm_lock_acquire(awakeLock); awakeHeld = true;
  // toque/botões acordam o processador (INT do TCA6408, ativo em LOW)
  gpio_wakeup_enable((gpio_num_t)PIN_TP_INT, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
}

void pmUpdate() {
  if (!awakeLock) return;
  bool need = screenOn || !cfg.eco || !cfg.cpuSleep || portalActive || syncBusy() || alarmRinging ||
              callActive || onUsb || tcaCharging || tp.down;
  if (need && !awakeHeld)      { esp_pm_lock_acquire(awakeLock); awakeHeld = true; }
  else if (!need && awakeHeld) { esp_pm_lock_release(awakeLock); awakeHeld = false; }
}
#else
void pmBegin() {}
void pmUpdate() {}
#endif

// ---------------------------------------------------------------------
//  setup / loop
// ---------------------------------------------------------------------
// ---- diagnóstico: etapa atual do boot, impressa a cada 2 s por uma tarefa separada ----
volatile const char *bootStage = "inicio";
void heartbeatTask(void *) {
  for (;;) {
    Serial.printf("[vivo] %lus | etapa: %s | reset: %d | heap: %u\n", (unsigned long)(millis() / 1000),
                  (const char *)bootStage, (int)esp_reset_reason(), (unsigned)ESP.getFreeHeap());
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

void setup() {
  powerCheckAtBoot();                  // se foi "desligado", só segue daqui segurando o botão do meio
  Serial.begin(115200);
  xTaskCreatePinnedToCore(heartbeatTask, "vivo", 3072, nullptr, 2, nullptr, 0);
  { uint32_t t0 = millis(); while (!Serial && millis() - t0 < 1500) delay(10); }   // USB nativa: espera o PC
  Serial.println("\nRelogioSmart " FW_VERSION " - " BOARD_NAME);
  Serial.printf("[boot] heap livre %u, PSRAM %s\n", (unsigned)ESP.getFreeHeap(), psramFound() ? "sim" : "nao");

  setBacklight(0);
  Serial.println("[boot] iniciando tela...");
  bootStage = "tft.init";
  tft.init();
  tft.setRotation(SCREEN_ROT);
  tft.fillScreen(C_BG);
  Serial.println("[boot] tela ok");
  bootStage = "sprite";

  spr.setColorDepth(16);
  if (!spr.createSprite(240, 240)) {          // sem PSRAM: cai para 8 bits
    Serial.println("Sprite 16 bits falhou; usando 8 bits (ative a PSRAM no menu Ferramentas)");
    spr.setColorDepth(8);
    spr.createSprite(240, 240);
  }
  Serial.printf("[boot] quadro %d bits, heap livre %u\n", spr.getColorDepth(), (unsigned)ESP.getFreeHeap());

  bootStage = "preferencias";
  loadSettings();
  applyTheme();
  applyEco();
  pmBegin();
  applyTz();
  bootStage = "touch";
  touchBegin();
  Serial.println("[boot] touch ok");
  analogReadResolution(12);
  updateBattery(true);

  bootStage = "tarefas";
  syncMutex = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(syncTask, "sync", 12288, nullptr, 1, &syncTaskHandle, 0);

  bootStage = "primeiro quadro";
  render();
  setBacklight(cfg.brightness);
  Serial.println("[boot] primeiro quadro desenhado");
  bootStage = "rodando (loop)";
  lastActivity = millis();

  nextSyncAt = millis() + (uint32_t)cfg.syncMinutes * 60000UL;
  bleBegin();
  ledsBegin();
  if (cfg.netCount) requestSync();
  else toast("Menu > Wi-Fi para conectar", 5000);
}

// ---------------------------------------------------------------------
//  Bluetooth: conversa com o app Gadgetbridge (Android) se passando por um
//  "Bangle.js" — protocolo de texto pelo Nordic UART Service.
//  O celular manda linhas como:  \x10GB({"t":"notify","id":1,"src":"WhatsApp","title":"Ana","body":"oi"})
// ---------------------------------------------------------------------
#define NUS_SERVICE "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
#define NUS_RX      "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   // celular -> relógio
#define NUS_TX      "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   // relógio -> celular
NimBLECharacteristic *bleTx = nullptr;
NimBLEServer *bleSrv = nullptr;
uint16_t bleConnHandle = 0xFFFF;

// Tela acesa: conversa a cada 100–200 ms. Tela apagada: a cada 400–500 ms (pulando até
// 4 rodadas se não houver nada) — gasta menos; uma notificação atrasa no máx. ~2 s.
void bleSlowLink(bool slow) {
  if (!bleSrv || !bleConnected || bleConnHandle == 0xFFFF) return;
  if (slow) bleSrv->updateConnParams(bleConnHandle, 320, 400, 4, 800);
  else      bleSrv->updateConnParams(bleConnHandle, 80, 160, 4, 600);
}
QueueHandle_t bleLines;            // linhas completas (String*) para o loop principal
String bleBuf;                     // usado só na tarefa do BLE

class GbServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *) override { bleConnected = true; Serial.println("[ble] celular conectado"); }
  void onConnect(NimBLEServer *srv, ble_gap_conn_desc *desc) override {
    bleConnHandle = desc->conn_handle;
    bleSlowLink(!screenOn);
  }
  void onDisconnect(NimBLEServer *) override {
    bleConnected = false; bleDrops++; Serial.println("[ble] celular desconectado");
    if (!cfg.airplane) NimBLEDevice::startAdvertising();
  }
};

class GbRxCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c) override {
    std::string v = c->getValue();
    for (char ch : v) {
      if (ch == '\n') {
        if (bleBuf.length()) {
          String *line = new String(bleBuf);
          if (xQueueSend(bleLines, &line, 0) != pdTRUE) delete line;
        }
        bleBuf = "";
      } else if (bleBuf.length() < 4096) bleBuf += ch;
    }
  }
};

void bleSend(const String &line) {
  if (!bleConnected || !bleTx || !bleSrv) return;
  String m = line + "\r\n";            // o Gadgetbridge espera fim de linha "\r\n" (padrão do Bangle.js)
  // pedaços do tamanho que o celular aceita (MTU negociado), com folga entre eles
  int chunk = 20;
  std::vector<uint16_t> peers = bleSrv->getPeerDevices();
  if (!peers.empty()) chunk = constrain((int)bleSrv->getPeerMTU(peers[0]) - 3, 20, 180);
  for (int i = 0; i < (int)m.length(); i += chunk) {
    String part = m.substring(i, min((int)m.length(), i + chunk));
    bleTx->setValue((const uint8_t *)part.c_str(), part.length());
    bleTx->notify();
    delay(25);
  }
  Serial.printf("[ble] enviado: %s\n", line.c_str());
}

void bleSendStatus() {
  bleSend(String("{\"t\":\"status\",\"bat\":") + (batPct >= 0 ? batPct : 100) +
          ",\"chg\":" + ((onUsb || tcaCharging) ? 1 : 0) + "}");
}

void bleBegin() {
  bleLines = xQueueCreate(12, sizeof(String *));
  const char *name = BLE_NAME;
  NimBLEDevice::init(name);
  NimBLEDevice::setPower(ESP_PWR_LVL_P6);
  NimBLEDevice::setMTU(185);                                 // mensagens maiores por pacote
  NimBLEDevice::setSecurityAuth(true, false, false);       // aceita parear ("just works")
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEServer *srv = bleSrv = NimBLEDevice::createServer();
  srv->setCallbacks(new GbServerCB());
  srv->advertiseOnDisconnect(false);     // quem decide voltar a anunciar somos nós (modo avião)
  NimBLEService *svc = srv->createService(NUS_SERVICE);
  bleTx = svc->createCharacteristic(NUS_TX, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ);
  NimBLECharacteristic *rx = svc->createCharacteristic(NUS_RX, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  rx->setCallbacks(new GbRxCB());
  svc->start();
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(NUS_SERVICE);
  adv->setScanResponse(true);
  adv->setMinInterval(480);              // anuncia a cada 300–500 ms quando desconectado
  adv->setMaxInterval(800);
  if (!cfg.airplane) NimBLEDevice::startAdvertising();
  Serial.printf("[ble] anunciando como \"%s\" (memoria livre: %u)\n", name, (unsigned)ESP.getFreeHeap());
}

// modo avião: para de anunciar e derruba a conexão com o celular
void bleSetEnabled(bool on) {
  if (!bleSrv) return;
  if (on) { NimBLEDevice::startAdvertising(); return; }
  NimBLEDevice::stopAdvertising();
  for (uint16_t h : bleSrv->getPeerDevices()) bleSrv->disconnect(h);
  Serial.println("[ble] modo aviao: Bluetooth desligado");
}

// ---- Clima pela internet do celular ----
// O Gadgetbridge do Bangle.js busca uma URL para o relógio quando a opção
// "Permitir acesso à internet" está ligada nas configurações do dispositivo.
// Pedido:   {"t":"http","url":"...","id":"wx"}
// Resposta: GB({"t":"http","resp":"<corpo>","id":"wx"})  ou  {"t":"http","err":"..."}
// Antes de cada busca o relógio pede a posição ao GPS do celular ({"t":"gps_power"}).
// Se você estiver a mais de 5 km do último lugar, troca as coordenadas e o nome da cidade.
// Sem resposta em 60 s, usa a última cidade conhecida.
#define PHONE_GPS_WAIT_MS 60000UL
uint32_t phoneWxReqAt = 0;        // millis() do último pedido (0 = nenhum nesta conexão)
uint32_t gpsReqAt = 0;            // millis() do pedido de GPS em andamento (0 = nenhum)
uint32_t bleConnAt = 0;           // millis() da última conexão
bool phoneWxErrShown = false;

void requestPhoneWeather() {
  char url[300];
  snprintf(url, sizeof(url), "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,weather_code,is_day&daily=temperature_2m_max,temperature_2m_min"
           "&timezone=auto&forecast_days=1", cfg.lat, cfg.lon);
  phoneWxReqAt = millis(); if (!phoneWxReqAt) phoneWxReqAt = 1;
  Serial.println("[clima] pedindo pela internet do celular");
  bleSend(String("{\"t\":\"http\",\"url\":\"") + url + "\",\"id\":\"wx\"}");
}

// liga o GPS do celular; a busca do clima continua quando a posição chegar (ou em 60 s)
void startPhoneWeather() {
  phoneWxReqAt = millis(); if (!phoneWxReqAt) phoneWxReqAt = 1;
  gpsReqAt = phoneWxReqAt;
  Serial.println("[local] pedindo a posicao ao celular");
  bleSend("{\"t\":\"gps_power\",\"status\":true}");
}

void phoneGpsOff() {
  if (!gpsReqAt) return;
  gpsReqAt = 0;
  bleSend("{\"t\":\"gps_power\",\"status\":false}");
}

// nome da cidade pelas coordenadas (OpenStreetMap), também pela internet do celular
void requestPhoneCity() {
  char url[220];
  snprintf(url, sizeof(url), "https://nominatim.openstreetmap.org/reverse?format=json&lat=%.4f&lon=%.4f"
           "&zoom=10&accept-language=pt-BR", cfg.lat, cfg.lon);
  bleSend(String("{\"t\":\"http\",\"url\":\"") + url +
          "\",\"id\":\"city\",\"headers\":{\"User-Agent\":\"MarkOne-relogio/1.0\"}}");
}

void handlePhoneGps(const String &js) {
  if (!gpsReqAt) return;                         // não fomos nós que pedimos
  float la, lo;
  if (!jsonNum(js, nullptr, "lat", la) || !jsonNum(js, nullptr, "lon", lo)) return;
  if (isnan(la) || isnan(lo) || (la == 0 && lo == 0)) return;   // ainda sem posição
  phoneGpsOff();
  float dLat = la - cfg.lat, dLon = (lo - cfg.lon) * cosf(la * PI / 180.0f);
  float km = sqrtf(dLat * dLat + dLon * dLon) * 111.2f;
  Serial.printf("[local] posicao do celular %.4f, %.4f (%.0f km do ultimo lugar)\n", la, lo, km);
  if (km > 5 || (cfg.lat == 0 && cfg.lon == 0)) {
    cfg.lat = la; cfg.lon = lo; saveSettings();
    requestPhoneCity();
  }
  requestPhoneWeather();
}

void handlePhoneHttp(const String &js) {
  String err = jsonStr(js, "err");
  if (err.length()) {
    Serial.printf("[clima] o celular recusou: %s\n", err.c_str());
    if (!phoneWxErrShown) { phoneWxErrShown = true; toast("Gadgetbridge: permita internet", 5000); }
    return;
  }
  String body = jsonStr(js, "resp");            // já sem os \" do JSON de fora
  if (jsonStr(js, "id") == "city" || body.indexOf("\"address\"") >= 0) {   // resposta do nome da cidade
    const char *keys[] = {"city", "town", "village", "municipality", "county"};
    String name;
    for (const char *k : keys) { name = cleanText(jsonStr(body, k)); if (name.length()) break; }
    if (name.length() && name != cfg.city) {
      cfg.city = name; saveSettings(); needRedraw = true;
      Serial.printf("[local] cidade: %s\n", name.c_str());
    }
    return;
  }
  float t, c, d, mx, mn;
  if (!jsonNum(body, "\"current\":{", "temperature_2m", t) || !jsonNum(body, "\"current\":{", "weather_code", c)) {
    Serial.printf("[clima] resposta inesperada: %s\n", body.substring(0, 160).c_str());
    return;
  }
  if (!jsonNum(body, "\"current\":{", "is_day", d)) d = 1;
  if (!jsonNum(body, "\"daily\":{", "temperature_2m_max", mx)) mx = t;
  if (!jsonNum(body, "\"daily\":{", "temperature_2m_min", mn)) mn = t;
  wx.temp = t; wx.code = (int)c; wx.isDay = d > 0.5f; wx.tmax = mx; wx.tmin = mn;
  wx.ok = true; wx.at = phoneWxAt = time(nullptr);
  Serial.printf("[clima] pelo celular: %.1f C, codigo %d, max %.0f min %.0f\n", t, wx.code, mx, mn);
  needRedraw = true;
}

void sendMusic(const char *cmd) { bleSend(String("{\"t\":\"music\",\"n\":\"") + cmd + "\"}"); }

// código de clima do OpenWeatherMap (usado pelo celular) -> código WMO (usado aqui)
int owmToWmo(int c) {
  if (c >= 200 && c < 300) return 95;
  if (c >= 300 && c < 400) return 51;
  if (c >= 500 && c < 600) return (c == 520 || c == 521 || c == 522) ? 80 : 61;
  if (c >= 600 && c < 700) return 71;
  if (c >= 700 && c < 800) return 45;
  if (c == 800) return 0;
  if (c == 801) return 1;
  if (c == 802) return 2;
  return 3;
}

void addNotif(long id, const String &app, const String &title, const String &body, bool call) {
  // mesma id = atualização: tira a antiga
  for (int i = 0; i < notifCount; i++)
    if (notifs[i].id == id && id != 0) {
      for (int j = i; j < notifCount - 1; j++) notifs[j] = notifs[j + 1];
      notifCount--; break;
    }
  for (int j = min(notifCount, MAX_NOTIF - 1); j > 0; j--) notifs[j] = notifs[j - 1];
  String b = cleanText(body);
  if (b.length() > 700) b = b.substring(0, 700) + "…";
  notifs[0] = {id, cleanText(app), cleanText(title), b, time(nullptr), call};
  notifScroll = 0;
  if (notifCount < MAX_NOTIF) notifCount++;
  notifUnread++;
  notifIdx = 0;
  if (!call) { notifLed = true; notifLedColor = appColor(app); notifLedSince = millis(); }
  if (screen != S_PORTAL && screen != S_TIME) {
    screenWake();
    goTo(S_NOTIF);
    notifUnread = 0;
  }
  needRedraw = true;
}

void handleGbLine(String line) {
  while (line.length() && (uint8_t)line[0] < 32) line.remove(0, 1);   // tira o \x10
  // acerto de hora vindo do celular: setTime(1733412345);
  int st = line.indexOf("setTime(");
  if (st >= 0 && cfg.timeAuto) {
    long epoch = atol(line.c_str() + st + 8);
    if (epoch > 1700000000) {
      struct timeval tv = {epoch, 0};
      settimeofday(&tv, nullptr);
      phoneTimeAt = epoch;
      Serial.printf("[ble] hora acertada pelo celular: %ld\n", epoch);
      needRedraw = true;
    }
  }
  // fuso do celular: E.setTimeZone(-3.0) — usado sempre que o fuso estiver em automático
  // (mesmo com a cidade digitada: o celular sabe onde você está, ex.: viagem)
  int tz = line.indexOf("setTimeZone(");
  if (tz >= 0 && cfg.tzAuto) {
    float h = atof(line.c_str() + tz + 12);
    long offMin = lroundf(h * 60);
    if (offMin != offsetOfPosix(currentPosix()) / 60 && abs(offMin) <= 14 * 60) {
      char p[24];
      long a = labs(offMin);
      // POSIX usa o sinal invertido: UTC-3 vira "<-03>3"
      if (a % 60) snprintf(p, sizeof(p), "<%c%02ld%02ld>%c%ld:%02ld", offMin < 0 ? '-' : '+', a / 60, a % 60, offMin < 0 ? '+' : '-', a / 60, a % 60);
      else snprintf(p, sizeof(p), "<%c%02ld>%c%ld", offMin < 0 ? '-' : '+', a / 60, offMin < 0 ? '+' : '-', a / 60);
      cfg.autoPosix = p; cfg.autoIana = "";
      saveSettings(); applyTz();
      Serial.printf("[ble] fuso do celular: %s\n", p);
      toast("Fuso do celular aplicado");
      needRedraw = true;
    }
  }
  int g = line.indexOf("GB(");
  if (g < 0) return;
  int e = line.lastIndexOf(')');
  String js = line.substring(g + 3, e > g ? e : line.length());
  String t = jsonStr(js, "t");
  Serial.printf("[ble] %s\n", js.substring(0, 160).c_str());
  if (t == "notify") {
    String app = jsonStr(js, "src"), title = jsonStr(js, "title"), body = jsonStr(js, "body");
    String sender = jsonStr(js, "sender"), subject = jsonStr(js, "subject");
    if (!title.length()) title = sender.length() ? sender : subject;
    if (!app.length()) app = "Notificação";
    addNotif(jsonLong(js, "id", 0), app, title, body, false);
  } else if (t == "notify-") {
    long id = jsonLong(js, "id", 0);
    for (int i = 0; i < notifCount; i++)
      if (notifs[i].id == id) {
        for (int j = i; j < notifCount - 1; j++) notifs[j] = notifs[j + 1];
        notifCount--; if (notifIdx >= notifCount) notifIdx = max(0, notifCount - 1);
        needRedraw = true; break;
      }
  } else if (t == "call") {
    String cmd = jsonStr(js, "cmd");
    if (cmd == "incoming") {
      String who = jsonStr(js, "name"); String num = jsonStr(js, "number");
      addNotif(-1, "Ligação", who.length() ? who : num, who.length() ? num : String(""), true);
      callActive = true; callSince = millis();
    } else {
      callActive = false;                                  // atendeu, recusou ou terminou
    }
  } else if (t == "weather") {
    float k, hi, lo, code;
    if (jsonNum(js, nullptr, "temp", k)) {
      wx.temp = k > 150 ? k - 273.15f : k;                  // Gadgetbridge manda em Kelvin
      wx.tmax = jsonNum(js, nullptr, "hi", hi) ? (hi > 150 ? hi - 273.15f : hi) : wx.temp;
      wx.tmin = jsonNum(js, nullptr, "lo", lo) ? (lo > 150 ? lo - 273.15f : lo) : wx.temp;
      wx.code = jsonNum(js, nullptr, "code", code) ? owmToWmo((int)code) : 3;
      time_t now = time(nullptr); struct tm lt; localtime_r(&now, &lt);
      wx.isDay = lt.tm_hour >= 6 && lt.tm_hour < 18;
      wx.ok = true; wx.at = now; phoneWxAt = now;
      String loc = cleanText(jsonStr(js, "loc"));
      if (loc.length() && !cfg.locManual && loc != cfg.city) { cfg.city = loc; saveSettings(); }
      needRedraw = true;
    }
  } else if (t == "musicinfo") {
    musicTrack = cleanText(jsonStr(js, "track"));
    musicArtist = cleanText(jsonStr(js, "artist"));
    needRedraw = true;
  } else if (t == "musicstate") {
    musicPlaying = jsonStr(js, "state") == "play";
    needRedraw = true;
  } else if (t == "http") {
    handlePhoneHttp(js);
  } else if (t == "gps") {
    handlePhoneGps(js);
  } else if (t == "find") {
    screenWake(); toast("Estou aqui!", 4000); needRedraw = true;
  }
}

void blePoll() {
  static bool wasConnected = false;
  static uint32_t lastStatus = 0;
  String *line;
  while (bleLines && xQueueReceive(bleLines, &line, 0) == pdTRUE) {
    handleGbLine(*line);
    delete line;
  }
  if (bleConnected != wasConnected) {
    wasConnected = bleConnected;
    needRedraw = true;
    if (bleConnected) {
      lastStatus = millis() - 590000; toast("Celular conectado");
      phoneWxReqAt = 0; gpsReqAt = 0; phoneWxErrShown = false; bleConnAt = millis();
    }
  }
  // clima pela internet do celular: a cada 30 min, e logo depois de conectar se estiver velho
  if (bleConnected && cfg.weatherOn && !cfg.airplane && (cfg.lat != 0 || cfg.lon != 0) &&
      millis() - bleConnAt > 5000) {                       // espera o celular acertar a hora
    time_t nowT = time(nullptr);
    bool stale = !wx.ok || nowT - wx.at >= PHONE_WX_EVERY_S;
    if (nowT > 1700000000 && stale && !gpsReqAt && (!phoneWxReqAt || millis() - phoneWxReqAt > PHONE_WX_RETRY_MS))
      startPhoneWeather();
  }
  // o GPS do celular não respondeu: desliga e busca o clima da última cidade conhecida
  if (gpsReqAt && millis() - gpsReqAt > PHONE_GPS_WAIT_MS) {
    Serial.println("[local] o celular nao mandou a posicao; usando a ultima cidade");
    if (bleConnected) { phoneGpsOff(); requestPhoneWeather(); } else gpsReqAt = 0;
  }
  if (bleConnected && millis() - lastStatus > 600000) {     // a cada 10 min manda a bateria
    lastStatus = millis();
    bleSendStatus();
  }
}

// modo economia: processador a 80 MHz (Wi-Fi e Bluetooth funcionam) e tela 1x por segundo
void applyEco() {
#if SONO_REAL
  return;                                // a frequência fica com o gerenciamento de energia (40–80 MHz)
#endif
  setCpuFrequencyMhz(cfg.eco ? 80 : 240);
  Serial.printf("[energia] economia %s (CPU %u MHz)\n", cfg.eco ? "ligada" : "desligada", (unsigned)getCpuFrequencyMhz());
}

// ---------------------------------------------------------------------
//  "Desligar": o relógio dorme (deep sleep) e acorda a cada 0,5 s só para ver
//  se o botão do meio está apertado. Segurando por 5 s, ele liga de novo.
// ---------------------------------------------------------------------
RTC_DATA_ATTR bool poweredOff = false;
#define POWER_POLL_US   500000ULL      // olha o botão a cada 0,5 s
#define POWER_HOLD_MS   5000           // tempo segurando para ligar

void deepSleepAgain() {
  esp_sleep_enable_timer_wakeup(POWER_POLL_US);
  esp_deep_sleep_start();
}

void powerOff() {
  Serial.println("[energia] desligando...");
  // guarda os passos do dia
  prefs.begin("relogio", false);
  prefs.putUInt("steps", stepsToday);
  prefs.putShort("stpd", stepsDay);
  prefs.end();
  bleSetEnabled(false);
  wifiOff();
  imuEnable(false);
  ledsOff();
  setBacklight(0);
  tft.writecommand(0x28);              // tela desligada
  tft.writecommand(0x10);              // controlador dormindo
  Wire.beginTransmission(0x15); Wire.write(0xE5); Wire.write(0x03); Wire.endTransmission();  // touch dormindo
  delay(50);
  poweredOff = true;
  Serial.flush();
  deepSleepAgain();
}

// chamada no começo do setup(): se estava "desligado", só liga com o botão do meio
void powerCheckAtBoot() {
  if (!poweredOff) return;
  if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER) { poweredOff = false; return; }  // reset/USB: liga
#if HAS_TCA6408
  Wire.begin(PIN_TP_SDA, PIN_TP_SCL);
  auto midPressed = []() -> bool {
    for (uint8_t a : {0x20, 0x21}) {
      Wire.beginTransmission(a); Wire.write(0x00);
      if (Wire.endTransmission(false) != 0) continue;
      if (Wire.requestFrom(a, (uint8_t)1) == 1) return !(Wire.read() & 0x10);   // bit4 = botão do meio
    }
    return false;
  };
  if (!midPressed()) deepSleepAgain();
  uint32_t t0 = millis();
  while (midPressed()) {
    if (millis() - t0 >= POWER_HOLD_MS) { poweredOff = false; return; }   // segurou 5 s: liga!
    delay(20);
  }
  deepSleepAgain();                    // soltou antes: continua desligado
#else
  poweredOff = false;
#endif
}

// ---------------------------------------------------------------------
//  LEDs RGB (2x WS2812), alarme e som
// ---------------------------------------------------------------------
#ifndef PIN_LED
#define PIN_LED -1
#define LED_COUNT 0
#endif
#ifndef PIN_SPK
#define PIN_SPK -1
#endif
Adafruit_NeoPixel leds(LED_COUNT > 0 ? LED_COUNT : 1, PIN_LED >= 0 ? PIN_LED : 0, NEO_GRB + NEO_KHZ800);

uint32_t appColor(const String &app) {
  String a = app; a.toLowerCase();
  if (a.indexOf("whats") >= 0)                         return leds.Color(0, 200, 40);
  if (a.indexOf("gmail") >= 0 || a.indexOf("mail") >= 0 || a.indexOf("outlook") >= 0) return leds.Color(220, 30, 20);
  if (a.indexOf("instagram") >= 0)                     return leds.Color(200, 0, 160);
  if (a.indexOf("telegram") >= 0)                      return leds.Color(0, 140, 255);
  if (a.indexOf("mensage") >= 0 || a.indexOf("sms") >= 0 || a.indexOf("messag") >= 0) return leds.Color(0, 90, 255);
  if (a.indexOf("agenda") >= 0 || a.indexOf("calendar") >= 0) return leds.Color(255, 180, 0);
  if (a.indexOf("discord") >= 0 || a.indexOf("teams") >= 0)   return leds.Color(110, 80, 255);
  return leds.Color(200, 200, 200);
}

uint32_t scaleColor(uint32_t c, float k) {
  uint8_t r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
  return leds.Color(r * k, g * k, b * k);
}

void ledsBegin() {
  if (PIN_LED < 0) return;
  leds.begin();
  leds.setBrightness(40);          // ~15%: suficiente e não ofusca
  leds.clear(); leds.show();
}

void ledsOff() {
  if (PIN_LED < 0) return;
  leds.clear(); leds.show();
}

// prioridade: alarme > ligação > notificação não vista > carregando > bateria fraca
void ledsUpdate() {
  static uint32_t last = 0, lastShown = 0xFFFFFFFF;
  if (PIN_LED < 0 || millis() - last < 40) return;
  last = millis();
  uint32_t c = 0, t = millis();
  if (callActive && t - callSince > 60000) callActive = false;      // segurança: para após 1 min
  // LEDs só indicam a carga (pedido do Felipe): vermelho carregando, verde carregado, apagados fora do cabo
  (void)t;
  if (!cfg.ledsOn) c = 0;
  else if (PIN_BAT >= 0 && (batteryFull() || (!tcaCharging && onUsb))) c = leds.Color(0, 160, 30);  // cheia: verde
  else if (PIN_BAT >= 0 && tcaCharging) c = leds.Color(200, 20, 0);                          // carregando: vermelho
  if (c == lastShown) return;
  lastShown = c;
  for (int i = 0; i < LED_COUNT; i++) leds.setPixelColor(i, c);
  leds.show();
}

// ---- alarme ----
void alarmCheck() {
  static int lastMin = -1;
  if (!timeValid()) return;
  time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
  int curMin = t.tm_hour * 60 + t.tm_min;
  if (alarmRinging && millis() - ringSince > 120000) {           // toca no máximo 2 min
    alarmRinging = false; snoozeUntil = now + 300;               // e volta em 5 min
    if (screen == S_RING) goTo(S_WATCH);
  }
  if (curMin == lastMin) return;
  lastMin = curMin;
  bool due = false;
  if (cfg.alarmOn && t.tm_hour == cfg.alarmH && t.tm_min == cfg.alarmM &&
      !(cfg.alarmWeekdays && (t.tm_wday == 0 || t.tm_wday == 6))) due = true;
  if (snoozeUntil && now >= snoozeUntil) { due = true; snoozeUntil = 0; }
  if (due && !alarmRinging) {
    alarmRinging = true; ringSince = millis();
    screenWake();
    goTo(S_RING);
    Serial.println("[alarme] tocando");
  }
}

void loop() {
  static uint32_t lastFrame = 0;
  static bool sw1Prev = false;
  uint32_t now = millis();

  blePoll();
  pmUpdate();
  alarmCheck();
  ledsUpdate();
  stepUpdate();
  stepsHousekeeping();

  // toque
  int gx = 0, gy = 0;
  Gesture g = pollTouch(gx, gy);
  if (g != G_NONE && notifLed && millis() - notifLedSince > 1500) notifLed = false;   // viu: apaga o LED
  if (g != G_NONE || tp.down) {
    if (!screenOn || dimmed) swallowTouch = true;     // o toque que acorda não vira comando
    screenWake();
    if (!swallowTouch) onGesture(g, gx, gy);
  }
  // libera o toque depois de acordar (nunca fica preso, mesmo se o touch não mandar "soltou")
  if (swallowTouch && ((!tp.down && g == G_NONE && now - wakeTime > 400) || now - wakeTime > 900)) swallowTouch = false;

  // botão (BOOT no S3 / SW1 no ESP32): volta ao mostrador
  bool sw1 = PIN_BUTTON >= 0 && digitalRead(PIN_BUTTON) == LOW;
  if (sw1 && !sw1Prev) {
    if (screenOn && screen != S_WATCH && screen != S_PORTAL) goTo(S_WATCH);
    screenWake();
  }
  sw1Prev = sw1;

  // botões laterais via TCA6408 (cima / meio / baixo)
  static uint32_t lastTca = 0;
  if (tcaAddr && now - lastTca >= 40) {
    lastTca = now;
    uint8_t v = tcaRead();
    uint8_t pressed = (uint8_t)(~v & tcaIn);   // bits que acabaram de ir para LOW
    if (v != tcaIn) Serial.printf("[tca] entradas = 0x%02X\n", v);
    bool chg = !(v & 0x40);
    if (chg != tcaCharging) { tcaCharging = chg; updateBattery(true); needRedraw = true; }
    tcaIn = v;
    if ((pressed & 0x38) && alarmRinging) {             // qualquer botão para o alarme
      alarmRinging = false; screenWake(); goTo(S_WATCH); pressed = 0;
    }
    if (pressed & 0x38) {
      notifLed = false;
      bool wasOn = screenOn && !dimmed;
      screenWake();
      if (wasOn) {
        if (pressed & 0x08) {                       // cima: volta ao mostrador
          if (screen != S_WATCH && screen != S_PORTAL) goTo(S_WATCH);
        } else if (pressed & 0x20) {                // baixo: abre o menu
          if (screen == S_WATCH) goTo(S_MENU);
          else if (screen != S_PORTAL) goTo(S_WATCH);
        } else if (pressed & 0x10) {                // meio: apaga a tela
          screenSleep();
        }
      }
    }
  }


  handlePortal();
  handleSyncResult();
  updateBattery();

  // sincronização periódica (dinâmica: atualiza local e fuso se você mudar de cidade)
  if (cfg.netCount && !portalActive && (int32_t)(now - nextSyncAt) >= 0) {
    nextSyncAt = now + (uint32_t)cfg.syncMinutes * 60000UL;
    time_t t = time(nullptr);
    bool phoneFresh = bleConnected && phoneTimeAt && t - phoneTimeAt < PHONE_FRESH_S &&
                      (!cfg.weatherOn || (phoneWxAt && t - phoneWxAt < PHONE_FRESH_S)) && !cfg.locPending;
    if (!phoneFresh) requestSync();          // o celular já mantém hora e clima em dia
  }

  // escurece a tela por inatividade (a tela continua ligada: só a luz de fundo baixa)
  bool keepBright = portalActive || screen == S_TIME || screen == S_ALARM || alarmRinging || callActive;
  // (usa millis() agora: "now" foi lido antes do toque e daria conta negativa -> escurecia na hora)
  if (screenOn && !dimmed && cfg.dimAfter && !keepBright &&
      (int32_t)(millis() - lastActivity) > (int32_t)cfg.dimAfter * 1000)
    screenDim();

  // apaga a tela por inatividade
  bool keepOn = portalActive || cfg.screenTimeout == 0 || screen == S_TIME || screen == S_ALARM || alarmRinging || callActive;
  if (screenOn && !keepOn && (int32_t)(millis() - lastActivity) > (int32_t)cfg.screenTimeout * 1000) screenSleep();

  if (screenOn) {
    bool due;
    if (cfg.eco) {                                          // economia: redesenha quando muda o segundo
      static time_t lastSec = 0;
      time_t sec = time(nullptr);
      due = sec != lastSec || now - lastFrame >= 1000;
      if (due) lastSec = sec;
    } else {
      uint32_t period = screen == S_WATCH ? 100 : 500;     // 10 fps no mostrador (anel suave)
      due = now - lastFrame >= period;
    }
    if (needRedraw || due) {
      render();
      lastFrame = now;
      needRedraw = false;
      if (wakePending) { setBacklight(cfg.brightness); wakePending = false; }
    }
    delay(cfg.eco ? 15 : 5);
  } else {
    if (canCpuSleep()) cpuSleepSlice();
    else { lightSleepIfIdle(); delay(10); }
  }
  sleepReport();
}
