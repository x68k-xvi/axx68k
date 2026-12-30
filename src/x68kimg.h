//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// X68000 ディスクイメージの読み取り (読み出し専用)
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
};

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
class Image
{
public:
	//開いて、読めるボリュームがあれば true
	bool open(const wchar_t *fnam);
	//全ディレクトリをたどって一覧を作る
	void list(std::vector<Entry> &out);
	//ファイルの中身を読む。FAT の鎖が途切れていれば false
	bool extract(const Entry &e, std::vector<uint8_t> &out);

private:
	std::unique_ptr<Source> src;
	std::vector<Volume> vols;

	bool openVolume(uint64_t base, bool floppy);
	bool openPartitions(uint64_t tableOff, uint32_t unit);
	uint32_t nextCluster(const Volume &v, uint32_t c) const;
	bool readChain(const Volume &v, uint32_t cluster, uint64_t limit, std::vector<uint8_t> &out);
	void walk(int vi, const std::vector<uint8_t> &dir, const std::wstring &path, int depth,
			  std::set<uint32_t> &visited, std::vector<Entry> &out);
};

} // namespace x68k
#endif
