# Sakura Editor Cross — Phase 0

**判定：macOS ARM64 ネイティブ版は段階的な移植なら現実的。現行版との全面互換は別途工数評価が必要。**

調査日 2026-12-02。対象は sakura-editor/sakura の master、`bafb739aff8858ca131d2e5f29f365b764249168`。 [対象コミット](https://github.com/sakura-editor/sakura/commit/bafb739aff8858ca131d2e5f29f365b764249168)

## 確認結果

- 本体の集計対象は C/C++ 系 768 ファイル、200,284 物理行。CMake の `sakura_core` は Windows ライブラリとリソースを取り込む OBJECT ターゲットで、文書・検索・表示の依存関係を切り離す必要がある。
- 行データ、変換、文字列解析、編集履歴などから既存資産を抽出できる見込みがある。矩形編集はコマンドと表示列計算に、検索・Grep は正規表現 DLL、ファイル探索、画面更新にまたがる。
- Windows API 等の選定パターンで 537 ファイルに 11,656 トークンが出現した。内訳には型や定数も含む。集計対象と制約は依存一覧に記載した。

## 推奨案

M1・Apple Clang・C++20・CMake/Ninja を前提に、Qt 6 Widgets のアプリケーションシェルと、既存処理を抽出した C++ コアを第一候補とする。既存コアとの結合、CP932 互換、インライン IME、矩形編集の再現性を順に検証する。Qt＋Scintilla は同一操作例で比較する第二候補とする。将来の Windows/Linux 展開に向けて、ファイル処理や設定などを UI から分離する。

成果物は ARM64 ネイティブの .app と配布用 .dmg を想定する。Phase 0 では読み取り調査と文書化を実施した。GUI／ABI／速度は実機未検証。次フェーズの着手は承認後とする。

## 文書

- [既存ソース解析](SOURCE_ANALYSIS.md)
- [Windows依存一覧](WINDOWS_DEPENDENCIES.md)
- [移植可能性とGUI比較](PORTABILITY_REPORT.md)
- [推奨アーキテクチャ](ARCHITECTURE.md)
- [ロードマップ](ROADMAP.md)
- [最小実用版仕様](MVP_SPEC.md)
