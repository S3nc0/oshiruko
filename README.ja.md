<div align="center">

<img src="assets/logo/oshiruko-logo-192.png" width="192" height="192" alt="Oshiruko のロゴ：焼き餅入りのお汁粉のドット絵">

# Oshiruko

### お汁粉 · あたたかくてプライベートな、macOS 用の日本語＋英語入力システム

**Mozc + UT 辞書**の語彙力と、**ローカルの Zenz モデル**による文脈理解をひとつに。**Material 3** のグリーンなウィンドウでどうぞ。<br>
すべて Mac の中で動きます。入力した内容が外に出ることはありません。

[English](README.md) · **日本語**

![macOS](https://img.shields.io/badge/macOS-Apple%20Silicon-1a1c19?style=flat-square&logo=apple&logoColor=white)
![Status](https://img.shields.io/badge/status-in%20development-78dc77?style=flat-square)
![AI](https://img.shields.io/badge/AI-on--device-006e1c?style=flat-square)
![UI](https://img.shields.io/badge/UI-Material%203-bcebf0?style=flat-square)

</div>

---

## Oshiruko とは

Google 日本語入力は変換が賢いけれど、見た目は変えられません。Apple の日本語入力は見た目がきれいでも、珍しい言葉に弱い。Oshiruko は両方のいいところを取り入れて、自分好みに育てる入力システムです。「予定」と書いたものは、まだコードに入っていません。

- **語彙が多い**：Mozc に UT 辞書（SudachiDict、人名、地名）とネット用語を追加。Wikipedia と NEologd の語は予定。
- **文脈を読む**：小さな AI モデルが、就活メールなら「貴社」、鉄道の話なら「汽車」を選びます。
- **あなたの文章を学ぶ**（予定）：自分のレポートや小説で追加学習し、スコアが上がったときだけ採用。
- **見た目を選べる**：Material 3 の候補ウィンドウ。ライト・ダーク・好きな色に対応（[詳細](docs/oshiruko_appearance.md)、英語）。新しい項目の設定画面は予定。
- **英語も打てる**（予定）：単語の補完、スペル修正、次の単語の提案を同じウィンドウで。

> 名前の由来：お汁粉は、お餅の入った甘い小豆のスープ。ぜんざいの親戚です。中で動く AI 変換システムの名前が Zenzai（ぜんざい）なので、Oshiruko はそれを盛るお椀、というわけです。

## 機能

| | 日本語モード（あ）：動作中 | 英語モード（A）：予定 |
| --- | --- | --- |
| **エンジン** | Mozc + UT 辞書 + ユーザー辞書 | SymSpell の単語リスト（82,765 語）+ 自分の単語 |
| **AI** | Zenz v3.2-small が文脈で選択（追加学習版は予定） | SmolLM2 が次の単語を提案 |
| **選ぶのはあなた** | 数字キー、矢印、Tab、Enter | スペースは入力したとおりに確定。勝手に置き換えません |
| **速さ** | まず通常の変換結果を表示し、AI の補正はあとから反映 | 補完は 10 ms 以内 |

**ほかに使える機能：** 用例パネル、変換状態の表示、候補ウィンドウの角の丸みと不透明度の調整。

**ほかに予定している機能：** AI が選んだ候補の「AI」ラベル（描画はできますが、該当する候補に印を付ける処理がまだありません）、設定画面での 5 つの基本色の選択、学習用のタイピングログ（オプトイン）。

## しくみ

完成形の図です。いま動くのは「あ」の流れで、文字の確定まで。「A」の流れとタイピングログは予定です。

```mermaid
flowchart LR
    K[キー入力] --> M{モード}
    M -->|あ| J[Mozc エンジン<br/>UT + ユーザー辞書]
    J --> Z[Zenz モデル<br/>文脈で選択]
    M -->|A| E[SymSpell<br/>補完 + スペル修正]
    E --> S[SmolLM2<br/>次の単語・非同期]
    Z --> W[候補ウィンドウ<br/>Material 3 グリーン]
    S --> W
    W --> T[確定した文字]
    T -. オプトイン・ローカル .-> L[(タイピングログ)]
    L -. Colab で追加学習 .-> Z
```

## モデル

| モデル | サイズ | 役割 |
| --- | --- | --- |
| zenz-v3.2-small | 95M | 毎日使う日本語モデル（動作中） |
| zenz-v3.1-small（追加学習 A） | 90M | 元の重みから、あなたの文章で学習（予定） |
| zenz-v3.2-small（追加学習 B） | 95M | GGUF を展開して、あなたの文章で学習（予定） |
| SmolLM2-135M / 360M | 135M / 360M | 英語の次の単語の提案（予定） |

学習は Google Colab で行う予定で、Mac はモデルを動かすだけです。あなた自身の文でテストして、3 つのうち一番成績のよい日本語モデルを選びます。

## 進み具合とロードマップ

- [x] 計画、データ、ライセンスの整理
- [x] Material 3 グリーンのデザイン（候補ウィンドウ、設定画面、カラートークン）
- [x] オプトインのタイピングログ（コードは完成、未コンパイル）
- [x] **A** · Mozkey をフォークしてビルド、Oshiruko に名前変更、基準テスト
- [ ] **B** · 英語エンジン、M3 の描画、UT 辞書、学習データの道具
- [ ] **C** · AI による次の単語、設定画面、Colab での追加学習
- [ ] **D** · モデル比較、レビュー、Mac への最初のリリース

## はじめかた

**必要なもの：** Apple シリコンの Mac（M5 MacBook Air 向けに設計）、Xcode 16 以上、Bazelisk、CMake、Python 3.12 以上、約 15 GB の空き容量。

1. このリポジトリをクローン。
2. [docs/build_oshiruko_macos.md](docs/build_oshiruko_macos.md) の手順でパッケージをビルド。辞書と Zenz モデルの準備もここにあります。
3. `Mozc.pkg` をインストールし、ログアウトしてログインし直す。
4. 「システム設定」>「キーボード」>「入力ソース」で **ひらがな (Oshiruko)** と **英数 (Oshiruko)** を追加。

> **Oshiruko は Mozc や Mozkey を置き換えます。** バンドル ID、インストール先、プロファイルフォルダが同じなので、並べてインストールすることはできません。`~/Library/Application Support/Mozc` にある設定、履歴、ユーザー辞書はそのまま引き継がれます。

この README（英語・日本語）、[変更履歴](CHANGELOG.md)、ドキュメントは、作業がマージされるたびに更新します。

## フォルダ構成

```text
oshiruko/
├── assets/logo/    ドット絵のロゴ（48・192・384 px）と、ロゴやアプリアイコンを描くスクリプト
├── docs/           ビルド手順と、Mozc・Mozkey から引き継いだドキュメント
│   └── upstream/   Mozkey 本来の README
├── src/            入力システム本体（Mozc + Mozkey のコード、Bazel ワークスペース）
│   ├── gui/        設定、辞書ツールなどのダイアログ
│   ├── mac/        macOS 用アプリ、インストーラー、アンインストーラー、Zenz ランタイム
│   └── renderer/   候補ウィンドウ
├── tools/          辞書の準備、学習ペア作成と採点、リリースとランタイムの検査
└── CHANGELOG.md    フォークの変更履歴
```

`src/` の中のファイル名、バンドル ID、インストール先は Mozc の名前のままです。本家の更新を取り込みやすくするためです。

## プライバシー

- 変換も AI も Mac の中で動きます。入力中にネットへ通信しません。
- 予定：タイピングログは自分でオンにするまで動かず、Mac の外に出ず、シークレットモード、メールアドレス、長い数字、パスワードは記録しません。
- 予定：Colab に送るのは整えた学習ペアだけ。生のログや自分の文章フォルダは送りません。
- 生成した辞書、モデル、ログ、文章データは GitHub に上げません。

## クレジットとライセンス

Oshiruko は次のプロジェクトの上に成り立っています（「予定」のものは、まだコードで使っていません）。ビルドした IME、辞書、モデルは個人利用のみです。

| プロジェクト | 用途 | ライセンス |
| --- | --- | --- |
| [Mozc](https://github.com/google/mozc) | 変換エンジン | BSD-3-Clause（コード） |
| [Mozkey](https://github.com/koyasi777/mozkey) | macOS 版 Mozc + Zenz、フォークの元（[Mozkey の README](docs/upstream/README.mozkey.md)） | リポジトリの LICENSE を参照 |
| [merge-ut-dictionaries](https://github.com/utuhiro78/merge-ut-dictionaries) | UT 辞書 | Apache 2.0（コード）、データは混在 |
| [Zenz](https://huggingface.co/Miwa-Keita) | 日本語 AI モデル | CC BY-SA 4.0 |
| [SymSpell](https://github.com/wolfgarbe/symspell) | 英語の補完とスペル修正（予定） | MIT |
| [SmolLM2](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) | 英語の次の単語モデル（予定） | Apache 2.0 |
| [Codixel](https://github.com/mankidev/codixel) | ドット絵のロゴ | MIT |
| [material-color-utilities](https://github.com/material-foundation/material-color-utilities) | M3 の配色の生成に使用 | Apache 2.0 |

このフォークは、本家の [LICENSE](LICENSE) と [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) をそのまま引き継いでいます。Oshiruko で独自に追加した部分のライセンスは、まだ決まっていません。

<div align="center"><sub>お汁粉はあたたかいうちにどうぞ</sub></div>
