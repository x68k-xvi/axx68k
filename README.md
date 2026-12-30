# axx68k (X68000 ディスクイメージ用 Susie 64bit 書庫プラグイン)

X68000 の FDD / HDD イメージの中身を、一覧表示して展開する。ファイルの追加、上書き、削除、ディレクトリの作成もできる。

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

イメージ内のサブディレクトリを扱うには、[NyanFi 改造版](https://github.com/x68k-xvi/NyanFi_x64s) の patch-16 以降が必要。書き込みには patch-17 以降が必要。NyanFi 改造版以外のソフトでは確認していない。

動作は保証しない。

## 書き込み

**イメージを直接書き換える。必ず複製を作ってから使うこと。** 書き込む前に、エミュレータは終了する。
イメージをメモリに読み込んでいるエミュレータは検出できず、書き戻されると変更が消える。

書き込みは Susie の仕様にないので、独自の export (`ArcWrite*W`) を使う。NyanFi 改造版では、書庫内へのコピーと削除ができる。
ほかの Susie 対応ソフトでは読み取りだけになる。コマンドラインの `imgtool` でも書き込める。

```
imgtool add   <イメージ> <ファイルかフォルダ> [イメージ内のフォルダ] [-f] [-21]
imgtool mkdir <イメージ> <フォルダ> [-21]
imgtool del   <イメージ> <名前> [-r]
imgtool ls | check | get
```

- 書く前にファイルシステムを検査し、クラスタの重複などがある場合は書き込まない。
- 名前は Shift_JIS で主部 18 バイト、拡張子 3 バイトまで。`.` は 1 つまで。
- 読み取り専用の属性があるファイルは、上書きも削除もしない。
- DIM は、省略されていたトラックに書くと、そのトラックを挿入する。
- D88 は、書き込み禁止の場合と、セクタ構成が不規則な場合は書き込まない。

### 先頭 8 文字が同じ名前 (TwentyOne.x)

標準の Human68k は、主部の先頭 8 文字と拡張子しか区別しない。そのため、これが同じになる名前は追加しない。
`TwentyOne.x` を使う環境では、次のどちらかで追加できる。

- `imgtool` に `-21` を付ける。
- `axx68k.sph` と同じフォルダの `axx68k.ini` に指定する。

```ini
[UserSetting]
LongNames=1
```

## 構成

| 場所 | 内容 |
|---|---|
| `src\x68kimg.*` | イメージの解析 (コンテナ、パーティション、Human68k) |
| `src\x68kwrite.cpp` | イメージへの書き込み |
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
- NyanFi からの書き込みは、XDF 以外は自動テストをしていない。

## ライセンス

GNU General Public License v3.0 or later ([LICENSE](LICENSE))。
