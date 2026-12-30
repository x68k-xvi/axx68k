//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// X68000 のディスクイメージ (XDF / DIM / D88 / HDF) の新規作成
//
// 空のディスクの起動コードは独自のもの (メッセージを表示して止まる)。
// システムを入れる場合は、利用者が指定した起動ディスクから、
// 起動コードとファイルを複製する (HDD の起動コードは BIN\FORMAT.X の中にある)。
//----------------------------------------------------------------------//
#include <windows.h>
#include <string.h>
#include <wchar.h>
#include "x68kimg.h"

namespace x68k {

static const uint32_t SEC     = 1024;
static const uint32_t SECS    = 8;			//1トラックのセクタ数
static const uint32_t TRACKS  = 154;
static const uint32_t TOTAL   = SEC * SECS * TRACKS;

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

//---------------------------------------------------------------------------
//空の 2HD (セクタを順に並べたもの)
static std::vector<uint8_t> blank_2hd()
{
	std::vector<uint8_t> d(TOTAL, 0);
	uint8_t *b = d.data();
	b[0] = 0x60; b[1] = 0x3c; b[2] = 0x90;		//bra.s $3e
	memcpy(b + 3, "AXX68K  ", 8);
	put16(b + 0x0b, SEC);
	b[0x0d] = 1;			//1クラスタのセクタ数
	put16(b + 0x0e, 1);		//予約セクタ
	b[0x10] = 2;			//FAT の数
	put16(b + 0x11, 192);	//ルートの項目数
	put16(b + 0x13, SECS * TRACKS);
	b[0x15] = 0xfe;			//メディア
	put16(b + 0x16, 2);		//FAT のセクタ数

	//lea msg(pc),a1 / moveq #$21,d0 (B_PRINT) / trap #15 / bra.s *
	static const uint8_t code[] = { 0x43, 0xfa, 0x00, 0x08, 0x70, 0x21, 0x4e, 0x4f, 0x60, 0xfe };
	memcpy(b + 0x3e, code, sizeof(code));
	::WideCharToMultiByte(932, 0, L"\r\nシステムディスクではありません\r\n", -1,
		(char*)b + 0x3e + sizeof(code), 128, NULL, NULL);

	for(int i=0; i<2; i++) {
		uint8_t *fat = b + SEC * (1 + 2 * i);
		fat[0] = 0xfe; fat[1] = 0xff; fat[2] = 0xff;
	}
	return d;
}

//---------------------------------------------------------------------------
static std::vector<uint8_t> to_dim(const std::vector<uint8_t> &raw)
{
	std::vector<uint8_t> d(0x100, 0);
	for(uint32_t t=0; t<TRACKS; t++) d[1 + t] = 1;
	memcpy(&d[0xab], "DIFC HEADER  ", 13);
	d.insert(d.end(), raw.begin(), raw.end());
	return d;
}

//---------------------------------------------------------------------------
static std::vector<uint8_t> to_d88(const std::vector<uint8_t> &raw)
{
	std::vector<uint8_t> d(0x2b0, 0);
	d[0x1b] = 0x20;			//2HD
	for(uint32_t t=0; t<TRACKS; t++) {
		put32(&d[0x20 + t * 4], (uint32_t)d.size());
		for(uint32_t i=0; i<SECS; i++) {
			uint8_t h[16] = {};
			h[0] = (uint8_t)(t >> 1);
			h[1] = (uint8_t)(t & 1);
			h[2] = (uint8_t)(i + 1);
			h[3] = 3;		//1024 バイト
			put16(h + 4, SECS);
			put16(h + 0x0e, SEC);
			d.insert(d.end(), h, h + 16);
			size_t top = (size_t)(t * SECS + i) * SEC;
			d.insert(d.end(), raw.begin() + top, raw.begin() + top + SEC);
		}
	}
	put32(&d[0x1c], (uint32_t)d.size());
	return d;
}

//---------------------------------------------------------------------------
//SASI ハードディスク (1レコードは 256 バイト)
//---------------------------------------------------------------------------
static void put16be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32be(uint8_t *p, uint32_t v) { put16be(p, v >> 16); put16be(p + 2, v); }

struct SasiDisk {
	int mb;
	uint32_t records;		//ディスク全体
	uint32_t maxRecords;	//管理情報に書く値 (FORMAT.X の定義と同じ)
	uint32_t sectors;		//パーティションの大きさ (1024 バイト単位)
};
static const SasiDisk SASI_DISKS[] = {
	{ 10,  40788,  44880, 10098 },
	{ 20,  81048,  87648, 20250 },
	{ 40, 162096, 175296, 40500 },
};
static const uint32_t REC        = 256;
static const uint32_t PART_START = 33;		//パーティションの先頭 (レコード)

//FORMAT.X の中の起動コード (Human68k 3.02 で確認)
static const uint32_t IPL_CRC   = 0x5f2f6abc;
static const uint32_t PBOOT_CRC = 0x7d605f17;	//BPB の可変部分 (0x1a-0x21) を 0 にした値

//---------------------------------------------------------------------------
static uint32_t crc32(const uint8_t *p, size_t len)
{
	uint32_t c = 0xffffffff;
	while(len--) {
		c ^= *p++;
		for(int i=0; i<8; i++) c = (c >> 1) ^ (0xedb88320 & (0 - (c & 1)));
	}
	return ~c;
}

//---------------------------------------------------------------------------
struct HddBoot {
	std::vector<uint8_t> ipl;		//ディスクの先頭
	std::vector<uint8_t> part;		//パーティションの先頭
};

//起動ディスクの FORMAT.X から、起動コードを取り出す
static bool load_hdd_boot(Image &from, HddBoot &boot)
{
	std::vector<Entry> list;
	from.list(list);
	for(const Entry &e : list) {
		if(_wcsicmp(e.name.c_str(), L"FORMAT.X")!=0) continue;
		std::vector<uint8_t> f;
		if(!from.extract(e, f)) continue;
		boot.ipl.clear();
		boot.part.clear();
		for(size_t i=0; i + SEC<=f.size(); i++) {
			const uint8_t *p = &f[i];
			if(boot.ipl.empty() && p[0]==0x60 && p[1]==0x00 && crc32(p, SEC)==IPL_CRC)
				boot.ipl.assign(p, p + SEC);
			if(boot.part.empty() && p[0]==0x60 && p[1]==0x20 && memcmp(p + 2, "Hudson soft ", 12)==0) {
				std::vector<uint8_t> t(p, p + SEC);
				memset(&t[0x1a], 0, 8);
				if(crc32(t.data(), t.size())==PBOOT_CRC) boot.part = t;
			}
		}
		if(!boot.ipl.empty() && !boot.part.empty()) return true;
	}
	return false;
}

//---------------------------------------------------------------------------
//空のパーティションを1つ持つ HDF。boot が無ければ起動できないディスクになる
static std::vector<uint8_t> blank_hdf(const SasiDisk &d, const HddBoot *boot)
{
	std::vector<uint8_t> img((size_t)d.records * REC, 0);
	uint32_t spf = (d.sectors * 2 + SEC - 1) / SEC;

	if(boot) memcpy(&img[0], boot->ipl.data(), boot->ipl.size());

	//管理情報
	uint8_t *t = &img[4 * REC];
	memcpy(t, "X68K", 4);
	put32be(t + 4,  d.records);
	put32be(t + 8,  d.records);
	put32be(t + 12, d.maxRecords);
	memcpy(t + 16, "Human68k", 8);
	put32be(t + 24, PART_START);
	put32be(t + 28, d.sectors * (SEC / REC));

	uint8_t *b = &img[(size_t)PART_START * REC];
	if(boot) memcpy(b, boot->part.data(), boot->part.size());
	else {
		b[0] = 0x60; b[1] = 0x20;			//bra.s $22
		memcpy(b + 2, "AXX68K          ", 16);
		put16be(b + 0x12, SEC);
		b[0x14] = 1;				//1クラスタのセクタ数
		b[0x15] = 2;				//FAT の数
		put16be(b + 0x16, 1);		//予約セクタ
		put16be(b + 0x18, 512);		//ルートの項目数
		//lea msg(pc),a1 / moveq #$21,d0 (B_PRINT) / trap #15 / bra.s *
		static const uint8_t code[] = { 0x43, 0xfa, 0x00, 0x08, 0x70, 0x21, 0x4e, 0x4f, 0x60, 0xfe };
		memcpy(b + 0x22, code, sizeof(code));
		::WideCharToMultiByte(932, 0, L"\r\nシステムディスクではありません\r\n", -1,
			(char*)b + 0x22 + sizeof(code), 128, NULL, NULL);
	}
	put16be(b + 0x1a, d.sectors);
	b[0x1c] = 0xf8;					//メディア
	b[0x1d] = (uint8_t)spf;
	put32be(b + 0x1e, PART_START);

	for(uint32_t i=0; i<2; i++) {
		uint8_t *fat = b + SEC * (1 + spf * i);
		fat[0] = 0xf8; fat[1] = 0xff; fat[2] = 0xff; fat[3] = 0xff;
	}
	return img;
}

//---------------------------------------------------------------------------
Result createImage(const wchar_t *fnam, const wchar_t *systemDisk, bool allFiles, int hdfMB)
{
	const wchar_t *ext = wcsrchr(fnam, L'.');
	if(!ext) return Result::Unsupported;

	//システムの取得元は、作る前に確認する
	Image from;
	bool sys = (systemDisk && *systemDisk);
	if(sys && !from.open(systemDisk)) return Result::NotFound;

	std::vector<uint8_t> data;
	if(_wcsicmp(ext, L".hdf")==0) {
		const SasiDisk *disk = nullptr;
		for(const SasiDisk &d : SASI_DISKS)
			if(d.mb==hdfMB) disk = &d;
		if(!disk) return Result::Unsupported;
		HddBoot boot;
		if(sys && !load_hdd_boot(from, boot)) return Result::NoHddBoot;
		data = blank_hdf(*disk, sys? &boot : nullptr);
	}
	else {
		data = blank_2hd();
		if(_wcsicmp(ext, L".dim")==0) data = to_dim(data);
		else if(_wcsicmp(ext, L".d88")==0) data = to_d88(data);
		else if(_wcsicmp(ext, L".xdf")!=0) return Result::Unsupported;
	}

	//同じ名前のファイルは上書きしない
	HANDLE h = ::CreateFileW(fnam, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	if(h==INVALID_HANDLE_VALUE)
		return (::GetLastError()==ERROR_FILE_EXISTS)? Result::Exists : Result::IoError;
	DWORD done = 0;
	bool ok = ::WriteFile(h, data.data(), (DWORD)data.size(), &done, NULL) && done==data.size();
	::CloseHandle(h);

	Result r = ok? Result::Ok : Result::IoError;
	if(r==Result::Ok && sys) {
		Image img;
		r = img.openForWrite(fnam);
		if(r==Result::Ok) r = img.copySystem(from, allFiles);
		if(r==Result::Ok) r = img.commit();
	}
	if(r!=Result::Ok) ::DeleteFileW(fnam);
	return r;
}

} // namespace x68k
