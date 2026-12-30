# axx68k (X68000 ディスクイメージ用 Susie 64bit 書庫プラグイン)

X68000 の FDD / HDD イメージの中身を、一覧表示して展開する。ファイルの追加、上書き、削除、改名、移動、ディレクトリの作成もできる。
2HD のフロッピーイメージと、ハードディスクイメージ (HDF / HDS) は、新しく作ることもできる。

## 対応形式

| 拡張子 | 内容 |
|---|---|
| `xdf` | 2HD のベタイメージ |
| `dim` | DIM (2HD、2HS、2HC、2HDE、2HQ) |
| `d88` | D88 |
| `hdf` | SASI ハードディスク |
| `hds` | SCSI ハードディスク |

- ファイルシステムは Human68k (FAT12 / FAT16、18+3 文字の名前)。独自形式のゲームディスクは開けないか、中身が空になる。
- パーティションが複数あるときは、`part1`、`part2` … のディレクトリに分ける。
- Windows で使えない文字は `_` に置き換える。大文字小文字だけが違う同名の項目には `~2` を付ける。

## 導入

[Releases](https://github.com/x68k-xvi/axx68k/releases) の zip にある `axx68k.sph` を、Susie 64bit プラグインのフォルダに置いて、ソフトを起動し直す。
同じ zip の `imgtool.exe` は、コマンドラインのツール。プラグインとは別に、好きな場所に置いて使える。

イメージ内のサブディレクトリを扱うには、[NyanFi 改造版](https://github.com/x68k-xvi/NyanFi_x64s) の patch-16 以降が必要。書き込みには patch-17 以降が必要。NyanFi 改造版以外のソフトでは確認していない。

動作は保証しない。

## 書き込み

**イメージを直接書き換える。必ず複製を作ってから使うこと。** 書き込む前に、エミュレータは終了する。
イメージをメモリに読み込んでいるエミュレータは検出できず、書き戻されると変更が消える。

書き込みは Susie の仕様にないので、独自の export (`ArcWrite*W`) を使う。NyanFi 改造版では、書庫内へのコピーと移動、削除、改名、ディレクトリの作成、書庫からの移動ができる。
ほかの Susie 対応ソフトでは読み取りだけになる。コマンドラインの `imgtool` でも書き込める。

コマンドは [imgtool](#imgtool-コマンドライン) を参照。

- 書く前にファイルシステムを検査し、クラスタの重複などがある場合は書き込まない。
- 名前は Shift_JIS で主部 18 バイト、拡張子 3 バイトまで。`.` は 1 つまで。
- 読み取り専用の属性があるファイルは、上書き、削除、改名をしない。
- 移動は、同じパーティションの中だけ。
- DIM は、省略されていたトラックに書くと、そのトラックを挿入する。
- D88 は、書き込み禁止の場合と、セクタ構成が不規則な場合は書き込まない。

### 先頭 8 文字が同じ名前 (TwentyOne.x)

標準の Human68k は、主部の先頭 8 文字と拡張子しか区別しない。そのため、これが同じになる名前は追加しない。
`TwentyOne.x` を使う環境では、次の方法で追加できる。

- `imgtool` に `-21` を付ける。
- Susie プラグインの設定から開いたダイアログで「TwentyOne.x 対応」を有効にする。
- `axx68k.sph` と同じフォルダの `axx68k.ini` に指定する。

```ini
[UserSetting]
LongNames=1
```

## イメージの新規作成

次のイメージを作る。空のイメージと、システムを入れた起動ディスクを作れる。

- XDF / DIM / D88 の 2HD
- SASI の HDF: 10 - 40MB
- SCSI の HDS: 10 - 4096MB (4GB)

HDF と HDS のパーティションは 1 つ。容量は MB 単位の数値で指定する。4096MB の HDS は、ファイルの大きさが 4096MB、パーティションが 4095MB になる (FAT32 のドライブには作れない)。

SASI の装置は 10MB / 20MB / 40MB なので、これ以外の容量の HDF は、エミュレータによっては使えない。

システムは配布していない。起動できる Human68k のディスク (2HD) を用意して、取得元に指定する。

- 最小限: `HUMAN.SYS` と `COMMAND.X`
- すべてのファイル: 取得元のファイルとディレクトリ

同じ名前のファイルがある場合は作成しない。

HDF / HDS の起動コード (HDS は SCSI ドライバも) は、取得元ディスクの `BIN\FORMAT.X` から取り出す。確認しているのは Human68k 3.02 だけで、内容が一致しない場合は作成しない。

「システムをコピーする」を無効にした場合:

- HDF は起動できない空のイメージになる。取得元は不要。
- HDS は、起動コードと SCSI ドライバだけを書く (ファイルは無い)。

HDS では「SCSI ドライバをコピーする」を指定できる (取得元が指定してある場合)。ドライバを書かない HDS は、Human68k がドライブとして認識しないので、`FORMAT.X` で初期化してから使う。この場合、システムはコピーしない。

### 設定ダイアログ

Susie プラグインの設定か、次のコマンドで開く。

```
rundll32.exe "<フォルダ>\axx68k.sph",CreateImage [作成先のフォルダ]
```

作成先を省略すると、カレントディレクトリになる。NyanFi では、外部ツールの実行ファイルに `C:\Windows\System32\rundll32.exe`、パラメータに `"<フォルダ>\axx68k.sph",CreateImage $P` を指定すると、カレントパスに作成できる。

Susie プラグインの設定から開いた場合は、TwentyOne.x 対応 (下の `LongNames`) も指定できる。`rundll32` から開いた場合は、この項目を表示しない。設定は `axx68k.ini` に保存する。

コマンドラインでは [imgtool](#imgtool-コマンドライン) の `new`。

## imgtool (コマンドライン)

NyanFi を使わずに、イメージの確認、ファイルの出し入れ、新規作成ができる。インストールは不要で、引数なしで実行すると使い方を表示する。

| コマンド | 内容 |
|---|---|
| `imgtool ls <イメージ>` | 一覧 |
| `imgtool check <イメージ>` | ファイルシステムの検査 |
| `imgtool get <イメージ> <イメージ内のファイル> <出力ファイル>` | ファイルの取り出し |
| `imgtool add <イメージ> <ファイルかフォルダ> [イメージ内のフォルダ] [-f] [-21]` | 追加 (`-f` は上書き) |
| `imgtool mkdir <イメージ> <フォルダ> [-21]` | ディレクトリの作成 |
| `imgtool ren <イメージ> <名前> <新しい名前 (フォルダ付き)> [-21]` | 改名、移動 |
| `imgtool del <イメージ> <名前> [-r]` | 削除 (`-r` は中身ごと) |
| `imgtool new <イメージ> [-sys <起動ディスク>] [-all] [-nofiles] [-mb 容量]` | 新規作成 |

- イメージ内のパスは `dir\name` の形で指定する。
- `-21` は TwentyOne.x の環境向けで、先頭 8 文字と拡張子が同じ名前も書き込む。`imgtool` は `axx68k.ini` を読まない。
- `add`、`mkdir`、`ren`、`del` はイメージを直接書き換える。複製を作ってから使うこと。

`new` は、形式をイメージの拡張子 (`xdf`、`dim`、`d88`、`hdf`、`hds`) で決める。

| 指定 | 内容 |
|---|---|
| `-sys <起動ディスク>` | 起動コードと `HUMAN.SYS`、`COMMAND.X` をコピーする |
| `-all` | `-sys` と一緒に指定すると、すべてのファイルをコピーする |
| `-mb 容量` | HDF (10 - 40、省略時 20)、HDS (10 - 4096、省略時 100) の容量。単位は MB |
| `-nofiles` | `-sys` と一緒に指定すると、ファイルをコピーしない。HDS は起動コードと SCSI ドライバだけを書く |

`-sys` を指定しない HDS は SCSI ドライバが無いので、`FORMAT.X` で初期化してから使う。

```
imgtool new data.xdf
imgtool new boot.hds -sys HUMAN302.XDF -all -mb 500
imgtool new data.hds -sys HUMAN302.XDF -nofiles -mb 100
imgtool add data.xdf readme.txt
imgtool mkdir data.xdf docs
imgtool ren data.xdf readme.txt docs\readme.txt
imgtool ls data.xdf
imgtool get data.xdf docs\readme.txt out.txt
imgtool del data.xdf docs -r
```

## 構成

| 場所 | 内容 |
|---|---|
| `src\x68kimg.*` | イメージの解析 (コンテナ、パーティション、Human68k) |
| `src\x68kwrite.cpp` | イメージへの書き込み |
| `src\x68kmake.cpp` | イメージの新規作成 |
| `src\dialog.cpp` | 設定ダイアログ |
| `src\plugin.cpp` | SPH の export |
| `tools\sphtest.cpp` | 確認用。`sphtest axx68k.sph イメージ [出力先]` で一覧と展開 |
| `tools\imgtool.cpp` | 確認と書き込み |

ソースは UTF-8 (BOM 付き)、CRLF。

## ビルド

`build.cmd` (RAD Studio 37.0 の bcc64x)。

## 形式の参考

DIM / D88 の読み方は、[pix68k](https://github.com/j3tm0t0/pix68k) の `src/x68k/fdd.cpp` を参考にした。
HDD のパーティションと FAT の構造は、実イメージのバイト列で確認した。

## 未確認

- DIM / D88 は、XDF から変換した試験用イメージでの確認のみ。
- 複数パーティションの HDD イメージは未確認。
- 作成した 10MB と 40MB の HDF は、エミュレータや実機の `FORMAT.X` が作るものとパーティションの大きさが違う可能性がある (20MB は実物のイメージと同じ)。
- 10 / 20 / 40MB 以外の HDF は、シリンダ単位の大きさを独自に計算している。
- 作成した HDS は、2GB と 4GB の場合だけ、実物のイメージと先頭部分が一致することを確認している。ほかの容量のクラスタの大きさは、独自の規則で決めている。
- NyanFi からの書き込みは、XDF 以外は自動テストをしていない。

## ライセンス

GNU General Public License v3.0 or later ([LICENSE](LICENSE))。
