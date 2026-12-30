# axx68k (X68000 ディスクイメージ用 Susie 64bit 書庫プラグイン)

X68000 の FDD / HDD イメージの中身を、一覧表示して展開する。読み取り専用。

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

イメージ内のサブディレクトリを扱うには、[NyanFi 改造版](https://github.com/x68k-xvi/NyanFi_x64s) の patch-16 以降が必要。NyanFi 改造版以外のソフトでは確認していない。

動作は保証しない。

## 構成

| 場所 | 内容 |
|---|---|
| `src\x68kimg.*` | イメージの解析 (コンテナ、パーティション、Human68k) |
| `src\plugin.cpp` | SPH の export |
| `tools\sphtest.cpp` | 確認用。`sphtest axx68k.sph イメージ [出力先]` で一覧と展開 |

ソースは UTF-8 (BOM 付き)、CRLF。

## ビルド

`build.cmd` (RAD Studio 37.0 の bcc64x)。

## 形式の参考

DIM / D88 の読み方は、[pix68k](https://github.com/j3tm0t0/pix68k) の `src/x68k/fdd.cpp` を参考にした。
HDD のパーティションと FAT の構造は、実イメージのバイト列で確認した。

## 未確認

- DIM / D88 は、XDF から変換した試験用イメージでの確認のみ。
- 複数パーティションの HDD イメージは未確認。

## ライセンス

GNU General Public License v3.0 or later ([LICENSE](LICENSE))。
