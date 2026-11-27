// M5Stack Core2 Snow Scene - microSD 背景選択版
//  microSD のルートにある .jpg / .jpeg / .png を背景に選べます(任意サイズ可)。
//  SD が無い/未選択のときは include/bg_image.h の内蔵画像を使用。
//  選んだ画像は記憶され、次回起動時も自動で読み込みます。
//  - BtnA 長押し : 背景画像の選択画面
//      選択画面: BtnA=上 / BtnC=下 / BtnB=決定 / BtnB長押し=戻る / 画面タップでも選択可
//  - 振る(加速度センサ)/ 画面タップ : 雪が舞い上がる
//  - 本体を傾ける/回転する        : 雪が常に重力方向(下側)へ落ちる
//  - BtnA(短く押す) : 画面の明るさ切り替え
//  - BtnB : そっと雪を降らせる
//  - BtnC : 雪の量を切り替え (100 / 180 / 260)
//  - 右上にバッテリー残量(充電中は稲妻表示)
#include <M5Unified.h>
#include <math.h>
#include <SD.h>
#include <SPI.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <vector>
#include "bg_image.h"

namespace {

constexpr int   W = 320, H = 240;
constexpr int   GROUND_Y = 228;                // 雪が積もる高さ(画像に合わせて調整)
constexpr int   NUM_MAX = 260;
constexpr int   COL_W = 4;                     // 積雪の列幅(px)
constexpr int   COLS = W / COL_W;
constexpr int   MAX_STACK = 9;
constexpr float DT = 0.033f;                   // 約30fps
constexpr int   SNOW_R_SMALL = 2;                // 雪の半径(px): 小さい粒
constexpr int   SNOW_R_LARGE = 3;                // 雪の半径(px): 大きい粒
// 加速度センサ値 → 画面座標(x右, y下)の重力方向への符号
// 左側を下にして雪が右へ動く / 上下が逆になる場合はここを反転
constexpr float GRAV_SIGN_X = -1.0f;
constexpr float GRAV_SIGN_Y = 1.0f;

struct Flake {
  float x, y, vx, vy, ph, timer;
  uint8_t size;
  bool rest;
  bool pile;   // 地面の積雪列に加算されているか
};

Flake    flakes[NUM_MAX];
uint8_t  pile[COLS];
int      numFlakes = 180;
int      brightIdx = 2;
constexpr uint8_t BRIGHT[] = {50, 100, 180, 255};
float    gx = 0, gy = 1;          // フィルタ済み重力(画面座標)
float    gdx = 0, gdy = 1;        // 正規化した重力方向
float    restGx = 0, restGy = 1;  // 雪が積もった時点の重力方向
uint32_t lastShake = 0;

int      batLevel = 0;
bool     batCharging = false;
uint32_t lastBat = 0;

M5Canvas canvas(&M5.Display);
M5Canvas bg(&M5.Display);   // 背景(起動時に1度だけJPEGをデコード)

float frand(float a, float b) { return a + (b - a) * (random(0, 10000) / 10000.0f); }

void resetFlake(Flake &f) {
  f.vx = f.vy = 0;
  f.ph = frand(0, 6.28f);
  f.size = random(0, 3) == 0 ? 2 : 1;
  f.rest = false;
  f.pile = false;
  f.timer = 0;
}

// 重力の風上側の画面端から降らせる
void spawnUpwind(Flake &f) {
  resetFlake(f);
  if (fabsf(gdx) > fabsf(gdy)) {
    f.x = gdx > 0 ? frand(0, 6) : W - 1 - frand(0, 6);
    f.y = frand(0, H);
  } else {
    f.x = frand(0, W);
    f.y = gdy > 0 ? frand(0, 6) : H - 1 - frand(0, 6);
  }
}

void initFlakes(int n) {
  numFlakes = n;
  memset(pile, 0, sizeof(pile));
  for (int i = 0; i < numFlakes; i++) {
    resetFlake(flakes[i]);
    flakes[i].x = frand(0, W);
    flakes[i].y = frand(0, GROUND_Y - 10);   // 画面全体に散らす
  }
}

// 積もった雪をすべて動かす
void wakeAll() {
  memset(pile, 0, sizeof(pile));
  for (int i = 0; i < numFlakes; i++) {
    Flake &f = flakes[i];
    if (!f.rest) continue;
    f.rest = false;
    f.pile = false;
    f.vx = frand(-20, 20);
    f.vy = frand(-20, 20);
  }
}

// 雪を舞い上げる
void shake(float power) {
  memset(pile, 0, sizeof(pile));
  for (int i = 0; i < numFlakes; i++) {
    Flake &f = flakes[i];
    if (f.rest && f.pile) f.y -= 3;
    f.rest = false;
    f.pile = false;
    f.vx += frand(-160, 160) * power;
    f.vy += frand(-170, 170) * power;
  }
  restGx = gdx;
  restGy = gdy;
}

void landFlake(Flake &f, int col) {
  int best = col;
  for (int d = -1; d <= 1; d++) {
    int c = constrain(col + d, 0, COLS - 1);
    if (pile[c] < pile[best]) best = c;
  }
  if (pile[best] < MAX_STACK) pile[best]++;
  f.x = best * COL_W + COL_W / 2 + frand(-1, 1);
  f.y = GROUND_Y - pile[best];
  f.vx = f.vy = 0;
  f.rest = true;
  f.pile = true;
  f.timer = frand(2.0f, 7.0f);   // しばらく積もってから溶けて、また降る
}

// 画面端(重力側)に張り付く
void stickEdge(Flake &f) {
  f.vx = f.vy = 0;
  f.rest = true;
  f.pile = false;
  f.timer = frand(2.0f, 7.0f);
}

// 加速度から重力方向を更新(画面座標: x右, y下)
void updateGravity(float ax, float ay, float az) {
  float mag = sqrtf(ax * ax + ay * ay + az * az);
  if (fabsf(mag - 1.0f) < 0.25f) {   // 振っている最中は更新しない
    gx += (GRAV_SIGN_X * ax - gx) * 0.15f;
    gy += (GRAV_SIGN_Y * ay - gy) * 0.15f;
  }
  // 画面を水平にした時(面内成分が小さい時)は下向きに寄せる
  float len = hypotf(gx, gy);
  float bias = fmaxf(0.0f, 1.0f - len / 0.4f);
  float vx = gx, vy = gy + bias;
  float n = hypotf(vx, vy);
  if (n < 1e-3f) { vx = 0; vy = 1; n = 1; }
  gdx = vx / n;
  gdy = vy / n;

  // 重力の向きが大きく変わったら、積もった雪を動かす
  if (gdx * restGx + gdy * restGy < 0.85f) {
    wakeAll();
    restGx = gdx;
    restGy = gdy;
  }
}

void updateFlakes() {
  float t = millis() / 1000.0f;
  float px = -gdy, py = gdx;   // 重力に垂直な方向(ゆらぎ用)
  for (int i = 0; i < numFlakes; i++) {
    Flake &f = flakes[i];

    if (f.rest) {
      f.timer -= DT;
      if (f.timer <= 0) {
        if (f.pile) {
          int col = constrain((int)f.x / COL_W, 0, COLS - 1);
          if (pile[col] > 0) pile[col]--;
        }
        spawnUpwind(f);
      }
      continue;
    }

    // 重力方向の終端速度 + 垂直方向のゆらぎ に向かって速度を緩和
    float vt = 14.0f + f.size * 8.0f;
    float fl = sinf(t * 1.5f + f.ph) * 8.0f;
    float tvx = gdx * vt + px * fl;
    float tvy = gdy * vt + py * fl;
    f.vx += (tvx - f.vx) * 0.06f;
    f.vy += (tvy - f.vy) * 0.06f;
    f.x += f.vx * DT;
    f.y += f.vy * DT;

    // 左右の端: 重力側なら張り付き、それ以外は回り込み
    if (f.x < 0) {
      if (gdx < -0.3f) { f.x = 1; stickEdge(f); } else f.x += W;
    } else if (f.x >= W) {
      if (gdx > 0.3f) { f.x = W - 2; stickEdge(f); } else f.x -= W;
    }
    // 上下の端
    if (f.y < 0) {
      if (gdy < -0.3f) { f.y = 1; stickEdge(f); } else { f.y = 0; f.vy = 0; }
    } else if (f.y >= H) {
      f.y = H - 1;
      f.vy = 0;
    }
    if (f.rest) continue;

    // 地面に着地(重力が下向きの時のみ)
    if (gdy > 0.3f) {
      int col = constrain((int)f.x / COL_W, 0, COLS - 1);
      if (f.y >= GROUND_Y - pile[col]) landFlake(f, col);
    }
  }
}

void updateBattery() {
  if (millis() - lastBat < 2000 && lastBat != 0) return;
  lastBat = millis();
  batLevel = constrain((int)M5.Power.getBatteryLevel(), 0, 100);
  batCharging = M5.Power.isCharging();
}

void drawBattery() {
  const int x = W - 38, y = 5, w = 28, h = 13;
  uint16_t col = batLevel > 50 ? canvas.color565(80, 220, 100)
               : batLevel > 20 ? canvas.color565(250, 210, 60)
                               : canvas.color565(240, 70, 60);
  // 画像の上でも読めるよう暗い下地を敷く
  canvas.fillRoundRect(x - 44, y - 3, 44 + w + 8, h + 6, 4, canvas.color565(0, 0, 0));
  // 本体と端子
  canvas.drawRoundRect(x, y, w, h, 2, TFT_WHITE);
  canvas.fillRect(x + w, y + 4, 3, h - 8, TFT_WHITE);
  int fillW = (w - 4) * batLevel / 100;
  if (fillW > 0) canvas.fillRect(x + 2, y + 2, fillW, h - 4, col);

  // 充電中は稲妻
  if (batCharging) {
    int bx = x + w / 2;
    canvas.fillTriangle(bx + 2, y + 1, bx - 4, y + 7, bx, y + 7, TFT_YELLOW);
    canvas.fillTriangle(bx - 2, y + h - 1, bx + 4, y + 6, bx, y + 6, TFT_YELLOW);
  }

  char buf[8];
  snprintf(buf, sizeof(buf), "%d%%", batLevel);
  canvas.setFont(&fonts::Font2);
  canvas.setTextDatum(middle_right);
  canvas.setTextColor(TFT_WHITE);
  canvas.drawString(buf, x - 4, y + h / 2);
}

void drawScene() {
  bg.pushSprite(&canvas, 0, 0);   // 背景

  for (int i = 0; i < numFlakes; i++) {
    const Flake &f = flakes[i];
    canvas.fillCircle((int)f.x, (int)f.y, f.size == 1 ? SNOW_R_SMALL : SNOW_R_LARGE, TFT_WHITE);
  }

  drawBattery();
}


// ================= microSD 背景画像 =================
constexpr size_t MAX_IMG_BYTES = 3 * 1024 * 1024;   // これより大きい画像は読まない
constexpr int    ROW_H = 22, ROWS = 8, LIST_Y = 26;

std::vector<String> files;     // SD ルートの画像ファイル名
bool        sdReady = false;
bool        picking = false;
int         pickIdx = 0, pickTop = 0;
String      curName = "";      // 現在の背景(空 = 内蔵)
String      pickMsg = "";
Preferences prefs;

bool initSD() {
  SPI.begin(18, 38, 23, -1);               // Core2: SCK=18, MISO=38, MOSI=23
  return SD.begin(4, SPI, 25000000);       // CS=GPIO4
}

void loadBuiltinBg() {
  bg.fillScreen(TFT_BLACK);
  bg.drawJpg(BG_IMAGE_JPG, BG_IMAGE_JPG_LEN, 0, 0);
}

// JPEG の幅・高さを取得(ベースラインのみ対応。プログレッシブは false)
bool jpegSize(const uint8_t *d, size_t n, int &w, int &h) {
  size_t i = 2;
  while (i + 9 < n) {
    if (d[i] != 0xFF) { i++; continue; }
    uint8_t m = d[i + 1];
    if (m == 0xFF) { i++; continue; }
    if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
    if (m == 0xC0 || m == 0xC1) {
      h = (d[i + 5] << 8) | d[i + 6];
      w = (d[i + 7] << 8) | d[i + 8];
      return true;
    }
    if (m >= 0xC2 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) return false;  // progressive等
    i += 2 + ((d[i + 2] << 8) | d[i + 3]);
  }
  return false;
}

// 画面を覆うように拡大/縮小して中央に描く(はみ出す部分はトリミング)
bool drawImageCover(const uint8_t *d, size_t n) {
  bool png = n > 24 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G';
  int iw = 0, ih = 0;
  if (png) {
    iw = ((uint32_t)d[16] << 24) | (d[17] << 16) | (d[18] << 8) | d[19];
    ih = ((uint32_t)d[20] << 24) | (d[21] << 16) | (d[22] << 8) | d[23];
  } else if (!jpegSize(d, n, iw, ih)) {
    return false;
  }
  if (iw <= 0 || ih <= 0 || iw > 8192 || ih > 8192) return false;

  float sc = fmaxf((float)W / iw, (float)H / ih);
  int x = (int)((W - iw * sc) / 2);
  int y = (int)((H - ih * sc) / 2);
  bg.fillScreen(TFT_BLACK);
  return png ? bg.drawPng(d, n, x, y, 0, 0, 0, 0, sc, sc)
             : bg.drawJpg(d, n, x, y, 0, 0, 0, 0, sc, sc);
}

bool loadBgFromSD(const String &name) {
  if (!sdReady) return false;
  M5.Display.waitDisplay();
  File f = SD.open("/" + name, FILE_READ);
  if (!f) return false;
  size_t size = f.size();
  if (size < 32 || size > MAX_IMG_BYTES) { f.close(); return false; }
  uint8_t *buf = (uint8_t *)heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
  if (!buf) { f.close(); return false; }
  size_t rd = f.read(buf, size);
  f.close();
  bool ok = (rd == size) && drawImageCover(buf, size);
  free(buf);
  return ok;
}

void scanFiles() {
  files.clear();
  if (!sdReady) return;
  File root = SD.open("/");
  if (!root) return;
  while (true) {
    File e = root.openNextFile();
    if (!e) break;
    if (!e.isDirectory()) {
      String n = e.name();
      int slash = n.lastIndexOf('/');
      if (slash >= 0) n = n.substring(slash + 1);
      String l = n;
      l.toLowerCase();
      if (!n.startsWith(".") &&   // macOS の ._xxx を除外
          (l.endsWith(".jpg") || l.endsWith(".jpeg") || l.endsWith(".png"))) {
        files.push_back(n);
      }
    }
    e.close();
    if (files.size() >= 60) break;
  }
  root.close();
  std::sort(files.begin(), files.end(),
            [](const String &a, const String &b) { return a.compareTo(b) < 0; });
}

// 選択を適用。成功したら true
bool applySelection(int idx) {
  if (idx == 0) {
    loadBuiltinBg();
    curName = "";
    prefs.putString("bg", "");
    return true;
  }
  String name = files[idx - 1];
  if (loadBgFromSD(name)) {
    curName = name;
    prefs.putString("bg", name);
    return true;
  }
  loadBuiltinBg();
  curName = "";
  pickMsg = "読み込み失敗(プログレッシブJPEG/大きすぎ?)";
  return false;
}

void openPicker() {
  if (!sdReady) sdReady = initSD();
  scanFiles();
  pickMsg = sdReady ? (files.empty() ? "画像(jpg/png)が見つかりません" : "")
                    : "SDカードが見つかりません";
  pickIdx = 0;
  for (size_t i = 0; i < files.size(); i++)
    if (files[i] == curName) pickIdx = i + 1;
  pickTop = 0;
  picking = true;
}

void drawPicker() {
  int total = files.size() + 1;
  if (pickIdx < pickTop) pickTop = pickIdx;
  if (pickIdx >= pickTop + ROWS) pickTop = pickIdx - ROWS + 1;

  canvas.fillScreen(TFT_BLACK);
  canvas.setFont(&fonts::lgfxJapanGothic_12);
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(canvas.color565(255, 220, 120));
  canvas.drawString("背景画像を選択", 8, 12);

  for (int r = 0; r < ROWS; r++) {
    int i = pickTop + r;
    if (i >= total) break;
    int y = LIST_Y + r * ROW_H;
    bool sel = (i == pickIdx);
    if (sel) canvas.fillRect(0, y, W, ROW_H, canvas.color565(30, 80, 170));
    canvas.setTextColor(TFT_WHITE);
    String label = (i == 0) ? String("(内蔵画像)") : files[i - 1];
    if ((i == 0 && curName == "") || (i > 0 && files[i - 1] == curName)) label = "* " + label;
    canvas.drawString(label, 8, y + ROW_H / 2);
  }

  if (pickMsg.length()) {
    canvas.setTextColor(canvas.color565(255, 120, 100));
    canvas.drawString(pickMsg, 8, LIST_Y + ROWS * ROW_H + 8);
  }
  canvas.setTextColor(canvas.color565(160, 200, 255));
  canvas.setTextDatum(middle_center);
  canvas.drawString("上", 53, 228);
  canvas.drawString("決定(長押し:戻る)", 160, 228);
  canvas.drawString("下", 267, 228);
  canvas.pushSprite(0, 0);
}

void runPicker() {
  int total = files.size() + 1;
  if (M5.BtnA.wasPressed()) { pickIdx = (pickIdx - 1 + total) % total; pickMsg = ""; }
  if (M5.BtnC.wasPressed()) { pickIdx = (pickIdx + 1) % total; pickMsg = ""; }
  if (M5.BtnB.wasHold()) { picking = false; return; }
  if (M5.BtnB.wasClicked()) {
    drawPicker();   // 読み込み中は画面を更新しておく
    if (applySelection(pickIdx)) { picking = false; return; }
  }
  auto t = M5.Touch.getDetail();
  if (t.wasPressed() && t.y >= LIST_Y && t.y < LIST_Y + ROWS * ROW_H) {
    int i = pickTop + (t.y - LIST_Y) / ROW_H;
    if (i < total) {
      pickIdx = i;
      if (applySelection(i)) { picking = false; return; }
    }
  }
  drawPicker();
}

}  // namespace

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setBrightness(BRIGHT[brightIdx]);

  canvas.setPsram(true);
  canvas.setColorDepth(16);
  if (!canvas.createSprite(W, H)) {
    Serial.println("sprite alloc failed");
    while (true) delay(1000);
  }

  bg.setPsram(true);
  bg.setColorDepth(16);
  if (!bg.createSprite(W, H)) {
    Serial.println("bg sprite alloc failed");
    while (true) delay(1000);
  }
  loadBuiltinBg();

  // 前回選んだ SD の画像があれば読み込む
  prefs.begin("snowdome", false);
  sdReady = initSD();
  String saved = prefs.getString("bg", "");
  if (sdReady && saved.length()) {
    if (loadBgFromSD(saved)) curName = saved;
    else loadBuiltinBg();
  }

  randomSeed(esp_random());
  initFlakes(numFlakes);
}

void loop() {
  uint32_t start = millis();
  M5.update();

  if (picking) {
    runPicker();
    uint32_t u = millis() - start;
    if (u < 33) delay(33 - u);
    return;
  }

  // --- 入力 ---
  float ax = 0, ay = 0, az = 0;
  if (M5.Imu.getAccel(&ax, &ay, &az)) {
    updateGravity(ax, ay, az);
    float dev = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1.0f);
    if (dev > 0.7f && millis() - lastShake > 250) {
      shake(constrain(dev, 0.7f, 2.5f) / 1.2f);
      lastShake = millis();
    }
  }

  auto t = M5.Touch.getDetail();
  if (t.wasPressed() && t.y < H) shake(1.0f);

  if (M5.BtnA.wasHold()) {
    openPicker();
  } else if (M5.BtnA.wasClicked()) {
    brightIdx = (brightIdx + 1) % 4;
    M5.Display.setBrightness(BRIGHT[brightIdx]);
  }
  if (M5.BtnB.wasPressed()) shake(0.4f);
  if (M5.BtnC.wasPressed()) {
    int n = (numFlakes == 100) ? 180 : (numFlakes == 180) ? 260 : 100;
    initFlakes(n);
  }

  // --- 更新 & 描画 ---
  updateBattery();
  updateFlakes();
  drawScene();
  canvas.pushSprite(0, 0);

  uint32_t used = millis() - start;
  if (used < 33) delay(33 - used);
}
