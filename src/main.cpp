// M5Stack Core2 Snow Scene - 背景画像差し替え版
//  背景は include/bg_image.h (320x240 JPEG) を使用。
//  画像の変換: tools/img2header.sh 画像ファイル  (macOS)
//  - 振る(加速度センサ)/ 画面タップ : 雪が舞い上がる
//  - 本体を傾ける/回転する        : 雪が常に重力方向(下側)へ落ちる
//  - BtnA : 画面の明るさ切り替え
//  - BtnB : そっと雪を降らせる
//  - BtnC : 雪の量を切り替え (100 / 180 / 260)
//  - 右上にバッテリー残量(充電中は稲妻表示)
#include <M5Unified.h>
#include <math.h>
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
  bg.drawJpg(BG_IMAGE_JPG, BG_IMAGE_JPG_LEN, 0, 0);

  randomSeed(esp_random());
  initFlakes(numFlakes);
}

void loop() {
  uint32_t start = millis();
  M5.update();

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

  if (M5.BtnA.wasPressed()) {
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
