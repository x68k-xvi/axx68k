//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// X68000 のディスクイメージ (XDF / DIM / D88 / HDF / HDS) の新規作成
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
//作成する内容。parts 以外の部分は 0
struct DiskData {
	struct Part { uint64_t off; std::vector<uint8_t> data; };
	std::vector<Part> parts;
	uint64_t size = 0;
	void add(uint64_t off, std::vector<uint8_t> &&data) { parts.push_back({ off, std::move(data) }); }
};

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
static const uint32_t CYLINDER   = 132;		//1シリンダのレコード数 (4ヘッド x 33)

//10 / 20 / 40MB は定義のとおり。その他の容量は、シリンダ単位の大きさを計算する
static SasiDisk sasi_disk(int mb)
{
	for(const SasiDisk &d : SASI_DISKS)
		if(d.mb==mb) return d;
	SasiDisk d;
	d.mb         = mb;
	d.records    = (uint32_t)mb * 40788 / 10 / CYLINDER * CYLINDER;
	d.maxRecords = SASI_DISKS[(mb<10)? 0 : (mb<20)? 1 : 2].maxRecords;
	d.sectors    = (uint32_t)mb * 1012;
	return d;
}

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
//SCSI ハードディスク (1レコードは 1024 バイト、装置のブロックは 512 バイト)
//  起動コードと SCSI ドライバの配置は FORMAT.X に合わせる
//---------------------------------------------------------------------------
static const uint32_t SCSI_PART_START  = 32;		//パーティションの先頭 (レコード)
static const uint32_t SCSI_EXTRA       = 64;		//パーティション以外のレコード数
static const uint32_t MAX_FAT16        = 0xfff0;
//パーティションの上限 (64KB のクラスタで MAX_FAT16 個分)
static const uint32_t SCSI_MAX_SECTORS = MAX_FAT16 * 64;

//FORMAT.X の中の起動コード (Human68k 3.02 で確認)
struct Block { uint32_t size, crc; uint8_t head[4]; };
static const Block SCSI_IPL   = { 0x3e8,  0x8637be4f, { 0x60, 0x00, 0x00, 0xca } };
static const Block SCSI_DRV1  = { 0x1c00, 0x598ff84a, { 0xff, 0xff, 0xff, 0xff } };
static const Block SCSI_DRV2  = { 0x1738, 0x285974ce, { 0x48, 0xe7, 0x08, 0x00 } };
//BPB (0x12-0x25) を 0 にした値
static const Block SCSI_PBOOT = { 0x2c6,  0x4a101026, { 0x60, 0x24, 0x53, 0x48 } };

struct ScsiBoot {
	std::vector<uint8_t> ipl, drv1, drv2, part;
};

//---------------------------------------------------------------------------
//f の中から、大きさと内容が一致する部分を探す。[from, to) は比べる前に 0 にする
static bool find_block(const std::vector<uint8_t> &f, const Block &b, std::vector<uint8_t> &out,
					   size_t from = 0, size_t to = 0)
{
	for(size_t i=0; i + b.size<=f.size(); i++) {
		if(memcmp(&f[i], b.head, 4)!=0) continue;
		std::vector<uint8_t> t(f.begin() + i, f.begin() + i + b.size);
		if(to>from) memset(&t[from], 0, to - from);
		if(crc32(t.data(), t.size())==b.crc) {
			out = t;
			return true;
		}
	}
	return false;
}

//---------------------------------------------------------------------------
static bool load_scsi_boot(Image &from, ScsiBoot &boot)
{
	std::vector<Entry> list;
	from.list(list);
	for(const Entry &e : list) {
		if(_wcsicmp(e.name.c_str(), L"FORMAT.X")!=0) continue;
		std::vector<uint8_t> f;
		if(!from.extract(e, f)) continue;
		if(find_block(f, SCSI_IPL, boot.ipl) && find_block(f, SCSI_DRV1, boot.drv1)
			&& find_block(f, SCSI_DRV2, boot.drv2) && find_block(f, SCSI_PBOOT, boot.part, 0x12, 0x26))
			return true;
	}
	return false;
}

//---------------------------------------------------------------------------
//空のパーティションを1つ持つ HDS。boot (起動コードと SCSI ドライバ) が無いと、
//Human68k はドライブとして認識しない。FORMAT.X で初期化してから使うディスクになる
static void blank_hds(uint32_t mb, const ScsiBoot *boot, DiskData &img)
{
	uint32_t sectors = mb * 1024;					//パーティションの大きさ
	uint32_t records = sectors + SCSI_EXTRA;		//ディスク全体
	//4096MB はディスク全体をその大きさにして、パーティションは上限に収める
	if(sectors>SCSI_MAX_SECTORS) {
		records = sectors;
		sectors = SCSI_MAX_SECTORS;
	}
	uint32_t spc = 1;
	while(sectors / spc>MAX_FAT16) spc *= 2;
	uint32_t spf = (sectors / spc * 2 + SEC - 1) / SEC;
	while(spf * SEC / 2 < (sectors - 1 - spf * 2 - 16) / spc + 2) spf++;

	img.size = (uint64_t)records * SEC;

	//装置の情報、起動コード、管理情報、ドライバ
	std::vector<uint8_t> head((size_t)SCSI_PART_START * SEC, 0);
	uint8_t *h = head.data();
	memcpy(h, "X68SCSI1", 8);
	put16be(h + 8, 512);
	put32be(h + 10, records * 2 - 1);		//最後のブロック
	put16be(h + 14, 0x100);
	memcpy(h + 16, "Human68K SCSI-DISK by Keisoku Giken", 35);

	uint8_t *t = h + 0x800;
	memcpy(t, "X68K", 4);
	put32be(t + 4,  SCSI_PART_START + sectors);
	put32be(t + 8,  records - 1);
	put32be(t + 12, records - 1);
	memcpy(t + 16, "Human68k", 8);
	put32be(t + 24, SCSI_PART_START);
	put32be(t + 28, sectors);
	memcpy(h + 0x900, t, 16);
	put32be(h + 0x904, SCSI_PART_START);

	if(boot) {
		memcpy(h + 0x400,  boot->ipl.data(),  boot->ipl.size());
		memcpy(h + 0xc00,  boot->drv1.data(), boot->drv1.size());
		memcpy(h + 0x2820, boot->drv2.data(), boot->drv2.size());
	}
	img.add(0, std::move(head));

	//パーティションの先頭 (起動コードと BPB)
	std::vector<uint8_t> pb(SEC, 0);
	uint8_t *b = pb.data();
	if(boot) memcpy(b, boot->part.data(), boot->part.size());
	else {
		b[0] = 0x60; b[1] = 0x24;			//bra.s $26
		memcpy(b + 2, "AXX68K          ", 16);
		static const uint8_t code[] = { 0x43, 0xfa, 0x00, 0x08, 0x70, 0x21, 0x4e, 0x4f, 0x60, 0xfe };
		memcpy(b + 0x26, code, sizeof(code));
		::WideCharToMultiByte(932, 0, L"\r\nシステムディスクではありません\r\n", -1,
			(char*)b + 0x26 + sizeof(code), 128, NULL, NULL);
	}
	put16be(b + 0x12, SEC);
	b[0x14] = (uint8_t)spc;
	b[0x15] = 2;				//FAT の数
	put16be(b + 0x16, 1);		//予約セクタ
	put16be(b + 0x18, 512);		//ルートの項目数
	put16be(b + 0x1a, 0);
	b[0x1c] = 0xf7;				//メディア
	b[0x1d] = (uint8_t)spf;
	put32be(b + 0x1e, sectors);
	put32be(b + 0x22, SCSI_PART_START);
	uint64_t top = (uint64_t)SCSI_PART_START * SEC;
	img.add(top, std::move(pb));

	for(uint32_t i=0; i<2; i++) {
		std::vector<uint8_t> fat = { 0xf7, 0xff, 0xff, 0xff };
		img.add(top + (uint64_t)SEC * (1 + spf * i), std::move(fat));
	}
}

//---------------------------------------------------------------------------
//ファイルを新しく作って書く。書かない部分は 0 になる
static Result write_new(const wchar_t *fnam, const DiskData &img)
{
	//同じ名前のファイルは上書きしない
	HANDLE h = ::CreateFileW(fnam, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	if(h==INVALID_HANDLE_VALUE)
		return (::GetLastError()==ERROR_FILE_EXISTS)? Result::Exists : Result::IoError;

	LARGE_INTEGER pos;
	pos.QuadPart = (LONGLONG)img.size;
	DWORD err = 0;
	if(!::SetFilePointerEx(h, pos, NULL, FILE_BEGIN) || !::SetEndOfFile(h)) err = ::GetLastError();
	for(const DiskData::Part &p : img.parts) {
		DWORD done = 0;
		pos.QuadPart = (LONGLONG)p.off;
		if(!err && (!::SetFilePointerEx(h, pos, NULL, FILE_BEGIN)
			|| !::WriteFile(h, p.data.data(), (DWORD)p.data.size(), &done, NULL) || done!=p.data.size()))
			err = ::GetLastError()? ::GetLastError() : ERROR_WRITE_FAULT;
	}
	::CloseHandle(h);
	if(!err) return Result::Ok;
	::DeleteFileW(fnam);
	return (err==ERROR_DISK_FULL)? Result::NoSpace : Result::IoError;
}

//---------------------------------------------------------------------------
Result createImage(const wchar_t *fnam, const wchar_t *systemDisk, bool allFiles, int hddMB, bool copyFiles)
{
	const wchar_t *ext = wcsrchr(fnam, L'.');
	if(!ext) return Result::Unsupported;

	//システムの取得元は、作る前に確認する
	Image from;
	bool sys = (systemDisk && *systemDisk);
	if(sys && !from.open(systemDisk)) return Result::NotFound;

	DiskData img;
	if(_wcsicmp(ext, L".hdf")==0) {
		if(hddMB<HDF_MIN_MB || hddMB>HDF_MAX_MB) return Result::Unsupported;
		SasiDisk disk = sasi_disk(hddMB);
		if(sys && !copyFiles) sys = false;
		HddBoot boot;
		if(sys && !load_hdd_boot(from, boot)) return Result::NoHddBoot;
		img.add(0, blank_hdf(disk, sys? &boot : nullptr));
		img.size = img.parts[0].data.size();
	}
	else if(_wcsicmp(ext, L".hds")==0) {
		if(hddMB<HDS_MIN_MB || hddMB>HDS_MAX_MB) return Result::Unsupported;
		ScsiBoot boot;
		if(sys && !load_scsi_boot(from, boot)) return Result::NoHddBoot;
		blank_hds((uint32_t)hddMB, sys? &boot : nullptr, img);
		if(!copyFiles) sys = false;
	}
	else {
		std::vector<uint8_t> data = blank_2hd();
		if(_wcsicmp(ext, L".dim")==0) data = to_dim(data);
		else if(_wcsicmp(ext, L".d88")==0) data = to_d88(data);
		else if(_wcsicmp(ext, L".xdf")!=0) return Result::Unsupported;
		if(!copyFiles) sys = false;
		img.size = data.size();
		img.add(0, std::move(data));
	}

	Result r = write_new(fnam, img);
	if(r!=Result::Ok) return r;
	if(sys) {
		Image dst;
		r = dst.openForWrite(fnam);
		if(r==Result::Ok) r = dst.copySystem(from, allFiles);
		if(r==Result::Ok) r = dst.commit();
	}
	if(r!=Result::Ok) ::DeleteFileW(fnam);
	return r;
}

} // namespace x68k
