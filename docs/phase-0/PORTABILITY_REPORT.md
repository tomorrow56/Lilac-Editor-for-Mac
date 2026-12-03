# 移植可能性の評価

## 再利用分類

A はそのまま再利用可能、B は軽微な修正、C は大幅な修正、D は再実装。各モジュールの主責務を達成するための判定で、配下の個々の行には異なる難易度がある。A は独立ビルドまで確認できたまとまりがなく、集計上は 0。B は候補で、インクルードや型置換の影響はビルドで確定する。

| 領域 | 評価 | 根拠と移植方針 |
|---|---|---|
| 行データ、文字種判定、変換のアルゴリズム | B中心／一部C | `CDocLine` はメモリ表現を含めて抽出候補。共通型・文字バッファの UTF-16 化を先行 |
| 行管理、Undo／Redo | C | `CDocLineMgr` の実装からファイル・正規表現の依存を分離。操作履歴とコマンドのビュー更新を分離 |
| 折り返し、キャレット、矩形編集 | C | `CLayoutMgr`、`CViewSelect` から位置変換・範囲規則を回収。フォントメトリクス、画面イベント、再描画を差し替え |
| 検索、置換、Grep | C | `CSearchAgent`、`CGrepAgent` から処理を切り出し、取消・進捗・ファイル探索を注入。正規表現 DLL の呼出境界を置換 |
| コーデック | C | `CShiftJis`、`CEuc`、`CUtf8` 等を比較資産として活用。`CCodePage` の Win32 変換経路を差し替え |
| 色分け、設定、マクロ | C／Windows専用ホストはD | 字句判定、設定項目、コマンドIDは活用候補。Active Scripting、PPA DLL、ネイティブ DLL プラグインは別実装 |
| Win32 ウィンドウ、GDI、IME、共有メモリの実装 | D | 操作仕様と見た目を参照し、Qt とプラットフォーム実装を新設 |

## GUI方式の比較

以下はソースとベンダー文書に基づく相対評価。描画速度・大容量編集は未計測。再利用の高低はサクラの編集コアを使える程度を表す。

| 比較項目 | Qt 6 Widgets＋既存コア | Qt 6＋Scintilla | AppKit＋Objective-C++ | wxWidgets |
|---|---|---|---|---|
| 既存コード再利用 | 高め。行・履歴・編集規則の抽出が前提 | 低〜中。編集ストレージ・履歴は Scintilla。変換、検索サービス、操作仕様に余地 | 高め。C++ コア＋独自 NSView の場合 | 独自ビューなら高め。wxStyledTextCtrl なら Qt＋Scintilla 相当 |
| 移植工数 | 高。コア分離と画面部品を並行検証 | MVPは中。矩形・検索・カーソルの互換調整で増加 | 高。macOS 専用ビューとブリッジを設計 | 独自ビューは高。wxStyledTextCtrl を選ぶ場合は中 |
| 日本語IME | QInputMethodEvent と query、候補座標、置換範囲を実装 | upstream の Qt ポートはインライン対応を明記。実機で再変換を確認 | NSTextView または NSTextInputClient。独自ビューで未確定範囲を管理 | wxStyledTextCtrl の採用版で Cocoa IME・再変換を確認 |
| 矩形編集 | タブ内・行末以降の列など上流の規則を移植可能 | 矩形選択と仮想空白あり。列・貼り付けの互換調整 | 独自選択・列計算の実装が主 | wxStyledTextCtrl に矩形機能。挙動は採用版で比較 |
| 大容量・描画 | 可視行描画と差分レイアウト。メモリ量は行モデル次第 | 専用の編集・描画実装とキャッシュ。長行・大量行で測定 | 可視領域描画とレイアウトの制御が可能。TextKit と独自ビューは要比較 | バックエンド次第。wxStyledTextCtrl は Scintilla の性能特性を継承 |
| Apple Silicon／他OS | Qt 6 の arm64 構成あり。Windows/Linux に展開可能 | arm64 で対象版を実測。Qt 経由で3 OS候補 | macOS ARM64。Windows/Linux 用の別GUIが必要 | wxOSX/Cocoa の arm64 ビルドを検証。Windows/Linux あり |
| ライセンス | Qt は採用モジュールごとの LGPLv3/GPLv3/商用条件を確認 | Qt＋upstream Scintilla の寛容なライセンス。QScintilla は別製品で GPLv3／商用 | Apple SDK・配布条件とソースの zlib | wxWindows Library Licence の例外、同梱 Scintilla の通知 |
| 保守性 | UI 共通化と既存仕様の差分管理が可能。ビューの保守が必要 | 編集エンジンを上流に委ねられる。互換層と版追従が必要 | Apple 標準と統合しやすい。プラットフォームごとの挙動の維持が必要 | GUI は共通化可能。Cocoa/GTK/MSW と同梱版の差異を検証 |

資料。 [Qt macOS](https://doc.qt.io/qt-6.10/macos.html) · [Qt入力イベント](https://doc.qt.io/qt-6/qinputmethodevent.html) · [Qtライセンス](https://doc.qt.io/qt-6/licensing.html) · [Scintilla仕様](https://www.scintilla.org/ScintillaDoc.html) · [Scintillaライセンス](https://www.scintilla.org/License.txt) · [QScintilla](https://www.riverbankcomputing.com/software/qscintilla/intro) · [AppKit入力](https://developer.apple.com/documentation/appkit/nstextinputclient) · [wxWidgets概要](https://wxwidgets.org/about/) · [wxWidgetsライセンス](https://wxwidgets.org/about/licence/)

**推奨は Qt 6 Widgets＋既存コア。** 矩形編集と行・履歴モデルの互換を優先するため。承認後、まずヘッドレス編集を成立させ、続いて M1 で IME と列計算を試す。コア分離の変更が広範で、同じ試験を upstream Scintilla が満たせる場合は、再利用を優先する方針と納期のどちらを重く見るかを再評価する。AppKit は macOS 固有の挙動が Qt で成立しない場合の比較先。wxWidgets は wxStyledTextCtrl の互換性または配布条件に優位性が確認できた場合の比較先。

## A〜D の行数集計

集計母集団は `sakura_core/` と `src/main/cpp/` の追跡 C/C++ 実装・ヘッダ・ヘッダ生成元。下表で後ろまでのパスが省略されている項目は `sakura_core/` 配下。各ファイルを1回数え、`doc/logic` はクラス別に分けた。C の中に維持できる処理が、D の中には引き継げる仕様や定数が含まれる。比率はモジュール区分の大きさを示し、実装後に残るコードの割合や工数の比率は未計測。

| 区分 | ファイル | 行数 | 割合 |
|---|---:|---:|---:|
| A | 0 | 0 | 0.00% |
| B | 105 | 12,072 | 6.03% |
| C | 515 | 142,482 | 71.14% |
| D | 148 | 45,730 | 22.83% |

| モジュール | 区分 | ファイル | 行数 |
|---|:---:|---:|---:|
| `_main` | D | 19 | 4,929 |
| `_os` | D | 5 | 1,829 |
| `agent` | C | 14 | 5,274 |
| `apiwrap` | D | 6 | 713 |
| `basis` | B | 32 | 2,436 |
| `charset` | C | 38 | 9,001 |
| `cmd` | C | 30 | 14,590 |
| `config` | C | 5 | 1,031 |
| `convert` | B | 43 | 2,693 |
| `debug` | C | 6 | 573 |
| `dlg` | D | 52 | 16,891 |
| `doc` | C | 26 | 4,281 |
| `doc/layout` | C | 10 | 3,212 |
| `doc/logic/CDocLine` | B | 2 | 299 |
| `doc/logic/CDocLineMgr` | C | 2 | 689 |
| `docplus` | C | 8 | 824 |
| `env` | C | 48 | 14,025 |
| `extmodule` | C | 10 | 1,922 |
| `func` | B | 8 | 3,373 |
| `grep` | C | 9 | 1,204 |
| `io` | C | 14 | 1,816 |
| `macro` | C | 28 | 8,480 |
| `mem` | B | 12 | 1,886 |
| `outline` | C | 8 | 5,828 |
| `parse` | B | 4 | 1,249 |
| `plugin` | C | 14 | 2,424 |
| `print` | D | 4 | 3,382 |
| `prop` | C | 20 | 10,484 |
| `recent` | C | 37 | 2,689 |
| `src/main/cpp/basis` | B | 4 | 136 |
| `src/main/cpp/cmd` | C | 1 | 31 |
| `src/main/cpp/cxx` | C | 11 | 889 |
| `src/main/cpp/extmodule` | C | 2 | 119 |
| `src/main/cpp/util/debug` | C | 4 | 304 |
| `src/main/cpp/util/file` | C | 12 | 1,764 |
| `src/main/cpp/util/format` | C | 1 | 153 |
| `src/main/cpp/util/ole` | D | 2 | 84 |
| `src/main/cpp/util/os` | D | 15 | 933 |
| `src/main/cpp/util/sync` | D | 8 | 877 |
| `src/main/cpp/window` | D | 6 | 523 |
| `typeprop` | C | 18 | 8,517 |
| `types` | C | 24 | 8,635 |
| `uiparts` | D | 13 | 3,104 |
| `util` | C | 35 | 9,524 |
| `view` | C | 73 | 22,526 |
| `window` | D | 18 | 12,465 |
| `ルート` | C | 7 | 1,673 |
