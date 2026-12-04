<div align="center">

<img src="assets/logo/oshiruko-logo-192.png" width="192" height="192" alt="Oshiruko のロゴ：焼き餅が入ったお汁粉のお椀のドット絵">

# Oshiruko

### お汁粉 · あたたかみがあり、プライバシーを守る日本語・英語入力システム（macOS 向け）

**Mozc + UT 辞書**の語彙力と、**ローカルで動く Zenz モデル**の文脈理解を、**Material 3** グリーンのウィンドウで。<br>
すべて Mac 上で動作します。入力した内容が外部に送信されることはありません。

[English](README.md) · **日本語**

![macOS](https://img.shields.io/badge/macOS-Apple%20Silicon-1a1c19?style=flat-square&logo=apple&logoColor=white)
![Status](https://img.shields.io/badge/status-in%20development-78dc77?style=flat-square)
![AI](https://img.shields.io/badge/AI-on--device-006e1c?style=flat-square)
![UI](https://img.shields.io/badge/UI-Material%203-bcebf0?style=flat-square)

</div>

---

## Oshiruko を作る理由

Google 日本語入力は変換精度が高い一方で、外観を変更できません。Apple の日本語入力は見た目が整っていますが、珍しい単語にはあまり対応していません。Oshiruko は両方の長所を取り入れ、自分好みにカスタマイズできる入力システムです。「予定」と記載した項目は、まだコードに含まれていません。

- **豊富な語彙**：Mozc に UT 辞書（SudachiDict、人名、地名）とネットスラングを加えています。Wikipedia と NEologd の語彙は、ビルド時に任意で追加できます（[詳細](docs/dictionaries.md)）。
- **文脈を理解**：小型の AI モデルが、就職活動のメールでは「貴社」、鉄道の話では「汽車」を選びます。
- **自分の文章を学習**（予定）：自分のレポートや小説でファインチューニングし、スコアが向上した場合のみ採用します。
- **好みの外観**：Material 3 の候補ウィンドウを、ライト、ダーク、または好みの配色で使えます。設定の「外観」では、プレビューを見ながら基本色（5 色）、角丸、不透明度を変更できます（[詳細](docs/oshiruko_appearance.md)）。
- **英語入力にも対応**：単語の補完とスペル修正を同じウィンドウで利用できます。単語を入力するたびに、小さな AI モデルが次の単語を提案します。

> 名前の由来：「お汁粉」は小豆を甘く煮た汁に餅を入れたもので、「ぜんざい」の仲間です。内部で使っている AI 変換システムの名前が Zenzai なので、Oshiruko はそれをよそうお椀にあたります。

## 機能

| | 日本語モード（あ）：利用可能 | 英語モード（A）：利用可能 |
| --- | --- | --- |
| **エンジン** | Mozc + UT 辞書 + ユーザー辞書 | SymSpell の単語リスト（82,834 語）+ 自分で登録した単語 |
| **AI** | Zenz v3.2-small が文脈に合わせて候補を選択（自分の文章でファインチューニングしたモデルは予定） | SmolLM2-135M が、スペースや句読点のあとに次の単語を最大 3 つ提案（入力は遅くなりません） |
| **候補の選択** | 数字キー、矢印キー、Tab、Enter | スペースキーで入力どおりに確定（自動置換なし） |
| **速度** | 通常の変換結果を先に表示し、AI による補正を後から反映 | 補完は 10 ms 未満 |

**英語モード**は、「A」の直接入力に代わるものです。単語を確定するまで文字に下線が付き、Tab または ↓ で候補リストに移ります。ターミナル、VS Code、Xcode では、初期設定で直接入力のままです。設定 `english_suggestions` をオフにすると、すべてのアプリで英語モードが無効になります。よく使う単語を先に表示することもできます（`english_learn_words`、初期設定はオフ）。これらの設定と、直接入力のままにするアプリの一覧は、設定の「英語」タブで変更できます（[詳細](docs/english_settings.md)）。単語リストの準備は、任意のビルド手順です（[詳細](docs/build_oshiruko_macos.md)）。

**次の単語の提案**は、スペースや句読点のあとに AI ラベル付きで表示されます。モデルはバックグラウンドで答えるため、キー入力が遅くなることはありません。答えが届く前に文字が変わった場合、その答えは使いません。Tab または ↓ でリストに移り、Enter、数字キー、クリックで単語を入力します。それ以外のキーは、リストがないときとまったく同じように動きます。提案できるのは、モデルの 1 トークンで表せる単語だけです。モデルは任意のスクリプトで作成します（[詳細](src/mac/installer/zenz_runtime/README.md#english-next-word-model)）。

**このほかに利用できる機能**：用例パネル、変換状態の表示、候補ウィンドウの角丸と不透明度の調整、学習用の[タイピングログ](docs/typing_logger.md)（オプトイン）。

**「AI」ラベル**は、英語の次の単語の提案と、日本語で Zenz が選んだ候補に表示されます。Zenz は選んだ文字列を入力中の文字に表示します。スペースで候補を開くと、同じ文字列の行にラベルが付きます。スペースで通常の変換に戻したあとも同じです。文節が複数あるときは、Zenz に渡した通常の変換の文節に沿って一度だけ分け、選択中の文節に当たる部分だけをマークします。その部分を正確に決められないとき（文節の長さを変えたときなど）は何もマークしません。候補を移動してもラベルは動きません。候補にない文字列には行がないため、ラベルも付きません。候補の内容と順番は変わりません。選んだ文字列は確定、取り消し、読みの変更、Zenz の再実行、入力欄の移動まで、メモリにだけ保持します。シークレットモードでは保持しません。外観ページのスイッチ「AI が選んだ候補にラベルを付ける」でラベルを隠せます。

## 仕組み

以下は全体の設計です。現在は、「あ」の経路、SmolLM2 による次の単語の提案を含む「A」の経路全体、タイピングログが動作します。予定として残っているのは、Colab での学習の実行だけです。

```mermaid
flowchart LR
    K[キー入力] --> M{モード}
    M -->|あ| J[Mozc エンジン<br/>UT 辞書 + ユーザー辞書]
    J --> Z[Zenz モデル<br/>文脈に合わせて候補を選択]
    M -->|A| E[SymSpell<br/>補完 + スペル修正]
    E --> S[SmolLM2<br/>次の単語（非同期）]
    Z --> W[候補ウィンドウ<br/>Material 3 グリーン]
    S --> W
    W --> T[確定した文字列]
    T -. オプトイン・ローカル保存 .-> L[(タイピングログ)]
    L -. Colab でファインチューニング .-> Z
```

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

## 導入方法

**必要な環境**：Apple シリコン搭載の Mac（M5 MacBook Air 向けに開発）、Xcode 16 以降、Bazelisk、CMake、Python 3.12 以降、約 15 GB のディスク空き容量。

1. このリポジトリをクローンします。
2. [docs/build_oshiruko_macos.md](docs/build_oshiruko_macos.md) の手順に従ってパッケージをビルドします。辞書と Zenz モデルの準備についても説明しています。
3. `Mozc.pkg` をインストールし、いったんログアウトしてから再度ログインします。
4. 「システム設定」>「キーボード」>「入力ソース」で、**ひらがな (Oshiruko)** と **英数 (Oshiruko)** を追加します。

> **Oshiruko は Mozc および Mozkey を置き換えます。** バンドル ID、インストール先、プロファイルフォルダが同じため、Mozc や Mozkey と共存させることはできません。`~/Library/Application Support/Mozc` にある設定、履歴、ユーザー辞書は引き継がれます。

この README（英語版・日本語版）、[変更履歴](CHANGELOG.md)、ドキュメントは、変更がマージされるたびに更新します。

## ディレクトリ構成

```text
oshiruko/
├── assets/logo/    ドット絵のロゴ（48、192、384 px）と、ロゴやアプリアイコンを描画するスクリプト
├── docs/           ビルド手順と、Mozc・Mozkey に付属していたドキュメント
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

## プライバシー

- 変換も AI の処理も Mac 上で実行します。入力中にネットワーク通信は行いません。
- 英語の入力内容は記録しません。「A」では、すべてのキーが Mac 上の変換プロセスに送られ、メモリ上でのみ扱われます。ただし、パスワード欄、Secure Event Input の作動中、一覧に登録したアプリ、設定がオフのときは送られません。次の単語の提案では、Mac 上のモデルがカーソルの前の最大 128 文字を読み取ります。Zenz と同じフィルターを通し（URL、メールアドレス、パス、桁数の多い数字があれば提案しません）、メモリ上でのみ扱います。シークレットモードやプライベート入力では読み取りません。英単語の学習は、自分で有効にするまで行いません。有効にした場合も、単語とその使用回数だけを Mac 上の暗号化したファイルに保存し、シークレットモード中の入力やパスワード欄の内容は学習しません。履歴を消去すると、このファイルも削除されます。
- タイピングログは、自分で有効にするまで記録されません。ログは Mac 上にのみ保存し、シークレットモード中の入力、パスワード欄、メールアドレス、桁数の多い数字、英数字・記号だけの文字列は記録しません。正確な条件と制限は[ガイド](docs/typing_logger.md)に記載しています。
- Colab に送信するのはクリーニング済みの学習ペア（`train.jsonl` と `check.jsonl`）だけで、生のログや自分の文章フォルダは送信しません。`.gguf` をダウンロードしたら、Drive から削除してください。
- 生成した辞書、モデル、ログ、自分の文章データを GitHub にプッシュすることはありません。

## クレジットとライセンス

Oshiruko は以下のプロジェクトを基盤としています。「予定」と記載したものは、まだコードで使用していません。ビルドした IME、辞書、モデルは個人利用に限ります。

| プロジェクト | 用途 | ライセンス |
| --- | --- | --- |
| [Mozc](https://github.com/google/mozc) | 変換エンジン | BSD-3-Clause（コード） |
| [Mozkey](https://github.com/koyasi777/mozkey) | macOS で動作する Mozc + Zenz、このフォークのベース（[Mozkey の README](docs/upstream/README.mozkey.md)） | Mozkey の LICENSE を参照 |
| [merge-ut-dictionaries](https://github.com/utuhiro78/merge-ut-dictionaries) | UT 辞書 | Apache 2.0（コード）、複数のライセンス（データ） |
| [Zenz](https://huggingface.co/Miwa-Keita) | 日本語 AI モデル | CC BY-SA 4.0 |
| [SymSpell](https://github.com/wolfgarbe/symspell) | 英語の補完とスペル修正の単語リストとアルゴリズム | MIT |
| [SmolLM2](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) | 英語の次の単語を提案するモデル | Apache 2.0 |
| [Codixel](https://github.com/mankidev/codixel) | ドット絵のロゴ | MIT |
| [material-color-utilities](https://github.com/material-foundation/material-color-utilities) | Material 3 カラースキームの生成 | Apache 2.0 |

このフォークは、アップストリームの [LICENSE](LICENSE) と [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を引き継いでいます。Oshiruko で独自に追加した部分のライセンスは、まだ決まっていません。

<div align="center"><sub>お汁粉はあたたかいうちにどうぞ</sub></div>
