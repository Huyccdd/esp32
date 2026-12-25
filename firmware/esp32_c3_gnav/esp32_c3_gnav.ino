/*
 * =====================================================================
 *  ESP32-C3 G-Nav BLE + Mochi (30 bieu cam)
 *  Phan cung: ESP32-C3 Super Mini + LCD 1.54" ST7789 (240x240, SPI)
 * =====================================================================
 *  Tinh nang:
 *   - Ket noi Bluetooth BLE chuan Nordic UART (khong can Wi-Fi / Hotspot)
 *   - HUD dan duong chia doi kieu G-Navigation (mui ten, khoang cach,
 *     ten duong, thanh tien do, Mini-Map Toi/Sang, bien toc do, camera)
 *   - Man hinh cho Mochi day du 30 bieu cam, 9 che do mau mat, tu doi
 *     cam xuc moi 8 giay va phan ung Vui/Buon khi noi/ngat BLE
 *   - Luu cau hinh vao Flash (Preferences, namespace "gnavble")
 *
 *  So do chan noi:
 *   - SCL (SCLK) : GPIO 4
 *   - SDA (MOSI) : GPIO 6
 *   - CS         : GPIO 7   (doi thanh -1 neu man 7 chan khong co CS)
 *   - DC         : GPIO 3
 *   - RES (RST)  : GPIO 10
 *   - Nut BOOT   : GPIO 9
 *
 *  Thu vien Arduino IDE can cai:
 *   - Adafruit GFX Library
 *   - Adafruit ST7789 and ST7735 Library
 *
 *  Cau hinh nap Arduino IDE:
 *   - Board    : ESP32C3 Dev Module
 *   - Partition: Default 4MB with spiffs (1.2MB APP) - nap vua khong tran
 *   - USB CDC On Boot: Enabled (neu muon xem Serial Monitor)
 *
 *  Lenh BLE Nordic UART (ket thuc bang '\n'):
 *   - N|<dir 0..7>|<dist>|<road_ascii>|<spd>|<lim>|<eta>|<dur>|<cam 0/1>
 *       Cap nhat HUD chi duong
 *   - S        : Dung dan duong, quay ve man hinh cho Mochi
 *   - T|1 / T|0: Doi nen Mini-Map Toi (1) / Sang (0)
 *   - M|<0..29>: Chon bieu cam Mochi (tat tu doi)
 *   - M|A      : Bat tu dong doi bieu cam Mochi
 *   - C|<0..8> : Doi mau mat Mochi (0 = tu dong theo cam xuc)
 *
 *  Nut BOOT (GPIO 9):
 *   - Bam 1 lan : Xoay man hinh (luu Flash)
 *   - Bam 2 lan : Doi nen Mini-Map Toi / Sang (luu Flash)
 *   - Bam 3 lan : Bieu cam Mochi ke tiep (tat tu doi)
 *   - Bam 4 lan : Bat / Tat tu dong doi bieu cam Mochi
 *   - Bam 5+ lan: Mau mat Mochi ke tiep (0..8)
 *   - Nhan giu 0.7s: Bat / Tat che do Demo HUD (6 buoc mau)
 * =====================================================================
 */

#include <SPI.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

// --- CAU HINH CHAN NOI (ESP32-C3 SUPER MINI <-> ST7789 1.54") ---
#define TFT_SCLK 4
#define TFT_MOSI 6
#define TFT_CS   7   // Doi thanh -1 neu man loai 7 chan khong co CS
#define TFT_DC   3
#define TFT_RST  10
#define BTN_MAIN 9   // Nut BOOT: 1x Xoay | 2x Toi/Sang | 3x Mochi+ | 4x Auto | 5x Mau | Giu 0.7s Demo

// --- UUID NORDIC UART BLE (KHOP VOI APP FLUTTER & WEB BLE) ---
#define BLE_NAME     "ESP32_LCD"
#define SERVICE_UUID "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
#define CHAR_RX_UUID "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
#define CHAR_TX_UUID "6e400003-b5a3-f393-e0a9-e50e24dcca9e"

Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, TFT_CS, TFT_DC, TFT_RST);
Preferences prefs;

// Bo dem mat Mochi
const int EW = 96, EH = 104, EX_L = 16, EX_R = 128, EY = 58;
GFXcanvas16* eyeBuf = nullptr;

// Bang mau RGB565
#define C_BG      0x0000
#define C_HDR     0x10A2
#define C_PANEL   0x18E3
#define C_DARK    0x18E3
#define C_BORDER  0x29C9
#define C_SEL     0x2BDF
#define C_ROUTE_H 0x5E5F
#define C_TEXT    0xDEFB
#define C_WHITE   0xFFFF
#define C_CYAN    0x07FF
#define C_DCYAN   0x04D5
#define C_BLUE    0x3C9F
#define C_DBLUE   0x03DF
#define C_RED     0xF800
#define C_PINK    0xF8B2
#define C_HOTPINK 0xF813
#define C_YEL     0xFFE0
#define C_GOLD    0xFEA0
#define C_ORG     0xFD20
#define C_GRN     0x07E0
#define C_PURP    0xB81F
#define C_GRAY    0x8410

#define M_DK_BG   0x18E5
#define M_DK_BLK  0x2147
#define M_DK_RD2  0x3A0B
#define M_DK_RD1  0x4A8E
#define M_LT_BG   0xEF5D
#define M_LT_BLK  0xDEFB
#define M_LT_RD2  0xCE79
#define M_LT_RD1  0xFFFF

// --- BIEN TRANG THAI BLE AN TOAN LUONG ---
portMUX_TYPE bleMux = portMUX_INITIALIZER_UNLOCKED;
char bleAccum[192];
size_t bleAccumLen = 0;
char bleReadyLine[192];
volatile bool bleLinePending = false;
volatile bool bleConnected = false;
volatile bool bleNeedAdv = false;
unsigned long bleDisconnMs = 0;
bool prevBleState = false;

// --- DU LIEU HUD CHIA DOI ---
struct NavData {
  bool active;
  bool isDemo;
  uint8_t dir;
  String dist;
  String road;
  String spd;
  uint16_t lim;
  String eta;
  String dur;
  bool cam;
};

NavData navCur  = {false, false, 0, "", "", "0", 60, "", "", false};
NavData navPrev = {false, false, 255, "", "", "", 65535, "", "", false};
bool navForceFull = true;
bool mapDarkTheme = true;
bool prevMapDark  = true;
uint8_t rotIdx    = 0;

// Mochi & Demo
const uint8_t MOCHI_COUNT = 30;
uint8_t mochiExpr = 0;
uint8_t lastRenderedExpr = 255;
uint8_t mochiColorIdx = 0; // 0 = tu dong theo cam xuc
bool mochiAuto = true;
unsigned long lastSwitchMs = 0;
const unsigned long MOCHI_AUTO_MS = 8000;
uint16_t mochiFrame = 0;
unsigned long lastMochiMs = 0;
bool mochiNeedClear = true;
bool demoMode = false;
uint8_t demoIdx = 0;
unsigned long lastDemoMs = 0;

// Nut bam BOOT
bool btnArmed = false, btnLastRaw = false, btnStable = false, btnLongDone = false;
unsigned long btnDebounceMs = 0, btnPressStartMs = 0, btnLastReleaseMs = 0;
uint8_t btnClicks = 0;

// ==================== CALLBACK BLE ====================
class MyServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) override {
    bleConnected = true;
    bleNeedAdv = false;
  }
  void onDisconnect(BLEServer* pServer) override {
    bleConnected = false;
    bleNeedAdv = true;
    bleDisconnMs = millis();
  }
};

class MyRxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* pChar) override {
    // Tuong thich ca ESP32 Arduino Core 2.x va 3.x
    String val = String(pChar->getValue().c_str());
    if (val.length() == 0) return;

    taskENTER_CRITICAL(&bleMux);
    for (size_t i = 0; i < val.length(); i++) {
      char c = val[i];
      if (c == '\r') continue;
      if (c == '\n') {
        bleAccum[bleAccumLen] = '\0';
        if (bleAccumLen > 0) {
          memcpy(bleReadyLine, bleAccum, bleAccumLen + 1);
          bleLinePending = true;
        }
        bleAccumLen = 0;
      } else if (bleAccumLen < sizeof(bleAccum) - 1) {
        bleAccum[bleAccumLen++] = c;
      }
    }
    taskEXIT_CRITICAL(&bleMux);
  }
};

// ==================== TIEN ICH ====================
void loadCfg() {
  if (prefs.begin("gnavble", true)) {
    rotIdx = prefs.getUChar("rot", 0) % 4;
    mapDarkTheme = prefs.getBool("dark", true);
    mochiExpr = prefs.getUChar("mexpr", 0) % MOCHI_COUNT;
    mochiColorIdx = prefs.getUChar("mcol", 0) % 9;
    mochiAuto = prefs.getBool("mauto", true);
    prefs.end();
  }
}

void saveCfg() {
  if (prefs.begin("gnavble", false)) {
    prefs.putUChar("rot", rotIdx);
    prefs.putBool("dark", mapDarkTheme);
    prefs.putUChar("mexpr", mochiExpr);
    prefs.putUChar("mcol", mochiColorIdx);
    prefs.putBool("mauto", mochiAuto);
    prefs.end();
  }
}

const char* navActionLabel(uint8_t d) {
  static const char* L[] = {"DI THANG", "CHECH TR", "CHECH PH", "RE TRAI", "RE PHAI", "QUAY DAU", "VONG XOY", "DEN NOI"};
  return L[d % 8];
}

int parseDistMeters(const String& raw) {
  String s = raw; s.toLowerCase(); s.replace(',', '.');
  String num = ""; bool dot = false;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c >= '0' && c <= '9') num += c;
    else if (c == '.' && !dot && num.length() > 0) { num += c; dot = true; }
    else if (num.length() > 0) break;
  }
  if (num.length() == 0) return -1;
  float v = num.toFloat();
  return (s.indexOf("km") >= 0) ? (int)(v * 1000.0f) : (int)v;
}

int parseSpeedNum(const String& raw) {
  String num = "";
  for (size_t i = 0; i < raw.length(); i++) {
    char c = raw[i];
    if (c >= '0' && c <= '9') num += c;
    else if (num.length() > 0) break;
  }
  return num.length() ? num.toInt() : 0;
}

String getField(const String& line, int idx) {
  int start = 0, cur = 0;
  for (int i = 0; i <= (int)line.length(); i++) {
    if (i == (int)line.length() || line[i] == '|') {
      if (cur == idx) return line.substring(start, i);
      cur++; start = i + 1;
    }
  }
  return "";
}

void drawThickLine(Adafruit_GFX& g, int x0, int y0, int x1, int y1, int t, uint16_t col) {
  int h = t / 2;
  for (int i = -h; i <= h; i++) {
    g.drawLine(x0 + i, y0, x1 + i, y1, col);
    g.drawLine(x0, y0 + i, x1, y1 + i, col);
  }
}

void drawCenteredWrapped(int boxX, int boxW, int y, int sz, int maxChars, int maxLines, int lineH, const String& text, uint16_t col) {
  tft.setTextSize(sz); tft.setTextColor(col);
  int cw = 6 * sz;
  String rem = text; rem.trim();
  for (int ln = 0; ln < maxLines && rem.length() > 0; ln++) {
    String cur;
    if ((int)rem.length() <= maxChars) { cur = rem; rem = ""; }
    else {
      int sp = rem.lastIndexOf(' ', maxChars);
      if (sp <= 0) sp = maxChars;
      cur = rem.substring(0, sp);
      rem = rem.substring(sp); rem.trim();
    }
    int tx = boxX + (boxW - (int)cur.length() * cw) / 2;
    if (tx < boxX + 2) tx = boxX + 2;
    tft.setCursor(tx, y + ln * lineH); tft.print(cur);
  }
}

// ==================== VE HUD CHIA DOI MAN HINH ====================
void drawBandArrow(int cx, int cy, uint8_t d, uint16_t col) {
  switch (d % 8) {
    case 0:
      tft.fillRoundRect(cx - 4, cy - 4, 8, 28, 3, col);
      tft.fillTriangle(cx, cy - 22, cx - 15, cy - 2, cx + 15, cy - 2, col);
      break;
    case 1:
      tft.fillRoundRect(cx + 4, cy + 4, 8, 20, 3, col);
      drawThickLine(tft, cx + 8, cy + 5, cx - 10, cy - 12, 7, col);
      tft.fillTriangle(cx - 20, cy - 20, cx - 2, cy - 16, cx - 16, cy - 2, col);
      break;
    case 2:
      tft.fillRoundRect(cx - 12, cy + 4, 8, 20, 3, col);
      drawThickLine(tft, cx - 8, cy + 5, cx + 10, cy - 12, 7, col);
      tft.fillTriangle(cx + 20, cy - 20, cx + 2, cy - 16, cx + 16, cy - 2, col);
      break;
    case 3:
      tft.fillRoundRect(cx + 4, cy - 4, 8, 28, 3, col);
      tft.fillRoundRect(cx - 10, cy - 10, 22, 8, 3, col);
      tft.fillTriangle(cx - 24, cy - 6, cx - 8, cy - 19, cx - 8, cy + 7, col);
      break;
    case 4:
      tft.fillRoundRect(cx - 12, cy - 4, 8, 28, 3, col);
      tft.fillRoundRect(cx - 12, cy - 10, 22, 8, 3, col);
      tft.fillTriangle(cx + 24, cy - 6, cx + 8, cy - 19, cx + 8, cy + 7, col);
      break;
    case 5:
      tft.fillCircle(cx, cy - 6, 15, col);
      tft.fillCircle(cx, cy - 6, 8, C_BG);
      tft.fillRect(cx - 18, cy - 6, 36, 30, C_BG);
      tft.fillRoundRect(cx + 8, cy - 6, 7, 28, 2, col);
      tft.fillRoundRect(cx - 15, cy - 6, 7, 16, 2, col);
      tft.fillTriangle(cx - 12, cy + 20, cx - 23, cy + 5, cx - 1, cy + 5, col);
      break;
    case 6:
      tft.fillCircle(cx, cy - 2, 14, col);
      tft.fillCircle(cx, cy - 2, 7, C_BG);
      tft.fillRoundRect(cx - 3, cy + 10, 6, 14, 2, col);
      tft.fillRoundRect(cx - 3, cy - 19, 6, 8, 2, col);
      tft.fillTriangle(cx, cy - 25, cx - 9, cy - 15, cx + 9, cy - 15, col);
      break;
    case 7:
      tft.fillCircle(cx, cy - 8, 13, C_RED);
      tft.fillTriangle(cx - 12, cy - 3, cx + 12, cy - 3, cx, cy + 20, C_RED);
      tft.fillCircle(cx, cy - 8, 5, C_WHITE);
      break;
  }
}

void drawRightMiniMap() {
  const int mx = 116, mw = 124, rx = 162, ry = 94;
  uint8_t d = navCur.dir % 8;
  uint16_t bgCol  = mapDarkTheme ? M_DK_BG  : M_LT_BG;
  uint16_t blkCol = mapDarkTheme ? M_DK_BLK : M_LT_BLK;
  uint16_t rd2Col = mapDarkTheme ? M_DK_RD2 : M_LT_RD2;
  uint16_t rd1Col = mapDarkTheme ? M_DK_RD1 : M_LT_RD1;

  tft.fillRect(mx, 0, mw, 240, bgCol);
  tft.fillRoundRect(mx + 6,  28, 30, 48, 4, blkCol);
  tft.fillRoundRect(mx + 6, 114, 30, 56, 4, blkCol);
  tft.fillRoundRect(mx + 6, 184, 30, 46, 4, blkCol);
  tft.fillRoundRect(mx + 64, 28, 52, 48, 4, blkCol);
  tft.fillRoundRect(mx + 64,114, 52, 54, 4, blkCol);
  tft.fillRoundRect(mx + 64,182, 52, 48, 4, blkCol);

  tft.fillRect(mx, 172, mw, 10, rd2Col);
  tft.fillRect(mx + 96, 0, 10, 240, rd2Col);
  tft.fillRect(rx - 13, 0, 26, 240, rd2Col);
  tft.fillRect(rx - 11, 0, 22, 240, rd1Col);

  if (d >= 1 && d <= 5) {
    tft.fillRect(mx, ry - 12, mw, 24, rd2Col);
    tft.fillRect(mx, ry - 10, mw, 20, rd1Col);
  } else if (d == 6) {
    tft.fillRect(mx, ry - 10, mw, 20, rd1Col);
    tft.fillCircle(rx, ry, 26, rd2Col);
    tft.fillCircle(rx, ry, 24, rd1Col);
    tft.fillCircle(rx, ry, 12, bgCol);
  }

  switch (d) {
    case 0:
      tft.fillRect(rx - 5, 28, 10, 184, C_SEL);
      tft.fillRect(rx - 2, 34, 4, 174, C_ROUTE_H);
      tft.fillTriangle(rx, 18, rx - 10, 32, rx + 10, 32, C_SEL);
      break;
    case 1:
      tft.fillRect(rx - 5, ry, 10, 212 - ry, C_SEL);
      drawThickLine(tft, rx, ry, mx + 14, 44, 9, C_SEL);
      drawThickLine(tft, rx, ry, mx + 16, 46, 3, C_ROUTE_H);
      tft.fillTriangle(mx + 8, 36, mx + 24, 42, mx + 12, 54, C_SEL);
      break;
    case 2:
      tft.fillRect(rx - 5, ry, 10, 212 - ry, C_SEL);
      drawThickLine(tft, rx, ry, mx + mw - 14, 44, 9, C_SEL);
      drawThickLine(tft, rx, ry, mx + mw - 16, 46, 3, C_ROUTE_H);
      tft.fillTriangle(mx + mw - 8, 36, mx + mw - 24, 42, mx + mw - 12, 54, C_SEL);
      break;
    case 3:
      tft.fillRect(rx - 5, ry - 5, 10, 217 - ry, C_SEL);
      tft.fillRect(mx + 14, ry - 5, rx - (mx + 14) + 5, 10, C_SEL);
      tft.fillRect(rx - 2, ry - 2, 4, 210 - ry, C_ROUTE_H);
      tft.fillRect(mx + 18, ry - 2, rx - (mx + 18), 4, C_ROUTE_H);
      tft.fillTriangle(mx + 4, ry, mx + 18, ry - 10, mx + 18, ry + 10, C_SEL);
      break;
    case 4:
      tft.fillRect(rx - 5, ry - 5, 10, 217 - ry, C_SEL);
      tft.fillRect(rx - 5, ry - 5, (mx + mw - 14) - (rx - 5), 10, C_SEL);
      tft.fillRect(rx - 2, ry - 2, 4, 210 - ry, C_ROUTE_H);
      tft.fillRect(rx, ry - 2, (mx + mw - 18) - rx, 4, C_ROUTE_H);
      tft.fillTriangle(mx + mw - 4, ry, mx + mw - 18, ry - 10, mx + mw - 18, ry + 10, C_SEL);
      break;
    case 5:
      tft.fillCircle(rx, ry, 13, C_SEL);
      tft.fillCircle(rx, ry, 5, rd1Col);
      tft.fillRect(rx - 13, ry, 26, 14, rd1Col);
      tft.fillRect(rx + 1, ry, 8, 212 - ry, C_SEL);
      tft.fillRect(rx - 10, ry, 8, 42, C_SEL);
      tft.fillTriangle(rx - 6, ry + 52, rx - 15, ry + 38, rx + 3, ry + 38, C_SEL);
      break;
    case 6:
      tft.fillRect(rx - 5, ry + 16, 10, 196 - ry, C_SEL);
      tft.drawCircle(rx, ry, 18, C_SEL); tft.drawCircle(rx, ry, 17, C_SEL); tft.drawCircle(rx, ry, 19, C_SEL);
      tft.fillRect(rx - 5, 30, 10, ry - 46, C_SEL);
      tft.fillTriangle(rx, 20, rx - 9, 32, rx + 9, 32, C_SEL);
      break;
    case 7:
      tft.fillRect(rx - 5, ry + 4, 10, 208 - ry, C_SEL);
      tft.fillCircle(rx, ry - 8, 12, C_RED);
      tft.fillTriangle(rx - 11, ry - 3, rx + 11, ry - 3, rx, ry + 14, C_RED);
      tft.fillCircle(rx, ry - 8, 5, C_WHITE);
      break;
  }

  // Con tro xe
  tft.fillCircle(rx, 210, 12, C_WHITE);
  tft.drawCircle(rx, 210, 12, C_BORDER);
  tft.fillTriangle(rx, 201, rx - 7, 216, rx + 7, 216, C_SEL);
  tft.fillTriangle(rx, 212, rx - 5, 216, rx + 5, 216, C_WHITE);

  // Pill ETA tren cung
  String pill = navCur.eta.length() ? navCur.eta : (navCur.isDemo ? "DEMO" : "LIVE");
  if (pill.length() > 8) pill = pill.substring(0, 8);
  int pw = max(46, (int)pill.length() * 6 + 14);
  int px = mx + (mw - pw) / 2;
  tft.fillRoundRect(px, 5, pw, 16, 7, C_BG);
  tft.drawRoundRect(px, 5, pw, 16, 7, C_BORDER);
  tft.setTextSize(1); tft.setTextColor(C_WHITE);
  tft.setCursor(px + (pw - (int)pill.length() * 6) / 2, 9); tft.print(pill);

  // Canh bao camera
  if (navCur.cam) {
    int camX = mx + 19, camY = 48;
    tft.fillCircle(camX, camY, 14, C_ORG);
    tft.fillCircle(camX, camY, 10, C_BG);
    tft.fillRoundRect(camX - 6, camY - 4, 12, 8, 2, C_WHITE);
    tft.fillCircle(camX, camY, 2, C_ORG);
  }

  // Bien gioi han toc do
  int spdNum = parseSpeedNum(navCur.spd);
  bool overSpd = (navCur.lim > 0 && spdNum > (int)navCur.lim);
  if (navCur.lim > 0) {
    int sx = 216, sy = 140;
    tft.fillCircle(sx, sy, 19, C_RED);
    tft.fillCircle(sx, sy, 15, C_WHITE);
    String limStr = String(navCur.lim);
    tft.setTextSize(2); tft.setTextColor(C_BG);
    tft.setCursor(sx - (int)limStr.length() * 6, sy - 7); tft.print(limStr);
  }

  // Dong ho toc do hien tai
  int bx = 216, by = 188;
  tft.fillCircle(bx, by, 19, C_WHITE);
  tft.fillCircle(bx, by, 17, overSpd ? C_RED : C_SEL);
  String spdStr = String(spdNum);
  if (spdStr.length() <= 2) {
    tft.setTextSize(2); tft.setTextColor(C_WHITE);
    tft.setCursor(bx - (int)spdStr.length() * 6, by - 9); tft.print(spdStr);
    tft.setTextSize(1); tft.setCursor(bx - 11, by + 7); tft.print("km/h");
  } else {
    tft.setTextSize(1); tft.setTextColor(C_WHITE);
    tft.setCursor(bx - (int)spdStr.length() * 3, by - 4); tft.print(spdStr);
  }
}

void drawNavHud() {
  bool full = navForceFull || (mapDarkTheme != prevMapDark);
  if (full) {
    tft.fillRect(0, 0, 114, 240, C_BG);
    tft.fillRect(114, 0, 2, 240, C_BORDER);
  }
  if (full || navCur.dir != navPrev.dir) {
    tft.fillRect(0, 4, 114, 62, C_BG);
    drawBandArrow(57, 36, navCur.dir, C_WHITE);
  }
  if (full || navCur.dist != navPrev.dist) {
    tft.fillRect(0, 68, 114, 32, C_BG);
    String dist = navCur.dist.length() ? navCur.dist : "---";
    int sz = (dist.length() <= 5) ? 3 : 2;
    if (sz == 2 && dist.length() > 9) dist = dist.substring(0, 9);
    int dx = (114 - (int)dist.length() * 6 * sz) / 2;
    tft.setTextSize(sz); tft.setTextColor(C_YEL);
    tft.setCursor(dx < 2 ? 2 : dx, sz == 3 ? 72 : 76); tft.print(dist);

    tft.fillRect(6, 174, 102, 9, C_BG);
    tft.drawRoundRect(6, 175, 102, 7, 3, C_BORDER);
    int m = parseDistMeters(dist);
    if (m >= 0) {
      int pct = map(1000 - constrain(m, 0, 1000), 0, 1000, 12, 100);
      uint16_t bc = (m <= 100) ? C_RED : ((m <= 350) ? C_YEL : C_GRN);
      tft.fillRoundRect(8, 177, (98 * pct) / 100, 3, 1, bc);
    }
  }
  if (full || navCur.road != navPrev.road) {
    tft.fillRect(0, 102, 114, 68, C_BG);
    String r = navCur.road.length() ? navCur.road : String(navActionLabel(navCur.dir));
    if (r.length() <= 16) drawCenteredWrapped(2, 110, 110, 2, 9, 3, 18, r, C_WHITE);
    else                  drawCenteredWrapped(2, 110, 106, 1, 17, 4, 14, r, C_TEXT);
  }
  if (full || navCur.dur != navPrev.dur || navCur.isDemo != navPrev.isDemo) {
    tft.fillRect(0, 188, 114, 52, C_BG);
    tft.drawFastHLine(8, 188, 98, C_DARK);
    String d1 = navCur.dur.length() ? navCur.dur : String(navActionLabel(navCur.dir));
    if (d1.length() > 17) d1 = d1.substring(0, 17);
    int ix = (114 - (int)d1.length() * 6) / 2;
    tft.setTextSize(1); tft.setTextColor(C_TEXT); tft.setCursor(ix < 2 ? 2 : ix, 196); tft.print(d1);
    tft.fillCircle(24, 220, 3, navCur.isDemo ? C_YEL : C_GRN);
    tft.setTextColor(C_GRAY); tft.setCursor(32, 217);
    tft.print(navCur.isDemo ? "DEMO HUD" : "BLE LIVE");
  }
  if (full || navCur.dir != navPrev.dir || navCur.spd != navPrev.spd ||
      navCur.eta != navPrev.eta || navCur.lim != navPrev.lim || navCur.cam != navPrev.cam) {
    drawRightMiniMap();
  }
  navForceFull = false; prevMapDark = mapDarkTheme; navPrev = navCur;
}

// ==================== ENGINE MOCHI (30 BIEU CAM) ====================
void drawHeart(Adafruit_GFX& g, int x, int y, int r, uint16_t col) {
  g.fillCircle(x - r / 2, y - r / 3, r / 2 + 1, col);
  g.fillCircle(x + r / 2, y - r / 3, r / 2 + 1, col);
  g.fillTriangle(x - r - 1, y - r / 6, x + r + 1, y - r / 6, x, y + r + r / 3, col);
}

void drawStar(Adafruit_GFX& g, int x, int y, int r, uint16_t col) {
  int w = r / 3;
  g.fillTriangle(x, y - r, x - w, y, x + w, y, col);
  g.fillTriangle(x, y + r, x - w, y, x + w, y, col);
  g.fillTriangle(x - r, y, x, y - w, x, y + w, col);
  g.fillTriangle(x + r, y, x, y - w, x, y + w, col);
}

void drawBolt(Adafruit_GFX& g, int x, int y, int s, uint16_t col) {
  g.fillTriangle(x + s / 3, y - s, x - s / 2, y + s / 5, x + s / 6, y + s / 5, col);
  g.fillTriangle(x - s / 3, y + s, x + s / 2, y - s / 5, x - s / 6, y - s / 5, col);
}

void drawArchUp(GFXcanvas16& g, int cx, int cy, int r, int t, uint16_t col) {
  g.fillCircle(cx, cy + 12, r, col);
  g.fillCircle(cx, cy + 12 + t, r - 4, C_BG);
  g.fillRect(0, cy + 14, EW, EH - (cy + 14), C_BG);
}

void drawArchDown(GFXcanvas16& g, int cx, int cy, int r, int t, uint16_t col) {
  g.fillCircle(cx, cy - 12, r, col);
  g.fillCircle(cx, cy - 12 - t, r - 4, C_BG);
  g.fillRect(0, 0, EW, cy - 14, C_BG);
}

uint16_t mochiBaseColor(uint8_t e) {
  switch (mochiColorIdx) {
    case 1: return C_CYAN;
    case 2: return C_WHITE;
    case 3: return C_PINK;
    case 4: return C_YEL;
    case 5: return C_RED;
    case 6: return C_GRN;
    case 7: return C_PURP;
    case 8: return C_ORG;
    default: break;
  }
  switch (e) {
    case 1: case 2: case 14: case 28: return C_YEL;
    case 3: case 4: case 21:          return C_HOTPINK;
    case 5: case 6: case 23:          return C_RED;
    case 7: case 8: case 26:          return C_BLUE;
    case 10:                          return C_DCYAN;
    case 12: case 29:                 return C_WHITE;
    case 15:                          return C_ORG;
    case 16: case 18: case 19:        return C_GRN;
    case 20:                          return C_GOLD;
    case 22:                          return C_GRAY;
    case 25:                          return C_PURP;
    default:                          return C_CYAN;
  }
}

void drawOneEye(int side, uint8_t e, uint16_t col, uint16_t f, int gx, int gy, int bh) {
  GFXcanvas16& g = *eyeBuf;
  g.fillScreen(C_BG);
  int cx = 48 + gx;
  int cy = 52 + gy;
  int h = 76;
  int r = 20;
  int s = (side == 0) ? -1 : 1;
  int bounce = (f % 4 < 2) ? -3 : 3;
  int sh = (f % 2 == 0) ? -2 : 2;
  int bH = (76 * (100 - bh)) / 100;
  if (bH < 8) bH = 8;

  switch (e) {
    case 0: { // Binh thuong
      int cr = min(20, bH / 2);
      g.fillRoundRect(cx - 32, cy - bH / 2, 64, bH, cr, col);
      break;
    }
    case 1: // Vui ve ^ ^
      drawArchUp(g, cx, cy + bounce, 32, 13, col);
      break;
    case 2: // Cuoi tit > <
      if (side == 0) {
        drawThickLine(g, cx - 22, cy - 22 + bounce, cx + 18, cy + bounce, 10, col);
        drawThickLine(g, cx - 22, cy + 22 + bounce, cx + 18, cy + bounce, 10, col);
      } else {
        drawThickLine(g, cx + 22, cy - 22 + bounce, cx - 18, cy + bounce, 10, col);
        drawThickLine(g, cx + 22, cy + 22 + bounce, cx - 18, cy + bounce, 10, col);
      }
      break;
    case 3: // Yeu thuong
      drawHeart(g, cx, cy - 2, (f % 4 < 2) ? 23 : 19, col);
      break;
    case 4: // Hon gio
      if (side == 0) {
        drawThickLine(g, cx - 22, cy - 20, cx + 18, cy, 10, col);
        drawThickLine(g, cx - 22, cy + 20, cx + 18, cy, 10, col);
      } else {
        drawHeart(g, cx, cy - 2, (f % 4 < 2) ? 24 : 20, col);
      }
      break;
    case 5: // Tuc gian
      g.fillRoundRect(cx - 32, cy - 30, 64, 62, 16, col);
      if (side == 0) g.fillTriangle(cx + 34, cy - 32, cx - 24, cy - 32, cx + 34, cy + 12, C_BG);
      else           g.fillTriangle(cx - 34, cy - 32, cx + 24, cy - 32, cx - 34, cy + 12, C_BG);
      break;
    case 6: // Cuong no
      g.fillRoundRect(cx - 34 + sh, cy - 24, 68, 52, 12, col);
      if (side == 0) g.fillTriangle(cx + 36 + sh, cy - 28, cx - 28 + sh, cy - 28, cx + 36 + sh, cy + 16, C_BG);
      else           g.fillTriangle(cx - 36 + sh, cy - 28, cx + 28 + sh, cy - 28, cx - 36 + sh, cy + 16, C_BG);
      break;
    case 7: // Buon ba
      g.fillRoundRect(cx - 32, cy - 26, 64, 64, 18, col);
      if (side == 0) g.fillTriangle(cx - 34, cy - 28, cx + 24, cy - 28, cx - 34, cy + 14, C_BG);
      else           g.fillTriangle(cx + 34, cy - 28, cx - 24, cy - 28, cx + 34, cy + 14, C_BG);
      break;
    case 8: // Khoc rong
      if (side == 0) {
        drawThickLine(g, cx + 20, cy - 18, cx - 18, cy, 9, col);
        drawThickLine(g, cx + 20, cy + 18, cx - 18, cy, 9, col);
      } else {
        drawThickLine(g, cx - 20, cy - 18, cx + 18, cy, 9, col);
        drawThickLine(g, cx - 20, cy + 18, cx + 18, cy, 9, col);
      }
      break;
    case 9: { // Buon ngu
      int hh = 26 + ((f % 12 < 6) ? (f % 6) * 2 : (12 - (f % 12)) * 2);
      g.fillRoundRect(cx - 32, cy + 18 - hh, 64, hh, 12, col);
      g.fillRect(cx - 34, cy - 38, 68, 46 - hh / 2, C_BG);
      break;
    }
    case 10: // Ngu say
      drawArchDown(g, cx, cy + 8 + ((f % 8 < 4) ? 0 : 3), 30, 11, col);
      break;
    case 11: // Nhay mat
      if (side == 0) {
        drawThickLine(g, cx - 22, cy - 18, cx + 18, cy, 10, col);
        drawThickLine(g, cx - 22, cy + 18, cx + 18, cy, 10, col);
      } else {
        int cr = min(20, bH / 2);
        g.fillRoundRect(cx - 32, cy - bH / 2, 64, bH, cr, col);
        if (bh < 40) g.fillCircle(cx + 10, cy - 14, 7, C_WHITE);
      }
      break;
    case 12: // Ngac nhien
      g.fillRoundRect(cx - 36, cy - 42, 72, 84, 26, col);
      g.fillCircle(cx + sh / 2, cy, 14, C_BG);
      break;
    case 13: // So hai
      g.fillRoundRect(cx - 26 + sh, cy - 30, 52, 60, 18, col);
      g.fillCircle(cx + sh, cy + 2, 8, C_BG);
      break;
    case 14: // Nghi ngo
      g.fillRoundRect(cx - 34, cy - 10, 68, 22, 8, col);
      break;
    case 15: // Boi roi
      if (side == 0) {
        g.fillRoundRect(cx - 34, cy - 36, 68, 72, 22, col);
        g.fillCircle(cx, cy, 11, C_BG);
      } else {
        g.fillRoundRect(cx - 26, cy - 12, 52, 24, 9, col);
      }
      break;
    case 16: // Chong mat
      if (f % 4 < 2) {
        drawThickLine(g, cx - 24, cy - 24, cx + 24, cy + 24, 10, col);
        drawThickLine(g, cx + 24, cy - 24, cx - 24, cy + 24, 10, col);
      } else {
        drawThickLine(g, cx - 28, cy, cx + 28, cy, 10, col);
        drawThickLine(g, cx, cy - 28, cx, cy + 28, 10, col);
      }
      break;
    case 17: { // Ngau (kinh ram)
      g.fillRoundRect(cx - 38, cy - 22, 76, 46, 12, col);
      g.fillRoundRect(cx - 33, cy - 17, 66, 36, 8, C_DARK);
      int sx = (f % 8) * 7 - 24;
      if (sx > -24 && sx < 18) {
        drawThickLine(g, cx + sx, cy + 12, cx + sx + 14, cy - 12, 4, C_WHITE);
      }
      break;
    }
    case 18: { // Nhac / Vibe
      int mh = 22 + ((f * 19 + side * 23) % 48);
      g.fillRoundRect(cx - 32, cy + 36 - mh, 64, mh, 14, col);
      break;
    }
    case 19: // Me tien $
      g.setTextSize(6);
      g.setTextColor((f % 4 < 2) ? col : C_YEL);
      g.setCursor(cx - 15, cy - 21);
      g.print('$');
      break;
    case 20: // Long lanh
      drawStar(g, cx, cy, (f % 4 < 2) ? 32 : 24, col);
      g.fillCircle(cx - 22, cy - 22, (f % 4 < 2) ? 4 : 2, C_WHITE);
      g.fillCircle(cx + 22, cy + 22, (f % 4 < 2) ? 2 : 4, C_WHITE);
      break;
    case 21: // Ngai ngung
      g.fillRoundRect(cx - 28 - 4, cy - 14 + 10, 56, 44, 16, col);
      g.fillCircle(cx - 14, cy + 6, 5, C_WHITE);
      break;
    case 22: // Met moi -_-
      g.fillRoundRect(cx - 34, cy - 7, 68, 14, 6, col);
      break;
    case 23: // Race / Turbo
      if (side == 0) {
        g.fillTriangle(cx - 36, cy - 22, cx + 34, cy + 4, cx - 22, cy + 20, col);
        g.fillTriangle(cx + 34, cy + 4, cx + 30, cy + 24, cx - 22, cy + 20, col);
      } else {
        g.fillTriangle(cx + 36, cy - 22, cx - 34, cy + 4, cx + 22, cy + 20, col);
        g.fillTriangle(cx - 34, cy + 4, cx - 30, cy + 24, cx + 22, cy + 20, col);
      }
      break;
    case 24: // Suy nghi
      if (side == 0) g.fillRoundRect(cx - 24, cy - 36, 56, 56, 18, col);
      else           g.fillRoundRect(cx - 24, cy - 26, 56, 36, 14, col);
      break;
    case 25: // Tinh nghich
      g.fillRoundRect(cx - 32, cy - 14, 64, 42, 16, col);
      if (side == 0) g.fillTriangle(cx + 34, cy - 16, cx - 24, cy - 16, cx + 34, cy + 8, C_BG);
      else           g.fillTriangle(cx - 34, cy - 16, cx + 24, cy - 16, cx - 34, cy + 8, C_BG);
      break;
    case 26: // Lanh / Run
      g.fillRoundRect(cx - 28 + sh * 2, cy - 28, 56, 56, 18, col);
      g.fillCircle(cx + sh * 2 - 8, cy - 10, 6, C_WHITE);
      break;
    case 27: { // Loading / Quet
      g.drawRoundRect(cx - 34, cy - 20, 68, 40, 10, col);
      g.drawRoundRect(cx - 33, cy - 19, 66, 38, 9, col);
      int pos = (f % 10) * 6;
      g.fillRoundRect(cx - 29 + pos, cy - 15, 10, 30, 3, col);
      break;
    }
    case 28: // Sac pin / Set
      drawBolt(g, cx, cy, (f % 4 < 2) ? 30 : 25, col);
      break;
    case 29: // Thien than
      g.fillRoundRect(cx - 32, cy - bH / 2, 64, bH, min(20, bH / 2), col);
      if (bh < 40) {
        g.fillCircle(cx - 10 * s, cy - 14, 9, C_CYAN);
        g.fillCircle(cx + 12 * s, cy + 12, 5, C_GOLD);
      }
      break;
    default:
      (void)h; (void)r;
      break;
  }
  tft.drawRGBBitmap((side == 0) ? EX_L : EX_R, EY, eyeBuf->getBuffer(), EW, EH);
}

bool hasTopExtra(uint8_t e) {
  return (e == 3 || e == 4 || e == 5 || e == 6 || e == 10 || e == 12 || e == 13 ||
          e == 15 || e == 16 || e == 22 || e == 24 || e == 25 || e == 26 || e == 29);
}

bool hasBotExtra(uint8_t e) {
  return (e == 1 || e == 2 || e == 3 || e == 4 || e == 5 || e == 6 || e == 7 ||
          e == 8 || e == 9 || e == 11 || e == 12 || e == 13 || e == 17 || e == 18 ||
          e == 21 || e == 23 || e == 25 || e == 26 || e == 27 || e == 28);
}

void drawExtras(uint8_t e, uint16_t col, uint16_t f) {
  if (hasTopExtra(e)) tft.fillRect(0, 0, 240, 56, C_BG);
  if (hasBotExtra(e)) tft.fillRect(0, 164, 240, 58, C_BG);

  switch (e) {
    case 1: // Vui ve blush + mieng cuoi
      tft.fillRoundRect(18, 170, 34, 14, 7, C_PINK);
      tft.fillRoundRect(188, 170, 34, 14, 7, C_PINK);
      tft.fillCircle(120, 174, 18, col);
      tft.fillCircle(120, 169, 15, C_BG);
      tft.fillRect(98, 164, 44, 12, C_BG);
      break;
    case 2: // Cuoi tit
      tft.fillRoundRect(18, 170, 34, 14, 7, C_PINK);
      tft.fillRoundRect(188, 170, 34, 14, 7, C_PINK);
      tft.fillCircle(120, 180, 19, C_PINK);
      tft.fillRect(98, 164, 44, 16, C_BG);
      break;
    case 3: { // Yeu thuong tim bay
      int hy = 40 - (f % 6) * 4;
      drawHeart(tft, 48, hy, 8, C_PINK);
      drawHeart(tft, 192, 42 - ((f + 3) % 6) * 4, 8, C_HOTPINK);
      drawHeart(tft, 120, 28 - ((f + 1) % 5) * 4, 6, C_RED);
      tft.fillRoundRect(20, 172, 30, 12, 6, C_PINK);
      tft.fillRoundRect(190, 172, 30, 12, 6, C_PINK);
      break;
    }
    case 4: // Hon gio
      drawHeart(tft, 184, 34 - (f % 5) * 4, 9, C_PINK);
      tft.setTextSize(3); tft.setTextColor(C_PINK);
      tft.setCursor(112, 178); tft.print('3');
      break;
    case 5: { // Tuc gian
      int sz = (f % 4 < 2) ? 10 : 13;
      drawThickLine(tft, 198 - sz, 28 - sz / 2, 198, 28, 3, C_RED);
      drawThickLine(tft, 198 + sz, 28 - sz / 2, 198, 28, 3, C_RED);
      drawThickLine(tft, 198 - sz, 28 + sz / 2, 198, 28, 3, C_RED);
      drawThickLine(tft, 198 + sz, 28 + sz / 2, 198, 28, 3, C_RED);
      tft.fillCircle(120, 200, 18, C_RED);
      tft.fillCircle(120, 205, 16, C_BG);
      tft.fillRect(98, 202, 44, 20, C_BG);
      break;
    }
    case 6: { // Cuong no
      int sz = (f % 2 == 0) ? 12 : 9;
      for (int p = 0; p < 2; p++) {
        int vx = (p == 0) ? 42 : 198;
        drawThickLine(tft, vx - sz, 28 - sz / 2, vx, 28, 3, C_RED);
        drawThickLine(tft, vx + sz, 28 - sz / 2, vx, 28, 3, C_RED);
        drawThickLine(tft, vx - sz, 28 + sz / 2, vx, 28, 3, C_RED);
        drawThickLine(tft, vx + sz, 28 + sz / 2, vx, 28, 3, C_RED);
      }
      tft.fillRect(86, 180, 68, 16, C_WHITE);
      for (int i = 0; i < 4; i++) tft.drawLine(100 + i * 14, 180, 100 + i * 14, 196, C_BG);
      break;
    }
    case 7: { // Buon ba
      int ty = 168 + (f % 7) * 6;
      tft.fillCircle(42, ty, 5, C_CYAN);
      tft.fillCircle(198, 168 + ((f + 3) % 7) * 6, 5, C_CYAN);
      tft.fillCircle(120, 202, 16, col);
      tft.fillCircle(120, 207, 15, C_BG);
      tft.fillRect(100, 202, 40, 20, C_BG);
      break;
    }
    case 8: { // Khoc rong
      tft.fillRect(46, 164, 18, 52, C_CYAN);
      tft.fillRect(176, 164, 18, 52, C_CYAN);
      int wy = 168 + (f % 4) * 12;
      tft.fillRect(46, wy, 18, 8, C_WHITE);
      tft.fillRect(176, wy, 18, 8, C_WHITE);
      break;
    }
    case 9: { // Buon ngu
      int yr = 6 + (f % 6);
      tft.fillCircle(120, 188, yr, C_PINK);
      break;
    }
    case 10: { // Ngu say Z z
      int zy = 38 - (f % 6) * 4;
      tft.setTextColor(col);
      tft.setTextSize(2); tft.setCursor(150, zy + 4); tft.print('z');
      tft.setTextSize(3); tft.setCursor(176, zy - 10); tft.print('Z');
      break;
    }
    case 11: // Nhay mat
      tft.fillRoundRect(20, 172, 30, 12, 6, C_PINK);
      tft.fillRoundRect(190, 172, 30, 12, 6, C_PINK);
      drawThickLine(tft, 108, 188, 134, 180, 4, col);
      break;
    case 12: // Ngac nhien !
      tft.fillRect(115, 6, 10, 30, C_YEL);
      tft.fillCircle(120, 46, 5, C_YEL);
      tft.drawCircle(120, 188, 11, C_WHITE);
      tft.drawCircle(120, 188, 10, C_WHITE);
      break;
    case 13: { // So hai
      int sy = 14 + (f % 6) * 5;
      tft.fillCircle(206, sy, 6, C_CYAN);
      tft.fillTriangle(200, sy - 2, 212, sy - 2, 206, sy - 14, C_CYAN);
      for (int i = 0; i < 6; i++) {
        drawThickLine(tft, 86 + i * 12, (i % 2 == 0) ? 184 : 194, 98 + i * 12, (i % 2 == 0) ? 194 : 184, 3, col);
      }
      break;
    }
    case 15: // Boi roi ?
      tft.setTextSize(5); tft.setTextColor(col);
      tft.setCursor(108, (f % 4 < 2) ? 8 : 13); tft.print('?');
      break;
    case 16: // Chong mat
      for (int i = 0; i < 4; i++) {
        int a = (f + i * 2) % 8;
        int dx = 120 + (int)(cos(a * 0.785) * 34);
        int dy = 28 + (int)(sin(a * 0.785) * 12);
        tft.fillCircle(dx, dy, 4, (i % 2 == 0) ? C_YEL : C_GRN);
      }
      break;
    case 17: // Kinh ram
      tft.fillRect(110, 92, 20, 10, col);
      drawThickLine(tft, 106, 188, 138, 180, 4, C_WHITE);
      break;
    case 18: { // Nhac equalizer
      uint16_t bc[8] = {C_CYAN, C_GRN, C_YEL, C_ORG, C_PINK, C_PURP, C_GRN, C_CYAN};
      for (int i = 0; i < 8; i++) {
        int h = 10 + ((f * 13 + i * 17) % 38);
        tft.fillRect(26 + i * 24, 216 - h, 16, h, bc[i]);
      }
      break;
    }
    case 21: // Ngai ngung
      for (int i = 0; i < 3; i++) {
        drawThickLine(tft, 24 + i * 10, 186, 30 + i * 10, 172, 3, C_PINK);
        drawThickLine(tft, 186 + i * 10, 186, 192 + i * 10, 172, 3, C_PINK);
      }
      break;
    case 22: { // Met moi giot mo hoi
      int sy = 14 + (f % 6) * 5;
      tft.fillCircle(206, sy, 7, C_CYAN);
      tft.fillTriangle(199, sy - 2, 213, sy - 2, 206, sy - 16, C_CYAN);
      break;
    }
    case 23: { // Race >>>
      int off = (f % 4) * 14;
      for (int i = 0; i < 3; i++) {
        int cx = 56 + i * 48 + off;
        if (cx > 206) cx -= 144;
        drawThickLine(tft, cx - 10, 176, cx + 8, 192, 5, (i == 0) ? C_YEL : C_RED);
        drawThickLine(tft, cx - 10, 208, cx + 8, 192, 5, (i == 0) ? C_YEL : C_RED);
      }
      break;
    }
    case 24: { // Suy nghi . . .
      int stp = f % 4;
      if (stp >= 1) tft.fillCircle(154, 38, 5, col);
      if (stp >= 2) tft.fillCircle(178, 28, 7, col);
      if (stp >= 3) tft.fillCircle(206, 16, 9, col);
      break;
    }
    case 25: // Tinh nghich
      tft.fillTriangle(40, 52, 60, 16, 76, 52, C_RED);
      tft.fillTriangle(164, 52, 180, 16, 200, 52, C_RED);
      drawThickLine(tft, 100, 188, 128, 188, 4, col);
      drawThickLine(tft, 128, 188, 144, 176, 4, col);
      break;
    case 26: { // Lanh tuyet roi + rang lap cap
      for (int i = 0; i < 5; i++) {
        int sx = 28 + i * 46;
        int sy = 6 + ((f * 5 + i * 11) % 42);
        tft.fillCircle(sx, sy, 3, C_WHITE);
      }
      int sh = (f % 2 == 0) ? -2 : 2;
      tft.fillRect(82 + sh, 178, 76, 18, C_WHITE);
      for (int i = 1; i < 5; i++) tft.drawLine(82 + sh + i * 15, 178, 82 + sh + i * 15, 196, C_BG);
      tft.drawLine(82 + sh, 187, 158 + sh, 187, C_BG);
      break;
    }
    case 27: { // Loading bar
      tft.drawRoundRect(30, 182, 180, 18, 6, col);
      int bw = 8 + ((f % 15) * 164) / 14;
      tft.fillRoundRect(34, 186, bw, 10, 4, col);
      break;
    }
    case 28: { // Battery charging
      tft.drawRoundRect(74, 176, 84, 30, 5, C_WHITE);
      tft.fillRect(158, 184, 8, 14, C_WHITE);
      int bars = (f % 5);
      for (int b = 0; b < bars; b++) {
        tft.fillRect(80 + b * 19, 182, 14, 18, (bars <= 1) ? C_RED : ((bars == 2) ? C_YEL : C_GRN));
      }
      break;
    }
    case 29: { // Angel halo
      int hy = (f % 4 < 2) ? 18 : 22;
      tft.drawRoundRect(82, hy, 76, 18, 9, C_GOLD);
      tft.drawRoundRect(83, hy + 1, 74, 16, 8, C_GOLD);
      tft.drawRoundRect(84, hy + 2, 72, 14, 7, C_YEL);
      break;
    }
    default:
      break;
  }
}

// ==================== MAN HINH CHO MOCHI ====================
void drawMochiFooter() {
  tft.fillRect(0, 220, 240, 20, C_BG);
  bool c = bleConnected;
  prevBleState = c;
  String txt = c ? "BLE: DA KET NOI (San sang)" : "BLE: Cho App -> ESP32_LCD";
  int x = (240 - (int)txt.length() * 6) / 2;
  tft.setTextSize(1);
  tft.setTextColor(c ? C_GRN : C_YEL);
  tft.setCursor(x < 2 ? 2 : x, 225);
  tft.print(txt);
}

void renderMochi() {
  if (!eyeBuf || !eyeBuf->getBuffer()) return;
  if (mochiNeedClear || lastRenderedExpr != mochiExpr) {
    mochiNeedClear = false;
    lastRenderedExpr = mochiExpr;
    tft.fillScreen(C_BG);
    drawMochiFooter();
  }
  uint16_t col = mochiBaseColor(mochiExpr);
  int gx = 0, gy = 0, bh = 0;
  // Nhip nhay mat & dao mat tu nhien
  int m = mochiFrame % 36;
  if (mochiExpr == 0 || mochiExpr == 11 || mochiExpr == 29) {
    if (m == 18 || m == 22) bh = 55;
    else if (m == 19 || m == 21) bh = 95;
    else if (m == 20) bh = 100;
    if (mochiExpr == 0) {
      if (m > 26 && m <= 30) gx = 7;
      else if (m > 30 && m <= 34) gx = -7;
    }
  } else if (mochiExpr == 14) {
    gx = (mochiFrame % 16 < 8) ? -9 : 9;
  }
  drawOneEye(0, mochiExpr, col, mochiFrame, gx, gy, bh);
  drawOneEye(1, mochiExpr, col, mochiFrame, gx, gy, bh);
  drawExtras(mochiExpr, col, mochiFrame);
  mochiFrame++;
}

// ==================== XU LY GOI TIN BLE & DEMO ====================
void parseBleCommand(const String& line) {
  if (line.length() == 0) return;
  if (line[0] == 'S') {
    demoMode = false; navCur.active = false; mochiNeedClear = true;
    return;
  }
  if (line[0] == 'T' && line.length() >= 3) {
    mapDarkTheme = (line[2] != '0');
    saveCfg();
    navForceFull = true;
    return;
  }
  if (line[0] == 'M' && line.length() >= 3 && line[1] == '|') {
    if (line[2] == 'A' || line[2] == 'a') {
      mochiAuto = true;
      lastSwitchMs = millis();
      saveCfg();
    } else {
      int v = line.substring(2).toInt();
      if (v < 0) v = 0;
      mochiExpr = (uint8_t)(v % MOCHI_COUNT);
      mochiAuto = false;
      lastSwitchMs = millis();
      saveCfg();
    }
    return;
  }
  if (line[0] == 'C' && line.length() >= 3 && line[1] == '|') {
    int v = line.substring(2).toInt();
    if (v < 0) v = 0;
    mochiColorIdx = (uint8_t)(v % 9);
    lastRenderedExpr = 255;
    saveCfg();
    return;
  }
  if (line[0] == 'N' && line[1] == '|') {
    bool wasActive = navCur.active;
    demoMode = false;
    navCur.active = true;
    navCur.isDemo = false;
    navCur.dir    = (uint8_t)getField(line, 1).toInt() % 8;
    navCur.dist   = getField(line, 2);
    navCur.road   = getField(line, 3);
    navCur.spd    = getField(line, 4);
    navCur.lim    = (uint16_t)getField(line, 5).toInt();
    navCur.eta    = getField(line, 6);
    navCur.dur    = getField(line, 7);
    navCur.cam    = (getField(line, 8) == "1");
    if (!wasActive) navForceFull = true;
    drawNavHud();
  }
}

void applyDemo(uint8_t i) {
  const uint8_t d[6]   = {5, 4, 0, 3, 6, 7};
  const char* dist[6]  = {"450 m", "100 m", "320 m", "150 m", "80 m", "0 m"};
  const char* road[6]  = {"Pho Tan Mai", "Nguyen Thiep", "Nguyen Hue", "Re trai Le Loi", "Vong xoay loi 2", "Da den noi!"};
  const char* spd[6]   = {"0", "38", "48", "56", "28", "0"};
  const uint16_t lm[6] = {60, 60, 50, 50, 40, 40};
  const char* eta[6]   = {"18:48", "02:12", "02:13", "02:14", "02:15", "02:16"};
  const char* dur[6]   = {"10 phut", "4 phut", "3 phut", "2 phut", "1 phut", "Den noi"};
  const bool cam[6]    = {true, false, false, true, false, false};
  i %= 6;
  navCur = {true, true, d[i], dist[i], road[i], spd[i], lm[i], eta[i], dur[i], cam[i]};
  drawNavHud();
}

void handleButton() {
  unsigned long now = millis();
  if (now < 500) return;
  bool raw = (digitalRead(BTN_MAIN) == LOW);
  if (!btnArmed) { if (!raw) btnArmed = true; return; }
  if (raw != btnLastRaw) { btnLastRaw = raw; btnDebounceMs = now; }
  if ((now - btnDebounceMs) >= 25 && raw != btnStable) {
    btnStable = raw;
    if (btnStable) { btnPressStartMs = now; btnLongDone = false; }
    else if (!btnLongDone) { btnClicks++; btnLastReleaseMs = now; }
  }
  if (btnStable && !btnLongDone && (now - btnPressStartMs >= 700)) {
    btnLongDone = true; btnClicks = 0;
    demoMode = !demoMode; demoIdx = 0; lastDemoMs = now;
    if (demoMode) { navForceFull = true; applyDemo(0); }
    else { navCur.active = false; mochiNeedClear = true; }
  }
  if (!btnStable && btnClicks > 0 && (now - btnLastReleaseMs >= 350)) {
    uint8_t c = btnClicks; btnClicks = 0;
    if (c == 1) {
      rotIdx = (rotIdx + 1) % 4; tft.setRotation(rotIdx); saveCfg();
      if (navCur.active) { navForceFull = true; drawNavHud(); }
      else mochiNeedClear = true;
    } else if (c == 2) {
      mapDarkTheme = !mapDarkTheme; saveCfg();
      if (navCur.active) { navForceFull = true; drawNavHud(); }
    } else if (c == 3) {
      mochiExpr = (mochiExpr + 1) % MOCHI_COUNT;
      mochiAuto = false;
      lastSwitchMs = now;
      saveCfg();
    } else if (c == 4) {
      mochiAuto = !mochiAuto;
      lastSwitchMs = now;
      saveCfg();
    } else {
      mochiColorIdx = (mochiColorIdx + 1) % 9;
      lastRenderedExpr = 255;
      saveCfg();
    }
  }
}

// ==================== SETUP & LOOP ====================
void setup() {
  Serial.begin(115200);
  pinMode(BTN_MAIN, INPUT_PULLUP);
  loadCfg();
  randomSeed(esp_random());
  lastSwitchMs = millis();

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 240);
  tft.setSPISpeed(40000000);
  tft.setRotation(rotIdx);
  tft.fillScreen(C_BG);

  eyeBuf = new GFXcanvas16(EW, EH);

  BLEDevice::init(BLE_NAME);
  BLEServer* pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());

  BLEService* pService = pServer->createService(SERVICE_UUID);
  BLECharacteristic* pTx = pService->createCharacteristic(CHAR_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  pTx->addDescriptor(new BLE2902());

  BLECharacteristic* pRx = pService->createCharacteristic(
    CHAR_RX_UUID,
    BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
  );
  pRx->setCallbacks(new MyRxCallbacks());
  pService->start();

  BLEAdvertising* pAdv = BLEDevice::getAdvertising();
  pAdv->addServiceUUID(SERVICE_UUID);
  pAdv->setScanResponse(true);
  pAdv->setMinPreferred(0x06);
  BLEDevice::startAdvertising();
}

void loop() {
  handleButton();

  if (bleNeedAdv && (millis() - bleDisconnMs >= 400)) {
    bleNeedAdv = false;
    BLEDevice::startAdvertising();
    if (navCur.active && !demoMode) { navCur.active = false; mochiNeedClear = true; }
  }

  if (bleLinePending) {
    char localBuf[192];
    taskENTER_CRITICAL(&bleMux);
    memcpy(localBuf, bleReadyLine, sizeof(localBuf));
    bleLinePending = false;
    taskEXIT_CRITICAL(&bleMux);
    parseBleCommand(String(localBuf));
  }

  if (demoMode && (millis() - lastDemoMs >= 3000)) {
    lastDemoMs = millis();
    demoIdx = (demoIdx + 1) % 6;
    applyDemo(demoIdx);
  }

  if (!navCur.active) {
    if (bleConnected != prevBleState) {
      drawMochiFooter();
      if (mochiAuto) {
        mochiExpr = bleConnected ? 1 : 7;
        lastSwitchMs = millis();
      }
    }
    if (mochiAuto && (millis() - lastSwitchMs >= MOCHI_AUTO_MS)) {
      uint8_t next = (uint8_t)random(MOCHI_COUNT);
      if (next == mochiExpr) next = (next + 1) % MOCHI_COUNT;
      mochiExpr = next;
      lastSwitchMs = millis();
    }
    if (millis() - lastMochiMs >= 110) {
      lastMochiMs = millis();
      renderMochi();
    }
  }
}
