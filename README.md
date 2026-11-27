# M5Core2用のスノードーム（Snow Globe)を表示するプログラム

<img width="603" height="575" alt="IMG_2628" src="https://github.com/user-attachments/assets/eda90109-a2c1-4e09-90bb-1fec2bc621d8" />

### M5Stack Core2 でスノードームのような画面を表示するプログラムです。
雪が重力に従って降りてくるようになっていて、Core2本体の向きに合わせて重力方向に落ちていきます。

### 背景画像は差し替えられるようにしています。
好みの背景画像を 320 x 240ピクセルで用意して、`tools` にあるツールを使って変換すると `include/bg_image.h` が入れ替わり、閉経画像に反映することができます。
この画像変換ツールは macOS のシェルで動作します。

ターミナルアプリで
 ```
$ cd プロジェクトのディレクトリ>
 $ ./img2header.sh <画像ファイ>
```
とすることで、自動的に `inclode/bg_image.h` に変換後のデータが書き込まれます。
