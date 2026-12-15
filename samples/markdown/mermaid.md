---
title: mermaid の図をブラウザなしで組む
paper: A4
size: 10.5
numbering: false
# mermaid: {theme: neutral, font_scale: 0.9}   # handler: none ならコードのまま出す
---

# flowchart

```` ```mermaid ```` の fence は図として組む。解析と層状配置（閉路除去・層割り当て・交差削減・座標決め）は
jtypeset が自前で行い、ノードの大きさは文字をシェイパで測って決める。ブラウザも JavaScript も使わない。

```mermaid
flowchart TD
    A[原稿を書く] --> B{レビュー}
    B -->|OK| C([入稿])
    B -->|直し| D(修正する)
    D --> B
    C --> E[(データベース)]
    C -.-> F((完了))
    E ==> F
```

左から右へ流す図。線の種類（点線・太線・丸・バツ・両向き）とノードの形を一通り使う。

```mermaid
graph LR
    in[入力] --> parse[[解析]] --> layout{{層状配置}} --> draw[/描画/]
    layout --o cache>キャッシュ]
    draw --x err[失敗]
    draw <--> out[\PDF / SVG / PNG\]
```

`subgraph` は枠で囲む（入れ子もできる）。subgraph の id を線の端に書くと、線は枠で止まる。

```mermaid
flowchart LR
    md[Markdown] --> parse
    subgraph core [jtypeset]
        parse[解析] --> layout[組版]
        subgraph mm [mermaid ハンドラ]
            mp[[解析]] --> ml{{層状配置}} --> draw[描く]
        end
        layout --> mp
        draw --> dl[(表示リスト)]
        layout --> dl
    end
    subgraph out [出力]
        pdf[PDF]
        svg[SVG]
        png[PNG]
    end
    dl --> pdf & svg & png
    core -.->|同じ絵| out
```

# sequenceDiagram

```mermaid
sequenceDiagram
    autonumber
    actor U as 利用者
    participant V as ビューワー
    participant T as jtypeset
    U->>V: Markdown を開く
    V->>+T: 組版を依頼
    loop 図ごと
        T->>T: mermaid を組む
    end
    Note right of T: ブラウザは使わない
    alt 成功
        T-->>V: ページ（表示リスト）
    else 失敗
        T--xV: エラー
    end
    deactivate T
    V-)U: 表示
```

# 円グラフ

```mermaid
pie showData
    title ペット
    "犬" : 386
    "猫" : 85
    "鳥" : 15
```

# 状態遷移図

```mermaid
stateDiagram-v2
    [*] --> 下書き
    下書き --> レビュー : 提出
    state レビュー {
        [*] --> 確認中
        確認中 --> 承認 : OK
        確認中 --> 差し戻し : NG
    }
    レビュー --> 下書き : 直し
    レビュー --> 入稿
    入稿 --> [*]
    note right of 入稿 : 版下を出す
```

# クラス図

```mermaid
classDiagram
    class Block {
        <<abstract>>
        +BlockStyle style
        +layout() Fragment
    }
    Block <|-- Paragraph
    Block <|-- Table
    Table "1" *-- "*" Cell : 持つ
    Paragraph ..> FontSet : 使う
```

# ER 図

```mermaid
erDiagram
    著者 ||--o{ 原稿 : 書く
    原稿 ||--|{ 章 : 含む
    原稿 {
        int 番号 PK
        string 題名
        int 著者 FK
    }
```

# ガントチャート

```mermaid
gantt
    title 刊行までの日程
    dateFormat YYYY-MM-DD
    axisFormat %m/%d
    section 原稿
    執筆 :done, w1, 2026-01-05, 10d
    推敲 :active, w2, after w1, 5d
    section 制作
    組版 :crit, after w2, 7d
    校正 :4d
    入稿 :milestone, 2026-02-06, 0d
```

# 対応していない図

未対応の図の種類（ここではユーザージャーニー）や構文エラーは、警告を出してコードのまま組む。

```mermaid
journey
    title 一日
    section 朝
      起きる: 3: 私
```
