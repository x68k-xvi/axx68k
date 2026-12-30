//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// X68000 の 2HD ディスクイメージ (XDF / DIM / D88) の新規作成
//
// 空のディスクの起動コードは独自のもの (メッセージを表示して止まる)。
// システムを入れる場合は、利用者が指定した起動ディスクから、
// 起動コードとファイルをそのまま複製する。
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
Result createImage(const wchar_t *fnam, const wchar_t *systemDisk, bool allFiles)
{
	const wchar_t *ext = wcsrchr(fnam, L'.');
	if(!ext) return Result::Unsupported;
	std::vector<uint8_t> data = blank_2hd();
	if(_wcsicmp(ext, L".dim")==0) data = to_dim(data);
	else if(_wcsicmp(ext, L".d88")==0) data = to_d88(data);
	else if(_wcsicmp(ext, L".xdf")!=0) return Result::Unsupported;

	//システムの取得元は、作る前に確認する
	Image from;
	bool sys = (systemDisk && *systemDisk);
	if(sys && !from.open(systemDisk)) return Result::NotFound;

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
