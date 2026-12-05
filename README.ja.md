[English](README.md) | **日本語**

<p align="center">
  <img src="docs/images/readme/banner.svg" alt="バナー：焼いた餅が 2 つ入ったお汁粉の緑のお椀から湯気が立ち、その横に Oshiruko（お汁粉）の名前と、あ・A・英数・かなの 4 つのキー" width="100%">
</p>

<p align="center">
  <img src="assets/logo/oshiruko-logo-192.png" alt="Oshiruko のドット絵ロゴ" width="64"><br>
  <b>あたたかみがあり、プライバシーを守る macOS 向けの日本語・英語入力システム。語彙は大きな辞書から、文脈は Mac の中で動く小さな AI から。Material 3 グリーンのウィンドウでどうぞ。</b>
</p>

<p align="center">
  <a href="#ライセンス"><img src="docs/images/readme/badges/licence.svg" alt="ライセンス：BSD-3-Clause"></a>
  <a href="#すぐに使う"><img src="docs/images/readme/badges/macos.svg" alt="macOS 12 以降、Apple シリコン"></a>
  <a href="docs/build_oshiruko_macos.md"><img src="docs/images/readme/badges/bazel.svg" alt="ビルド：Bazel"></a>
  <a href="docs/build_oshiruko_macos.md"><img src="docs/images/readme/badges/qt.svg" alt="設定画面：Qt 6.9"></a>
  <a href="#プライバシー"><img src="docs/images/readme/badges/offline.svg" alt="AI：Mac 上で動作、オフライン"></a>
</p>

> [!NOTE]
> **すべて Mac 上で動作します。入力した内容が外部に送信されることはありません。** 変換も 2 つの AI モデルも、オプトインのタイピングログも、この Mac の中だけで完結します。入力中にネットワーク通信は行いません。

Oshiruko は [Mozkey](https://github.com/koyasi777/mozkey)（Zenz モデルを macOS で使えるようにした Mozc）のフォークで、現在も開発中です。日本語モード（あ）と英語モード（A）はどちらも利用できます。自分の文章で Zenz をファインチューニングする機能は予定です。名前の由来：「お汁粉」は小豆を甘く煮た汁に餅を入れたもので、「ぜんざい」の仲間です。内部で使っている AI 変換システムの名前が Zenzai なので、Oshiruko はそれをよそうお椀にあたります。

## のぞいてみよう

ビルドした Oshiruko の画面です。サイズは初期設定の「中」で、文字はすべて架空の例です。ウィンドウは macOS のライト・ダークに合わせて切り替わります。

<table>
  <tr>
    <td align="center"><img src="docs/images/readme/candidates-light.ja.webp" alt="ライトモードの変換ウィンドウ：「きしゃ」を変換し、AI ラベル付きの「貴社」が先頭で選択中。続いて「記者」「汽車」など。フッターにページ数と「Space 次へ」「Enter 確定」" width="200"></td>
    <td align="center"><img src="docs/images/readme/candidates-dark.ja.webp" alt="同じ変換ウィンドウのダークモード" width="200"></td>
    <td align="center"><img src="docs/images/readme/usage-light.ja.webp" alt="変換ウィンドウの横の用例パネル：「貴社」「記者」「汽車」の意味と例文、「AI が文脈から選んだ候補です」の表示" width="340"></td>
  </tr>
  <tr>
    <td align="center"><b>日本語（ライト）</b></td>
    <td align="center"><b>日本語（ダーク）</b></td>
    <td align="center"><b>用例パネル</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/english-list-light.ja.webp" alt="英語モードで「wond」と入力したところ：wonderful、wonder、wondering、wonders、wondered の補完と、word、wood、wind のスペル修正。wonderful を選択中" width="200"></td>
    <td align="center"><img src="docs/images/readme/smart-date-dark.ja.webp" alt="英語モードで「date」と入力したところ：入力した単語のあとに December 5, 2026 など 5 つの日付、続いて dates、dated、dateline" width="200"></td>
    <td align="center"><img src="docs/images/readme/next-word-dark.ja.webp" alt="ダークモードの次の単語の提案：your、the、all。それぞれに AI ラベル" width="200"></td>
  </tr>
  <tr>
    <td align="center"><b>英語の候補</b></td>
    <td align="center"><b>便利な候補（日付）</b></td>
    <td align="center"><b>次の単語の提案</b></td>
  </tr>
</table>

<p align="center"><img src="docs/images/readme/settings-light.ja.webp" alt="設定の「外観」タブ：候補ウィンドウのプレビュー、テーマ、サイズ、基本色、角丸、不透明度、2 つのスイッチ" width="440"><br><sub><b>設定の「外観」</b></sub></p>

<p align="center"><img src="docs/images/readme/sizes-light.ja.webp" alt="3 つのサイズの変換ウィンドウを並べたところ：小、中、大" width="640"><br><sub>「外観」で選べる 3 つのサイズ：小、中（初期設定）、大。</sub></p>

<details>
<summary>ほかの画面：計算、ダークモードの設定、「英語」タブ、辞書ツール</summary>

<table>
  <tr>
    <td align="center"><img src="docs/images/readme/calculator-light.ja.webp" alt="計算のリスト：「12*3=」と入力したあとに 36 を表示" width="200"><br><b>計算（12*3=）</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/settings-dark.ja.webp" alt="ダークモードの設定の「外観」タブ" width="440"><br><b>ダークモードの設定</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/settings-english-light.ja.webp" alt="設定の「英語」タブ：英語の候補がオン、直接入力のままにするアプリの一覧、単語の学習はオフ" width="440"><br><b>設定の「英語」</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/dictionary-tool-light.ja.webp" alt="辞書ツールと架空のユーザー辞書「My words」：おしるこ→お汁粉、もちもち→モチモチ、こしあん→こし餡、しらたま→白玉、あずきいろ→小豆色" width="520"><br><b>辞書ツール</b></td>
  </tr>
</table>

</details>

## できること

<table>
  <tr>
    <td valign="top" width="33%"><img src="docs/images/readme/icons/zenz.svg" alt="" width="32"> <b>Mac の中の AI で日本語変換</b><br>Mozc が言葉を探し、Zenz モデルが文脈で選びます。志望動機なら「貴社」、鉄道の話なら「汽車」。</td>
    <td valign="top" width="33%"><img src="docs/images/readme/icons/english.svg" alt="" width="32"> <b>英語モード</b><br>入力中は補完とスペル修正、スペースのあとは次の単語の提案。自分で選ばない限り置き換えません。</td>
    <td valign="top" width="33%"><img src="docs/images/readme/icons/calendar.svg" alt="" width="32"> <b>便利な候補</b><br>「date」「time」「arrow」や <code>12*3=</code> で、今日の日付、時刻、→、36 を出します。</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/readme/icons/toggle.svg" alt="" width="32"> <b>2 回押しで切り替え</b><br>英数キー 2 回で英語の候補をオン・オフ。かなキー 2 回でライブ変換をオフ・オン。</td>
    <td valign="top"><img src="docs/images/readme/icons/book.svg" alt="" width="32"> <b>自分の言葉を登録</b><br>ユーザー辞書と辞書ツールで、名前や専門用語を登録したり、単語リストをまとめて取り込んだり。</td>
    <td valign="top"><img src="docs/images/readme/icons/appearance.svg" alt="" width="32"> <b>Material 3 の外観</b><br>ライト・ダーク・自動、3 つのサイズ、5 つの基本色、角丸、不透明度。プレビューを見ながら変更できます。</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/readme/icons/usage.svg" alt="" width="32"> <b>用例パネルと AI ラベル</b><br>候補の横に意味と例文。AI ラベルは、モデルが選んだ候補の目印です。</td>
    <td valign="top"><img src="docs/images/readme/icons/privacy.svg" alt="" width="32"> <b>プライバシー重視</b><br>入力中は通信しません。英単語の学習とタイピングログはオプトインで、どちらも暗号化して保存します。</td>
    <td valign="top"><img src="docs/images/readme/icons/layers.svg" alt="" width="32"> <b>大きな内蔵辞書</b><br>UT 辞書（SudachiDict、人名、地名）とニコニコ・pixiv 由来のネット用語。Wikipedia と NEologd は任意で追加。</td>
  </tr>
</table>

各機能の詳しい説明と設計は **[docs/features.ja.md](docs/features.ja.md)** にまとめています。

## すぐに使う

### パッケージをインストールする

Apple シリコン搭載の Mac と macOS 12 以降が必要です（開発と確認は macOS 26 で行っています）。パッケージの大きさは、2 つの AI モデルを含めて約 280 MB です。配布用のパッケージはまだ公開していないので、先に[ソースからビルド](#ソースからビルドする)してください。

1. Finder で `.pkg` を**開きます**。署名していないため、初回は macOS にブロックされます。
2. 「システム設定」>「プライバシーとセキュリティ」で**許可し**（「このまま開く」）、インストーラを実行します。
3. いったん**ログアウトしてから再度ログイン**します。
4. 「システム設定」>「キーボード」>「入力ソース」で、**ひらがな (Oshiruko)** と **英数 (Oshiruko)** を**追加**します。

> [!IMPORTANT]
> **Oshiruko は Mozc および Mozkey を置き換えます。** バンドル ID、インストール先、プロファイルフォルダが同じため、Mozc や Mozkey と共存させることはできません。`~/Library/Application Support/Mozc` にある設定、履歴、ユーザー辞書は引き継がれます。

### ソースからビルドする

Xcode 16 以降（Command Line Tools だけでは足りません）、Bazelisk、CMake、Python 3.12 以降と、約 15 GB のディスク空き容量が必要です。

```sh
git clone https://github.com/S3nc0/oshiruko.git
cd oshiruko
```

続きは **[docs/build_oshiruko_macos.md](docs/build_oshiruko_macos.md)** の手順に従ってください。辞書、Qt、Zenz ランタイム、英語モデルを準備して `src/bazel-bin/mac/Mozc.pkg` をビルドする方法と、インストール・アンインストールの方法を説明しています。

## キー操作

どちらのモードでも同じキーを使います。何が起きるかはモードによって変わります。

| キー | English (A) | 日本語 (あ) |
| --- | --- | --- |
| 英数 2 回 | 英語の候補をオン・オフ | 「A」に切り替え、英語の候補をオン・オフ。日本語の入力中は半角にしてから確定するだけで、設定は変わりません |
| かな 2 回 | 「あ」に切り替え、ライブ変換をオフ・オン | ライブ変換をオフ・オン。文字を選択しているときは再変換 |
| Tab / ↓ | リストの先頭（入力したままの単語）に移る | 予測候補を開く（↓ はサジェストが出ているとき） |
| 1〜9 | Tab または ↓ でリストに移ったあと、その行を選ぶ | リストの候補を選ぶ |
| スペース | 入力したとおりに確定し、スペースを入れる | 変換。もう一度押すと次の候補 |
| Enter | 選択中の行を確定。選択がなければ単語を確定し、Enter をアプリに送る | 確定 |
| Ctrl+Backspace | 入力中の単語があれば先に確定し、通常どおりアプリに送る | 直前の確定を取り消す（Undo） |

詳細：[英語モードのキー](docs/design/english-mode.md#keys)、[英数キー 2 回](docs/english_settings.md#shortcut-press-英数-twice)、[かなキー 2 回](docs/configurations.md#live-conversion-press-かな-twice-macos)

## プライバシー

- 変換も AI の処理も Mac 上で実行します。入力中にネットワーク通信は行いません。
- 英語の入力内容は記録しません。「A」では、すべてのキーが Mac 上の変換プロセスに送られ、メモリ上でのみ扱われます。ただし、パスワード欄、Secure Event Input の作動中、一覧に登録したアプリ、設定がオフのときは送られません。次の単語の提案では、Mac 上のモデルがカーソルの前の最大 128 文字を読み取ります。Zenz と同じフィルターを通し（URL、メールアドレス、パス、桁数の多い数字があれば提案しません）、メモリ上でのみ扱います。シークレットモードやプライベート入力では読み取りません。英単語の学習は、自分で有効にするまで行いません。有効にした場合も、単語とその使用回数だけを Mac 上の暗号化したファイルに保存し、シークレットモード中の入力やパスワード欄の内容は学習しません。履歴を消去すると、このファイルも削除されます（[詳細](docs/design/english-mode.md#passwords-incognito-recording)）。
- タイピングログは、自分で有効にするまで記録されません。ログは Mac 上にのみ保存し、シークレットモード中の入力、パスワード欄、メールアドレス、桁数の多い数字、英数字・記号だけの文字列は記録しません。正確な条件と制限は[ガイド](docs/typing_logger.md)に記載しています。
- 記録した単語をあとで消して打ち直したり再変換したりすると、タイピングログはそれをキー操作だけから判断して、元の記録を学習から外します。アプリ内の文章を読むことはなく、新たに保存するものもありません。詳しくは[ガイド](docs/typing_logger.md#later-fixes)をご覧ください。
- タイピングログは 1 行ずつ暗号化してから書き込みます（AES-256 と HMAC-SHA256 による改ざん検出）。鍵はランダムに作り、この Mac のログインキーチェーンに保存します（iCloud には同期しません）。パッケージを更新するたびに新しい鍵を作ります。学習用に読み出すときは小さな読み出しツールを使い、macOS がそのツールに鍵の使用を許可するか尋ねてきます（1 回の実行につき鍵ごとに 1 回まで）。キーチェーンの鍵を削除すると、ログは二度と読めなくなります。FileVault とは別の仕組みなので、FileVault も引き続き有効にしておくことをおすすめします。詳しくは[ガイド](docs/typing_logger.md#encryption)をご覧ください。
- Colab に送信するのはクリーニング済みの学習ペア（`train.jsonl` と `check.jsonl`）だけで、生のログや自分の文章フォルダは送信しません。`.gguf` をダウンロードしたら、Drive から削除してください。
- 生成した辞書、モデル、ログ、自分の文章データを GitHub にプッシュすることはありません。

## モデル

| モデル | サイズ | 役割 |
| --- | --- | --- |
| zenz-v3.2-small | 95M | 普段使う日本語モデル（利用可能） |
| zenz-v3.1-small（ファインチューニング A） | 90M | 量子化前の重みを使い、自分の文章で学習（予定） |
| zenz-v3.2-small（ファインチューニング B） | 95M | GGUF から展開した重みを使い、自分の文章で学習（予定） |
| SmolLM2-135M | 135M | 英語の次の単語を提案（利用可能。360M も試しましたが、サイズに見合う差はありませんでした） |

学習は [tools/ai/colab/finetune_zenz.ipynb](tools/ai/colab/finetune_zenz.ipynb) を使って Google Colab で行います（[ガイド](docs/fine_tune_colab.md)）。Mac ではモデルを動かすだけです。本格的な学習と、自分の文章を使った 3 つの日本語モデルの比較は今後の予定です。

## 開発状況とロードマップ

- [x] 計画、データソース、ライセンスの整理
- [x] Material 3 グリーンのデザイン（候補ウィンドウ、設定画面、デザイントークン）
- [x] オプトインのタイピングログ機能
- [x] **A** · Mozkey のフォーク、ビルド、Oshiruko への名称変更、テストのベースライン作成
- [x] **B** · 英語エンジン、Material 3 の描画処理、UT 辞書、学習データ用ツール
- [ ] **C** · AI による次の単語の提案、設定画面、Colab でのファインチューニング
- [ ] **D** · モデルの比較、レビュー、自分の Mac への初回リリース

## 技術スタック

| 部分 | 使っているもの |
| --- | --- |
| 変換エンジン | Mozc（C++）と、Mozkey の Zenz 連携 |
| macOS 側 | Objective-C++、Input Method Kit、候補ウィンドウと用例パネルは AppKit |
| 設定画面と辞書ツール | Qt 6.9 |
| Mac 上の AI | アプリに同梱した llama.cpp ランタイム、Zenz v3.2-small（GGUF Q5_K_M）、SmolLM2-135M（GGUF Q8_0） |
| 英語モード | SymSpell 方式の補完・スペル修正（独自実装）、便利な候補、Mozc の計算機能 |
| ビルドとテスト | Bazel（Bazelisk 経由）、Qt のビルドに CMake、Python のツール、GoogleTest |
| データと学習 | merge-ut-dictionaries、Python スクリプト、Google Colab のノートブック |

## ディレクトリ構成

```text
oshiruko/
├── assets/logo/    ドット絵のロゴ（48、192、384 px）と、ロゴやアプリアイコンを描画するスクリプト
├── docs/           ビルド手順、機能の詳細と、Mozc・Mozkey に付属していたドキュメント
│   ├── images/     README のバナー、バッジ、アイコン、スクリーンショット
│   └── upstream/   Mozkey の README
├── src/            入力システム本体（Mozc + Mozkey のコード、Bazel ワークスペース）
│   ├── english/    英語モード（補完、スペル修正、キー処理）
│   ├── gui/        設定、辞書ツールなどのダイアログ
│   ├── mac/        macOS アプリ、インストーラー、アンインストーラー、Zenz ランタイム
│   └── renderer/   候補ウィンドウ
├── tools/          辞書の準備、学習ペアの作成、Colab でのファインチューニングとスコアリング、リリースとランタイムのチェック
└── CHANGELOG.md    このフォークの変更履歴
```

`src/` 内のファイル名、バンドル ID、インストール先は、アップストリームの更新を取り込みやすいように、Mozc の名前のままにしています。

**メンテナー向け：** [変更履歴](CHANGELOG.md) · [機能の詳細](docs/features.ja.md) · [ビルド手順](docs/build_oshiruko_macos.md) · [テスト](docs/test_oshiruko_macos.md) · [外観](docs/oshiruko_appearance.md) · [英語の設定](docs/english_settings.md) · [辞書](docs/dictionaries.md) · [タイピングログ](docs/typing_logger.md) · [Colab でのファインチューニング](docs/fine_tune_colab.md)

この README（英語版・日本語版）、変更履歴、ドキュメントは、変更がマージされるたびに更新します。

## クレジット

Oshiruko は以下のプロジェクトを基盤としています。「予定」と記載したものは、まだコードで使用していません。macOS パッケージに含まれるものの一覧と、すべての著作権表示・ライセンス本文は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) にあります。アプリでは **Oshiruko について → ライセンス** から表示できます。ライセンスについての判断とリリース時のチェックリストは [docs/release_licences.md](docs/release_licences.md) にまとめています。公開用のパッケージには mozcdic-ut-jawiki と mozcdic-ut-neologd の辞書を含めません。`tools/dictionary/prepare_oshiruko_ut.sh` でこれらを加えたビルドは個人利用に限ります。

| プロジェクト | 用途 | ライセンス |
| --- | --- | --- |
| [Mozc](https://github.com/google/mozc) | 変換エンジン | BSD-3-Clause（コード） |
| [Mozkey](https://github.com/koyasi777/mozkey) | macOS で動作する Mozc + Zenz、このフォークのベース（[Mozkey の README](docs/upstream/README.mozkey.md)） | Mozc の LICENSE（BSD-3-Clause） |
| [Qt](https://www.qt.io/) 6.9.1（qtbase） | 設定、Oshiruko について、辞書の各ウィンドウ（共有フレームワークとして同梱） | LGPL-3.0 |
| [llama.cpp](https://github.com/ggml-org/llama.cpp) | モデルの実行（`llama-server`） | MIT |
| [Abseil](https://github.com/abseil/abseil-cpp)、[Protocol Buffers](https://github.com/protocolbuffers/protobuf) | IME にリンクしているライブラリ | Apache 2.0、BSD-3-Clause |
| [merge-ut-dictionaries](https://github.com/utuhiro78/merge-ut-dictionaries) | UT 辞書 | Apache 2.0（コード）、複数のライセンス（データ）。各ソースは THIRD_PARTY_NOTICES.md に記載 |
| [Zenz](https://huggingface.co/Miwa-Keita/zenz-v3.2-small-gguf) | 日本語 AI モデル | モデルカード: Apache 2.0。ベースモデル [gpt2-small-japanese-char](https://huggingface.co/ku-nlp/gpt2-small-japanese-char): CC BY-SA 4.0（未解決。作者への問い合わせ文を作成済み） |
| [SymSpell](https://github.com/wolfgarbe/symspell) | 英語の補完とスペル修正の単語リストとアルゴリズム | MIT。単語リストは CC BY 3.0 と SCOWL の表示も必要 |
| [SmolLM2](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) | 英語の次の単語を提案するモデル | Apache 2.0 |
| [Codixel](https://github.com/mankidev/codixel) | ドット絵のロゴを描いたツール（同梱なし） | MIT |
| [material-color-utilities](https://github.com/material-foundation/material-color-utilities) | Material 3 カラースキームを求めたツール（同梱なし） | Apache 2.0 |

英語の単語リストには、SCOWL を通じて UK Advanced Cryptics Dictionary（UKACD）の単語が含まれています。UKACD の著作権表示: **Copyright (c) J Ross Beresford 1993-1999. All Rights Reserved.** 条件の全文は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md#symspell-english-word-list-google-books-ngram-scowl) とアプリ内のライセンスファイルにあります。

同梱している辞書とその条件は [docs/dictionaries.md](docs/dictionaries.md)、サードパーティーの表示は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) にまとめています。

## ライセンス

Oshiruko 独自のコードは BSD 3-Clause License です。条文は [LICENSE-OSHIRUKO](LICENSE-OSHIRUKO) にあります。Oshiruko で追加したファイルには、そのことをヘッダー（`Copyright 2026 Oshiruko contributors`、`SPDX-License-Identifier: BSD-3-Clause`）に記載しています。Mozc と Mozkey から引き継いだコードにはアップストリームの [LICENSE](LICENSE)（Mozc の BSD-3-Clause の条文と辞書の条件）が適用され、サードパーティーの部分にはそれぞれの条件が適用されます。一覧は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) にあります。

<p align="center"><sub>お汁粉はあたたかいうちにどうぞ</sub></p>
