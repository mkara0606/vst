# Mp3Sampler（プラグイン内でmp3を取り込む VST3 サンプラー）

プラグインにmp3をドロップ（または「mp3を読み込む…」）するだけで、音程を自動検出してピアノロール/MIDI鍵盤で演奏できます。
取り込んだmp3はライブラリに保存され、次回以降はプルダウンから選ぶだけです（再度入れ直し不要）。

## ビルド
### A：GitHub Actions（インストール不要・おすすめ）
1. このフォルダをGitHubのリポジトリにpush
2. Actionsタブ → build の Artifacts から OS別の .vst3 をダウンロード

### B：自分のPCでビルド
必要: CMake 3.22+ / Windows: Visual Studio 2022 / Mac: Xcode
    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
出力: build/Mp3Sampler_artefacts/Release/VST3/Mp3Sampler.vst3

## インストール先
- Windows: C:\Program Files\Common Files\VST3\
- Mac: ~/Library/Audio/Plug-Ins/VST3/（未署名の場合 xattr -dr com.apple.quarantine が必要なことあり）

## 使い方
- 追加: mp3をプラグイン画面にドロップ、または「mp3を読み込む…」（複数選択可）
- 選択: 上部のプルダウンで保存済みの音源を切り替え
- 音程: 元音源の音程は自動検出。外れたら「元音源の音程」の＋/−で直す（保存されます）
- 削除: 「削除」で選択中の音源をライブラリから消す
- Gain / Attack / Release、画面下の鍵盤で試聴できます
- DAWのプロジェクトには選択中の音源名が保存され、開き直すと自動で復元されます

## 保存場所（音源ライブラリ）
- Windows: %APPDATA%\Mp3Sampler\library\
- Mac: ~/Library/Mp3Sampler/library/
「保存フォルダ」ボタンで開けます。mp3をこのフォルダに直接入れても認識されます。
※ ライブラリはPC内で全プロジェクト共通です。プロジェクトを別PCに移す場合は音源も一緒に移してください。

## 注意
- 音は1回再生で終わります（ループなし）
- JUCEはAGPL/商用デュアルライセンスです。配布する場合は条件を確認してください
