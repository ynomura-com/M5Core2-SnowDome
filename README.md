# M5Stack Core2 用のスノードーム（Snow Globe)を表示するプログラム

<img width="603" height="575" alt="IMG_2628" src="https://github.com/user-attachments/assets/eda90109-a2c1-4e09-90bb-1fec2bc621d8" />

### M5Stack Core2 でスノードームのような画面を表示するプログラムです。
雪が重力に従って降りてくるようになっていて、Core2本体の向きに合わせて重力方向に落ちていきます。<br>
背景画像は好きが画像に変更することができます。

### 操作方法
`microSD` のルートにある `.jpg` / `.jpeg` / `.png` を背景に選べます(任意サイズ可)。
SD が無い/未選択のときは `include/bg_image.h` の内蔵画像を使用。
選んだ画像は記憶され、次回起動時も自動で読み込みます。
 - BtnA 長押し : 背景画像の選択画面<br>
     選択画面: BtnA=上 / BtnC=下 / BtnB=決定 / BtnB長押し=戻る / 画面タップでも選択可
 - 本体を振る(加速度センサ)/ 画面タップ : 雪が舞い上がる
 - 本体を傾ける/回転する        : 雪が常に重力方向(下側)へ落ちる
 - BtnA(短く押す) : 画面の明るさ切り替え
 - BtnB : そっと雪を降らせる
 - BtnC : 雪の量を切り替え (100 / 180 / 260)
 - 右上にバッテリー残量(充電中は稲妻表示)

### SDカードが無い場合の背景画像の変更
好みの背景画像を用意して、`tools` にあるツール `img2header.sh` を使用ことで `include/bg_image.h` が入れ替わり、背景画像に反映することができます。
この画像変換ツールは macOS のシェルで動作します。

- 画像(PNG/JPEG/HEIC など) → 320x240 JPEG → C ヘッダ(include/bg_image.h)
- macOS 標準の sips と xxd だけで動作します(追加インストール不要)。

#### 使い方: ターミナルアプリで
```
- tools/img2header.sh 画像ファイル [出力ヘッダ] [JPEG品質 1-100]
   例) tools/img2header.sh ~/Pictures/winter.png
       tools/img2header.sh photo.jpg include/bg_image.h 80
   [JPEG品質 1-100] は、省略すると `85` 
```
- 画面(320x240)を隠すように拡大し、はみ出す部分は中央でトリミングします。

## ライセンス

[MIT License](./LICENSE) のもとで公開しています。
