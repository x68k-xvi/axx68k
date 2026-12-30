//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// X68000 ディスクイメージの読み書き
//   コンテナ   : XDF (生) / DIM / D88 / HDF / HDS
//   パーティション: SASI ("X68K" @0x400) / SCSI ("X68SCSI1" + "X68K" @0x800)
//   ファイルシステム: Human68k (FAT12/16)
//----------------------------------------------------------------------//
#ifndef X68kImgH
#define X68kImgH

#include <stdint.h>
#include <stdio.h>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace x68k {

//---------------------------------------------------------------------------
//イメージをセクタの並びとして読む
class Source
{
public:
	virtual ~Source() {}
	virtual uint64_t size() const = 0;
	virtual bool read(uint64_t off, void *buf, size_t len) = 0;
	//大きさは変えられない
	virtual bool write(uint64_t, const void *, size_t) { return false; }
	virtual bool flush() { return true; }
	//この範囲に書けるか
	virtual bool writable(uint64_t off, size_t len) const { return off<=size() && len<=size() - off; }
};

//---------------------------------------------------------------------------
//メモリ上に並べたイメージ (16MB 以下の XDF / HDF など)
class MemSource : public Source
{
public:
	std::vector<uint8_t> data;	//セクタを順に並べたもの
	bool failed = false;		//書けない位置への書き込みがあった

	uint64_t size() const override { return data.size(); }
	bool read(uint64_t off, void *buf, size_t len) override;
	bool write(uint64_t off, const void *buf, size_t len) override;
	//ファイルに書き戻す内容
	virtual std::vector<uint8_t> image() const { return data; }
	//ボリュームの終わりまで書けるように広げる
	virtual void grow(uint64_t) {}
	virtual bool writeProtected() const { return false; }
	//構成が特殊で書き戻せないものは false
	virtual bool canWrite() const { return true; }
};

//拡張子が .dim / .d88 なら展開し、それ以外はそのまま持つ。読めなければ nullptr
std::unique_ptr<MemSource> loadMemSource(const wchar_t *fnam, std::vector<uint8_t> &&img);
bool isFloppyContainer(const wchar_t *fnam);

//---------------------------------------------------------------------------
struct Volume {
	uint64_t base = 0;			//パーティションの先頭 (バイト)
	uint32_t bps  = 0;			//1セクタのバイト数
	uint32_t spc  = 0;			//1クラスタのセクタ数
	uint32_t rootEntries = 0;
	uint64_t rootOff = 0;		//ルートディレクトリの位置
	uint64_t dataOff = 0;		//クラスタ 2 の位置
	uint32_t clusters = 0;		//データのクラスタ数
	bool fat16 = false;
	bool bigEndian = false;		//FAT16 の並び
	std::vector<uint8_t> fat;

	//以下は書き込みで使う
	uint64_t fatOff = 0;		//1つ目の FAT の位置
	uint64_t fatLen = 0;		//FAT 1つ分のバイト数
	uint32_t fats = 0;
	bool mirror = false;		//2つ目の FAT も更新する
	bool scanned = false;		//used を作成済み
	bool broken = false;		//壊れているので書き込まない
	std::vector<uint8_t> used;	//ディレクトリから参照されているクラスタ
};

//---------------------------------------------------------------------------
struct Entry {
	std::wstring path;			//"dir\sub\" の形 (ルートは空)
	std::wstring name;			//ディレクトリは空 (path がそのディレクトリ)
	uint64_t size = 0;
	uint16_t date = 0, time = 0;
	uint8_t  attr = 0;
	int      volume = 0;
	uint32_t cluster = 0;
};

//---------------------------------------------------------------------------
//ディレクトリ内の1項目
struct Slot {
	uint64_t off = 0;			//項目の位置
	uint8_t  raw[32] = {};
	std::wstring name;			//表示に使う名前
};

//---------------------------------------------------------------------------
struct CheckResult {
	std::vector<std::wstring> errors;	//書き込みを拒否する問題
	std::vector<std::wstring> warnings;
};

//---------------------------------------------------------------------------
enum class Result {
	Ok, NotFound, Exists, NoSpace, DirFull, BadName, ReadOnly, NotDir, IsDir, NotEmpty,
	Broken, IoError, Unsupported, SameShortName, Protected, NotSystem, NoHddBoot
};
const wchar_t *resultText(Result r);

//---------------------------------------------------------------------------
class Image
{
public:
	//開いて、読めるボリュームがあれば true
	bool open(const wchar_t *fnam);
	//全ディレクトリをたどって一覧を作る
	void list(std::vector<Entry> &out);
	//ファイルの中身を読む。FAT の鎖が途切れていれば false
	bool extract(const Entry &e, std::vector<uint8_t> &out);

	//--- 書き込み (x68kwrite.cpp) ---
	//排他で開く。対象は XDF / HDF / HDS / DIM / D88
	Result openForWrite(const wchar_t *fnam);
	//TwentyOne.x のように主部を 18 文字まで区別する環境向け。
	//既定 (false) では、先頭 8 文字と拡張子が同じ名前は追加しない
	void allowLongNames(bool sw) { longNames = sw; }
	void check(CheckResult &res);
	//path は list() と同じ名前で "dir\name" の形
	Result addFile(const std::wstring &path, const uint8_t *data, size_t len,
				   uint16_t date, uint16_t time, bool overwrite);
	Result makeDir(const std::wstring &path, uint16_t date, uint16_t time);
	Result remove(const std::wstring &path, bool recursive);
	//改名と、同じボリューム内の移動。from と to はどちらも path の形
	Result rename(const std::wstring &from, const std::wstring &to);
	//ホストのファイルを追加する。更新日時も引き継ぐ
	Result addHostFile(const std::wstring &path, const wchar_t *hostFile, bool overwrite);
	//hostDir の更新日時でディレクトリを作る (NULL なら現在の日時)
	Result makeHostDir(const std::wstring &path, const wchar_t *hostDir);
	//起動ディスク from のシステムを、空のディスクに複製する
	Result copySystem(Image &from, bool allFiles);
	//変更を確定する。16MB 以下のイメージは、ここで初めてファイルに反映する
	Result commit();

private:
	std::unique_ptr<Source> src;
	std::vector<Volume> vols;
	bool probe(uint64_t len);

	bool openVolume(uint64_t base, bool floppy);
	bool openPartitions(uint64_t tableOff, uint32_t unit);
	uint32_t nextCluster(const Volume &v, uint32_t c) const;
	bool readChain(const Volume &v, uint32_t cluster, uint64_t limit, std::vector<uint8_t> &out);
	void walk(int vi, uint32_t cluster, const std::wstring &path, int depth,
			  std::set<uint32_t> &visited, std::vector<Entry> &out);
	//cluster のディレクトリを読む (0 はルート)。freeSlots には空いている項目の位置が入る
	bool scanDir(const Volume &v, uint32_t cluster, std::vector<Slot> &items,
				 std::vector<uint64_t> *freeSlots = nullptr, std::vector<uint64_t> *allSlots = nullptr);

	std::wstring target;		//書き込み先
	struct FileCloser { void operator()(FILE *f) const { fclose(f); } };
	std::unique_ptr<FILE, FileCloser> lockFile;	//メモリ上で編集する場合の排他ロック
	bool writable = false;
	bool longNames = false;
	bool dirty = false;

	std::set<size_t> fatDirty;	//書き戻す FAT の位置

	uint32_t fatGet(const Volume &v, uint32_t c) const;
	void fatSet(Volume &v, uint32_t c, uint32_t val);
	bool flushFat(Volume &v);
	uint32_t clusterLimit(const Volume &v) const;
	void checkVolume(int vi, CheckResult &res);
	void checkDir(int vi, uint32_t cluster, const std::wstring &path, int depth, CheckResult &res);
	bool markChain(Volume &v, uint32_t cluster, const std::wstring &name, CheckResult &res);
	bool prepare(Volume &v, int vi);
	std::vector<uint32_t> chain(const Volume &v, uint32_t cluster) const;
	std::vector<uint32_t> freeClusters(const Volume &v, size_t need) const;
	bool writeChain(Volume &v, const std::vector<uint32_t> &cl, const uint8_t *data, size_t len);
	void freeChain(Volume &v, const std::vector<uint32_t> &cl);
	Result resolveParent(const std::wstring &path, int &vi, uint32_t &dirCluster, std::wstring &leaf);
	Result newSlot(Volume &v, uint32_t dirCluster, size_t dataClusters, uint64_t &off);
	Result copySlot(Image &from, const Slot &s, uint32_t dirCluster, int depth);
	Result collect(const Volume &v, uint32_t cluster, int depth, std::set<uint32_t> &visited,
				   std::vector<uint32_t> &clusters);
};

//2HD の XDF / DIM / D88、SASI の HDF、SCSI の HDS を作る (形式は拡張子)。同じ名前があれば Exists。
//systemDisk を指定すると、起動コードと HUMAN.SYS、COMMAND.X を複製する。
//allFiles なら起動ディスクの全ファイルを複製する。hddMB は HDD の容量で、HDF は 10 - 40、HDS は 10 - 4096。
//HDD の起動コードは、起動ディスクの BIN\FORMAT.X から取り出す。
//HDS は、起動ディスクを指定すると起動コードと SCSI ドライバを書く (copyFiles が false ならそれだけ)。
//指定しない HDS は、FORMAT.X で初期化してから使う
const int HDF_MIN_MB = 10, HDF_MAX_MB = 40;
const int HDS_MIN_MB = 10, HDS_MAX_MB = 4096;
Result createImage(const wchar_t *fnam, const wchar_t *systemDisk, bool allFiles,
				   int hddMB = 20, bool copyFiles = true);

//Shift_JIS の名前を作る。使えない名前は false
bool encodeName(const std::wstring &name, uint8_t (&entry)[32]);
bool isDeviceName(const std::wstring &base);

} // namespace x68k
#endif
