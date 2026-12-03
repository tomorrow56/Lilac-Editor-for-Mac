# 既存ソースコードの解析結果

対象 `bafb739aff8858ca131d2e5f29f365b764249168`。以下は明記した評価を除き、対象チェックアウトの確認結果。 [対象ツリー](https://github.com/sakura-editor/sakura/tree/bafb739aff8858ca131d2e5f29f365b764249168)

## 構成

| パス | 内容 |
|---|---|
| `sakura_core/` | Windows アプリ本体。起動・OS連携、編集文書、コマンド、文字コード、描画、マクロ、設定、リソース |
| `src/main/` | C++ の OS ラッパー等、CMake/MSBuild 補助、Python 生成ツール、素材 |
| `src/test/` | GoogleTest テスト・Win32 モック・フィクスチャ、Python ツールの pytest |
| `sakura_lang/`、`help/` | 言語リソースとヘルプ |
| `installer/`、`tools/` | パッケージ、C# 補助ツール、DLL テスト補助、vcpkg レジストリなど |
| `externals/`、`.github/workflows/` | 外部サブモジュールとCI定義 |

## 言語・ビルド

本体は C++20。Visual Studio の `sakura.sln` と本体 `sakura.vcxproj` の `stdcpp20`、CMake の `target_compile_features(sakura_core PUBLIC cxx_std_20)` を確認した。ルート CMake の最小版は 3.16。CMake は Windows 実行ファイル、言語 DLL、テストを生成する。ヘッダ生成や外部ライブラリにもビルド時の依存がある。MSYS2 による GNU 系の経路も Windows ランナー上で動く。Windows ARM64 の設定には `arm64-windows-static` があり、Windows 向けの ABI と SDK が前提。補助部に Python、C#、バッチ、PowerShell、JavaScript/VBScript、Inno Setup がある。 [開発元のビルド案内](https://github.com/sakura-editor/sakura/wiki/How-To-Build) · [CMake定義](https://github.com/sakura-editor/sakura/blob/bafb739aff8858ca131d2e5f29f365b764249168/src/main/cmake/sakura.cmake)

## 主なクラスと依存方向

| 起点 | ソースで確認した主な関係 |
|---|---|
| `CEditApp`、`CEditWnd`、`CEditView` | 起動・ウィンドウ・ビュー。ビューは描画、入力、選択、コマンド実行、クリップボードに接続 |
| `CEditDoc` | `CDocEditor`、行・レイアウト、ウィンドウ、共有設定、Grep、マクロ、印刷、WIC を参照 |
| `CDocLine`、`CDocLineMgr` | 行データ、行の集合。後者は `CFileLoad`、`CIoBridge`、`CBregexp`、文字コードと OS 向けユーティリティを参照 |
| `CViewCommander`、`COpeBuf`、`COpeBlk` | 編集操作と操作履歴。Undo/Redo の再生はコマンド側から文書・ビューを操作 |
| `CLayoutMgr`、`CViewSelect`、`CTextDrawer`、`CTextMetrics` | 論理行と表示行の変換、選択範囲、描画、文字幅。矩形選択の情報と GDI 描画が同じビュー周辺にある |
| `CSearchAgent`、`CGrepAgent`、`CBregexp` | 行の検索、横断検索と置換、正規表現。検索はダイアログ、リソース、アプリ共有状態も参照 |
| `CCodeFactory`、`CNativeW` | 文字コード別実装の生成とワイド文字バッファ。`charset.cpp` の SJIS 表記は CP932/Windows-31J と Shift_JIS を含む |
| `CShareData`、`DLLSHAREDATA` | 名前付き共有領域、設定、ウィンドウ管理。共有構造と OS ハンドルが境界をまたぐ |

## 外部依存・ライセンス

本体の [LICENSE](https://github.com/sakura-editor/sakura/blob/bafb739aff8858ca131d2e5f29f365b764249168/LICENSE) は zlib。著作の出所の表示を偽らず、改変版を明示し、配布ソースの通知を維持する。下表の外部依存は参照・用途を確認した。採用する版のライセンス本文と再配布条件は同梱決定時に個別確認する。 [サブモジュール](https://github.com/sakura-editor/sakura/blob/bafb739aff8858ca131d2e5f29f365b764249168/.gitmodules) · [vcpkgマニフェスト](https://github.com/sakura-editor/sakura/blob/bafb739aff8858ca131d2e5f29f365b764249168/vcpkg.json)

| 依存 | 用途・移植上の意味 |
|---|---|
| bregonig／Onigmo | 正規表現。Windows の bregonig DLL 境界と Onigmo のエンジンを個別評価 |
| C/Migemo | ローマ字から日本語検索。MVP後に辞書／ライブラリを検証 |
| Universal Ctags・GNU diffutils | タグ生成・差分。CMake の外部コマンド経路 |
| miniz-cpp・darkmodelib | ZIP 処理・Windows ダークモード |
| GoogleTest・pytest、dll-plugin1・ppa-stub | テスト、検証用 DLL 実装 |
| vcpkg・Windows SDK | 依存解決、IMM32、OLE、WIC、HTML Help など |

## テスト

`src/test` の追跡 C++ 実装85ファイル、ヘッダ24ファイル、Python 3ファイル。GoogleTest には行・文字コード・変換・検索・Grep・描画メトリクス・クリップボード・マクロの例がある。Win32 モック、UI Automation、DLL フィクスチャを含むため、既存スイートの macOS での再利用には依存の分離が必要。まず `test-cdocline`、`test-cdoclinemgr`、`test-charset`、`test-charcode`、`test-csearchagent` の期待値を移植後の回帰テストとして用いる。pytest はヘッダ生成、CHM、エンコーディングのビルド補助を対象にする。Phase 0 はテスト未実行。 [テストツリー](https://github.com/sakura-editor/sakura/tree/bafb739aff8858ca131d2e5f29f365b764249168/src/test)

## 関連する Issue・PR・ブランチ

- PR #2046 は Windows ARM64 対応の取り組みで、ARM64 と OS 移植を別に評価する根拠になる。MinGW の PR #1960（環境構築）、#2417（テスト修正）にも既存の GNU 系ツールチェーン対応が表れている。 [#2046](https://github.com/sakura-editor/sakura/pull/2046) · [#1960](https://github.com/sakura-editor/sakura/pull/1960) · [#2417](https://github.com/sakura-editor/sakura/pull/2417)
- Issue #2778 と #2850 は UTF-16 のサロゲート境界に関する回帰試験の候補。 [#2778](https://github.com/sakura-editor/sakura/issues/2778) · [#2850](https://github.com/sakura-editor/sakura/issues/2850)
- 公開インデックスを macOS、Linux、移植、クロスプラットフォームで確認し、取得済み master の変更履歴と公開ブランチ画面を照合した。公開ブランチ画面のスナップショットには master、release 系列、MinGW デバッグ修正、ANSI 系列などが表示されていた。PR #2046 の作業ブランチは ARM64。直接使えるネイティブ移植の Issue・PR・ブランチは確認できなかった。浅い取得のローカル参照は master のみ。GitHub の絞り込み検索と Git のリモート全ヘッド列挙にはアクセスできなかったため、過去の全履歴・削除済みブランチ・フォークの網羅は未確認。 [ブランチ画面](https://github.com/sakura-editor/sakura/branches/all) · [変更履歴](https://github.com/sakura-editor/sakura/blob/bafb739aff8858ca131d2e5f29f365b764249168/CHANGELOG.md)

## 追跡ソースの行数

対象コミットの Git 追跡ファイル2,173件から、下表の拡張子と CMakeLists.txt を集計した。物理行はコメント・空行・終端改行なしの最終行を含む。CRLF/LF は同じ扱い。外部サブモジュール内部、未追跡の生成物、メディア、文書、ソリューションと XML プロジェクト設定は表の対象外。CMake の行は CMakeLists.txt を含む。

**全体 987ファイル、272,673行。C/C++ 系は 883ファイル、249,435行。**

| 拡張子 | ファイル数 | 物理行 |
|---|---:|---:|
| `.yml` | 7 | 963 |
| `.cmake` | 24 | 3,102 |
| `.bat` | 19 | 1,542 |
| `.js` | 4 | 87 |
| `.iss` | 3 | 604 |
| `.cpp` | 492 | 204,877 |
| `.h` | 330 | 39,214 |
| `.hsrc` | 1 | 600 |
| `.hpp` | 60 | 4,744 |
| `.rc` | 4 | 12,441 |
| `.rc2` | 3 | 484 |
| `.py` | 7 | 2,014 |
| `.cs` | 20 | 1,549 |
| `.ps1` | 11 | 382 |
| `.mac` | 1 | 35 |
| `.vbs` | 1 | 35 |

C/C++ 系のうち、本体の再利用評価と依存調査に共通する母集団は 768 ファイル・200,284行。言語リソース、テスト、配布用ツールなどは全体表に含まれる範囲と本体表の範囲が異なる。

公開ライセンス本文では Onigmo の BSD 系通知、miniz-cpp の MIT、Universal Ctags の GPLv2、GoogleTest の BSD 3条項を確認した。Onigmo の COPYING には由来別の通知もある。採用候補の固定版と C/Migemo の辞書、その他のバンドル部品は配布前に個別に確認する。 [Onigmo](https://github.com/k-takata/Onigmo/blob/master/COPYING) · [miniz-cpp](https://github.com/tfussell/miniz-cpp/blob/master/LICENSE.md) · [Universal Ctags](https://github.com/universal-ctags/ctags/blob/master/COPYING) · [GoogleTest](https://github.com/google/googletest/blob/main/LICENSE)
