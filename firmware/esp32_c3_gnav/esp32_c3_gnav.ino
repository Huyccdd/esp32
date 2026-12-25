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
#define BTN_MAIN 9   // Nut BOOT: 1x Xoay man hinh | 2x Doi nen Toi/Sang | Giu 0.7s Demo HUD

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
#define C_RED     0xF800
#define C_YEL     0xFFE0
#define C_ORG     0xFD20
#define C_GRN     0x07E0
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
    prefs.end();
  }
}

void saveCfg() {
  if (prefs.begin("gnavble", false)) {
    prefs.putUChar("rot", rotIdx);
    prefs.putBool("dark", mapDarkTheme);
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
  if (mochiNeedClear) {
    mochiNeedClear = false;
    tft.fillScreen(C_BG);
    drawMochiFooter();
  }
  int m = mochiFrame % 36, gx = 0, bh = 0;
  if (m == 18 || m == 22) bh = 55;
  else if (m == 19 || m == 21) bh = 95;
  else if (m == 20) bh = 100;
  if (m > 26 && m <= 30) gx = 7;
  else if (m > 30 && m <= 34) gx = -7;

  int bH = max(8, (76 * (100 - bh)) / 100);
  uint16_t col = bleConnected ? C_CYAN : C_WHITE;
  for (int side = 0; side < 2; side++) {
    eyeBuf->fillScreen(C_BG);
    eyeBuf->fillRoundRect(48 + gx - 32, 52 - bH / 2, 64, bH, min(20, bH / 2), col);
    tft.drawRGBBitmap(side == 0 ? EX_L : EX_R, EY, eyeBuf->getBuffer(), EW, EH);
  }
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
    } else {
      mapDarkTheme = !mapDarkTheme; saveCfg();
      if (navCur.active) { navForceFull = true; drawNavHud(); }
    }
  }
}

// ==================== SETUP & LOOP ====================
void setup() {
  Serial.begin(115200);
  pinMode(BTN_MAIN, INPUT_PULLUP);
  loadCfg();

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
    if (bleConnected != prevBleState) drawMochiFooter();
    if (millis() - lastMochiMs >= 110) {
      lastMochiMs = millis();
      renderMochi();
    }
  }
}
