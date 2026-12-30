//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// X68000 ディスクイメージの読み取り (書き込みは x68kwrite.cpp)
//----------------------------------------------------------------------//
#include <windows.h>
#include <share.h>
#include <string.h>
#include <wchar.h>
#include <algorithm>
#include "x68kimg.h"

namespace x68k {

static const size_t   XDF_SIZE    = 1261568;			//77 x 2 x 8 x 1024
static const uint64_t FLOPPY_MAX  = 16 * 1024 * 1024;	//DIM / D88 をメモリに展開する上限
static const size_t   MAX_ENTRIES = 100000;
static const int      MAX_DEPTH   = 32;
static const size_t   MAX_NAME    = 199;				//fileInfo の path / filename に入る長さ

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) { return le16(p) | ((uint32_t)le16(p + 2) << 16); }
static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)be16(p) << 16) | be16(p + 2); }

//---------------------------------------------------------------------------
//ファイルをそのまま読む (XDF / HDF / HDS)
//---------------------------------------------------------------------------
class FileSource : public Source
{
	FILE *fp;
	uint64_t len;
public:
	FileSource(FILE *f, uint64_t n) : fp(f), len(n) {}
	~FileSource() override { fclose(fp); }
	uint64_t size() const override { return len; }
	bool read(uint64_t off, void *buf, size_t n) override
	{
		if(off>len || n>len - off) return false;
		if(_fseeki64(fp, (__int64)off, SEEK_SET)!=0) return false;
		return fread(buf, 1, n, fp)==n;
	}
};

//---------------------------------------------------------------------------
bool MemSource::read(uint64_t off, void *buf, size_t n)
{
	if(off>data.size() || n>data.size() - off) return false;
	memcpy(buf, data.data() + off, n);
	return true;
}
//---------------------------------------------------------------------------
bool MemSource::write(uint64_t off, const void *buf, size_t n)
{
	if(!writable(off, n)) {
		failed = true;
		return false;
	}
	memcpy(data.data() + off, buf, n);
	return true;
}

//---------------------------------------------------------------------------
//DIM: 256 バイトのヘッダと、あるトラックだけを前から詰めたデータ
//  (DIM と D88 の読み方は pix68k の src/x68k/fdd.cpp を参考にした)
//書き戻すときは、書き込んだトラックを「あり」にして詰め直す
//---------------------------------------------------------------------------
namespace {

const int DIM_TRACKS = 168;

class DimSource : public MemSource
{
public:
	std::vector<uint8_t> header;	//256 バイト
	std::vector<uint8_t> tail;		//最後のトラックより後ろのデータ
	uint32_t track = 0;				//1トラックのバイト数
	bool complete = true;			//ヘッダのとおりのデータがある

	bool load(const std::vector<uint8_t> &img)
	{
		if(img.size()<0x100) return false;
		switch(img[0]) {
		case 0: track =  8 * 1024; break;	//2HD
		case 1: track =  9 * 1024; break;	//2HS
		case 2: track = 15 *  512; break;	//2HC
		case 3: track =  9 * 1024; break;	//2HDE
		case 9: track = 18 *  512; break;	//2HQ
		default: return false;
		}
		header.assign(img.begin(), img.begin() + 0x100);

		size_t src = 0x100;
		for(int t=0; t<DIM_TRACKS; t++) {
			if(!img[1 + t]) continue;
			if(src + track>img.size()) {
				complete = false;
				break;
			}
			data.resize((size_t)(t + 1) * track, 0);
			memcpy(&data[(size_t)t * track], &img[src], track);
			src += track;
		}
		tail.assign(img.begin() + src, img.end());
		return !data.empty();
	}

	bool write(uint64_t off, const void *buf, size_t n) override
	{
		if(!MemSource::write(off, buf, n)) return false;
		if(n>0)
			for(size_t t=(size_t)(off / track); t<=(size_t)((off + n - 1) / track); t++)
				if(!header[1 + t]) header[1 + t] = 1;
		return true;
	}

	void grow(uint64_t end) override
	{
		uint64_t len = (end + track - 1) / track * track;
		if(len>data.size() && len<=(uint64_t)DIM_TRACKS * track) data.resize((size_t)len, 0);
	}

	bool canWrite() const override { return complete; }

	std::vector<uint8_t> image() const override
	{
		std::vector<uint8_t> out = header;
		for(size_t t=0; (t + 1) * track<=data.size(); t++)
			if(header[1 + t]) out.insert(out.end(), data.begin() + t * track, data.begin() + (t + 1) * track);
		out.insert(out.end(), tail.begin(), tail.end());
		return out;
	}
};

//---------------------------------------------------------------------------
//D88: ヘッダのトラック表と、セクタごとの 16 バイトの見出し
//書き戻すときは、元のファイルの該当するセクタだけを差し替える
//---------------------------------------------------------------------------
class D88Source : public MemSource
{
	struct Seg { size_t pos, file, len; bool ok; };
	std::vector<uint8_t> raw;		//ファイルそのもの
	std::vector<Seg> segs;			//pos の順
	bool regular = true;			//全トラックが同じ構成

	//off を含むセクタ
	size_t find(uint64_t off) const
	{
		auto it = std::upper_bound(segs.begin(), segs.end(), off,
					[](uint64_t o, const Seg &s) { return o<s.pos; });
		return (it==segs.begin())? segs.size() : (size_t)(it - segs.begin()) - 1;
	}

public:
	bool load(std::vector<uint8_t> &&img)
	{
		raw = std::move(img);
		if(raw.size()<0x2a0) return false;
		size_t total = le32(&raw[0x1c]);
		if(total>raw.size()) return false;

		size_t header = 0x2b0;
		for(int t=0; t<160; t++) {
			uint32_t off = le32(&raw[0x20 + t * 4]);
			if(off==0) continue;
			if(off==0x2a0) header = 0x2a0;
			break;
		}
		if(total<header) return false;
		int tables = (int)((header - 0x20) / 4);

		size_t track_len = 0;	//最初のトラックの長さ (抜けたトラックを同じ長さで埋める)
		int skipped = 0;
		for(int t=0; t<tables; t++) {
			size_t p = le32(&raw[0x20 + t * 4]);
			if(p<header || p + 16>total) {
				skipped++;
				continue;
			}
			int nsec = le16(&raw[p + 4]);
			if(nsec<=0 || nsec>64) {
				skipped++;
				continue;
			}

			struct Sec { int r; size_t file, len; bool ok; };
			std::vector<Sec> secs;
			for(int i=0; i<nsec; i++) {
				if(p + 16>total) break;
				size_t sz = le16(&raw[p + 0x0e]);
				if(sz>total - p - 16) break;
				//削除データやエラーの情報があるセクタには書かない
				secs.push_back({raw[p + 2], p + 16, sz, raw[p + 7]==0 && raw[p + 8]==0});
				p += 16 + sz;
			}
			if(secs.empty()) {
				skipped++;
				continue;
			}
			std::stable_sort(secs.begin(), secs.end(), [](const Sec &a, const Sec &b) { return a.r<b.r; });

			if(skipped>0 && track_len==0) regular = false;
			data.resize(data.size() + track_len * skipped, 0);
			skipped = 0;
			size_t top = data.size();
			for(size_t i=0; i<secs.size(); i++) {
				const Sec &s = secs[i];
				if(s.r!=(int)i + 1 || s.len!=secs[0].len) regular = false;
				segs.push_back({data.size(), s.file, s.len, s.ok});
				data.insert(data.end(), raw.begin() + s.file, raw.begin() + s.file + s.len);
			}
			if((int)secs.size()!=nsec) regular = false;
			if(track_len==0) track_len = data.size() - top;
			else if(data.size() - top!=track_len) regular = false;
			if(data.size()>FLOPPY_MAX) return false;
		}
		return !data.empty();
	}

	//範囲の全体が、書けるセクタに対応していること
	bool writable(uint64_t off, size_t n) const override
	{
		if(!MemSource::writable(off, n)) return false;
		uint64_t end = off + n;
		for(size_t i=find(off); off<end; i++) {
			if(i>=segs.size() || !segs[i].ok || off<segs[i].pos || off>=segs[i].pos + segs[i].len) return false;
			off = segs[i].pos + segs[i].len;
		}
		return true;
	}

	bool write(uint64_t off, const void *buf, size_t n) override
	{
		if(!MemSource::write(off, buf, n)) return false;
		uint64_t end = off + n;
		for(size_t i=find(off); i<segs.size() && segs[i].pos<end; i++) {
			size_t a = (size_t)std::max<uint64_t>(off, segs[i].pos);
			size_t b = (size_t)std::min<uint64_t>(end, segs[i].pos + segs[i].len);
			if(a<b) memcpy(&raw[segs[i].file + (a - segs[i].pos)], &data[a], b - a);
		}
		return true;
	}

	bool writeProtected() const override { return (raw[0x1a] & 0x10)!=0; }
	bool canWrite() const override { return regular; }
	std::vector<uint8_t> image() const override { return raw; }
};

} // namespace

//---------------------------------------------------------------------------
bool isFloppyContainer(const wchar_t *fnam)
{
	const wchar_t *ext = wcsrchr(fnam, L'.');
	return ext && (_wcsicmp(ext, L".dim")==0 || _wcsicmp(ext, L".d88")==0);
}

//---------------------------------------------------------------------------
std::unique_ptr<MemSource> loadMemSource(const wchar_t *fnam, std::vector<uint8_t> &&img)
{
	const wchar_t *ext = wcsrchr(fnam, L'.');
	if(ext && _wcsicmp(ext, L".dim")==0) {
		std::unique_ptr<DimSource> dim(new DimSource());
		if(!dim->load(img)) return nullptr;
		return dim;
	}
	if(ext && _wcsicmp(ext, L".d88")==0) {
		std::unique_ptr<D88Source> d88(new D88Source());
		if(!d88->load(std::move(img))) return nullptr;
		return d88;
	}
	std::unique_ptr<MemSource> mem(new MemSource());
	mem->data = std::move(img);
	return mem;
}

//---------------------------------------------------------------------------
//BPB を解析してボリュームを登録する
//---------------------------------------------------------------------------
bool Image::openVolume(uint64_t base, bool floppy)
{
	uint8_t b[64];
	if(!src->read(base, b, sizeof(b))) return false;

	struct Bpb { uint32_t bps, spc, rsv, fats, root, total, spf; };

	auto valid = [](const Bpb &p) {
		return (p.bps==256 || p.bps==512 || p.bps==1024 || p.bps==2048)
			&& p.spc>0 && (p.spc & (p.spc - 1))==0
			&& p.rsv>0 && p.fats>=1 && p.fats<=2
			&& p.root>0 && p.root<=8192
			&& p.total>0 && p.spf>0;
	};

	//Human68k 形式 (ビッグエンディアン、0x12 から)
	Bpb h = { be16(b + 0x12), b[0x14], be16(b + 0x16), b[0x15], be16(b + 0x18), be16(b + 0x1a), b[0x1d] };
	if(h.total==0) h.total = be32(b + 0x1e);
	//MS-DOS 形式 (リトルエンディアン、0x0B から)
	Bpb d = { le16(b + 0x0b), b[0x0d], le16(b + 0x0e), b[0x10], le16(b + 0x11), le16(b + 0x13), le16(b + 0x16) };
	if(d.total==0) d.total = le32(b + 0x20);

	Bpb p;
	bool big = false;
	if(b[0]==0x60 && valid(h)) {
		p = h;
		big = true;
	}
	else if(valid(d)) p = d;
	//BPB を持たない 2HD フロッピー
	else if(floppy && src->size()==XDF_SIZE) p = {1024, 1, 1, 2, 192, 1232, 2};
	else return false;

	Volume v;
	v.base = base;
	v.bps  = p.bps;
	v.spc  = p.spc;
	v.rootEntries = p.root;
	uint32_t root_secs = (p.root * 32 + p.bps - 1) / p.bps;
	uint64_t data_sec  = (uint64_t)p.rsv + (uint64_t)p.fats * p.spf + root_secs;
	if(p.total<=data_sec) return false;
	v.rootOff  = base + ((uint64_t)p.rsv + (uint64_t)p.fats * p.spf) * p.bps;
	v.dataOff  = base + data_sec * p.bps;
	v.clusters = (uint32_t)((p.total - data_sec) / p.spc);
	if(v.clusters==0 || v.clusters>=0xfff5) return false;
	v.fat16 = (v.clusters>=0xff5);
	v.bigEndian = big;
	v.fatOff = base + (uint64_t)p.rsv * p.bps;
	v.fatLen = (uint64_t)p.spf * p.bps;
	v.fats   = p.fats;

	size_t need = v.fat16? ((size_t)v.clusters + 2) * 2 : (((size_t)v.clusters + 2) * 3 + 1) / 2;
	size_t have = (size_t)p.spf * p.bps;
	v.fat.resize(std::min(need, have));
	if(!src->read(base + (uint64_t)p.rsv * p.bps, v.fat.data(), v.fat.size())) return false;

	vols.push_back(std::move(v));
	return true;
}

//---------------------------------------------------------------------------
//パーティション表を読む。unit は開始位置の単位
//---------------------------------------------------------------------------
bool Image::openPartitions(uint64_t tableOff, uint32_t unit)
{
	uint8_t tbl[16 * 16];
	if(!src->read(tableOff, tbl, sizeof(tbl))) return false;
	if(memcmp(tbl, "X68K", 4)!=0) return false;

	for(int i=1; i<16; i++) {
		const uint8_t *p = tbl + i * 16;
		if(memcmp(p, "Human68k", 8)!=0) continue;
		uint32_t start = be32(p + 8) & 0x00ffffff;
		if(start==0) continue;
		openVolume((uint64_t)start * unit, false);
	}
	return !vols.empty();
}

//---------------------------------------------------------------------------
bool Image::open(const wchar_t *fnam)
{
	vols.clear();
	src.reset();

	FILE *fp = _wfsopen(fnam, L"rb", _SH_DENYNO);
	if(!fp) return false;
	_fseeki64(fp, 0, SEEK_END);
	__int64 len = _ftelli64(fp);
	if(len<=0) {
		fclose(fp);
		return false;
	}
	std::unique_ptr<FileSource> file(new FileSource(fp, (uint64_t)len));

	if(isFloppyContainer(fnam)) {
		if((uint64_t)len>FLOPPY_MAX) return false;
		std::vector<uint8_t> img((size_t)len);
		if(!file->read(0, img.data(), img.size())) return false;
		src = loadMemSource(fnam, std::move(img));
		return src && openVolume(0, true);
	}

	src = std::move(file);
	return probe((uint64_t)len);
}

//---------------------------------------------------------------------------
//パーティションの有無を調べてボリュームを登録する
//---------------------------------------------------------------------------
bool Image::probe(uint64_t len)
{

	uint8_t sig[8] = {};
	if(src->read(0, sig, sizeof(sig)) && memcmp(sig, "X68SCSI1", 8)==0) return openPartitions(0x800, 1024);
	if(len!=XDF_SIZE && openPartitions(0x400, 256)) return true;
	//パーティションの無いイメージ
	return openVolume(0, true);
}

//---------------------------------------------------------------------------
//次のクラスタ。終端や不正な値は 0
//---------------------------------------------------------------------------
uint32_t Image::nextCluster(const Volume &v, uint32_t c) const
{
	uint32_t n;
	if(v.fat16) {
		size_t o = (size_t)c * 2;
		if(o + 1>=v.fat.size()) return 0;
		n = v.bigEndian? be16(&v.fat[o]) : le16(&v.fat[o]);
	}
	else {
		size_t o = (size_t)c + c / 2;
		if(o + 1>=v.fat.size()) return 0;
		n = le16(&v.fat[o]);
		n = (c & 1)? (n >> 4) : (n & 0x0fff);
	}
	return (n>=2 && n<v.clusters + 2)? n : 0;
}

//---------------------------------------------------------------------------
//クラスタの鎖を limit バイトまで読む。全部読めれば true
//---------------------------------------------------------------------------
bool Image::readChain(const Volume &v, uint32_t cluster, uint64_t limit, std::vector<uint8_t> &out)
{
	size_t csize = (size_t)v.bps * v.spc;
	uint32_t count = 0;
	out.clear();
	while(cluster>=2 && cluster<v.clusters + 2 && out.size()<limit) {
		if(++count>v.clusters) return false;		//鎖の循環
		size_t n = (size_t)std::min<uint64_t>(csize, limit - out.size());
		size_t top = out.size();
		out.resize(top + n);
		if(!src->read(v.dataOff + (uint64_t)(cluster - 2) * csize, &out[top], n)) {
			out.resize(top);
			return false;
		}
		cluster = nextCluster(v, cluster);
	}
	return out.size()==limit;
}

//---------------------------------------------------------------------------
//Shift_JIS の名前を Windows で使える名前にする
//---------------------------------------------------------------------------
static std::wstring to_wname(const std::string &s)
{
	if(s.empty()) return std::wstring();
	int n = ::MultiByteToWideChar(932, 0, s.data(), (int)s.size(), NULL, 0);
	std::wstring w(n, L'\0');
	::MultiByteToWideChar(932, 0, s.data(), (int)s.size(), &w[0], n);
	for(wchar_t &c : w)
		if(c<0x20 || wcschr(L"\\/:*?\"<>|", c)) c = L'_';
	return w;
}

//---------------------------------------------------------------------------
bool isDeviceName(const std::wstring &base)
{
	static const wchar_t *names[] = {
		L"CON", L"PRN", L"AUX", L"NUL",
		L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
		L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
	};
	for(const wchar_t *d : names)
		if(_wcsicmp(base.c_str(), d)==0) return true;
	return false;
}

//---------------------------------------------------------------------------
//ディレクトリ内の名前を作る。大文字小文字だけが違う名前には番号を付ける
//---------------------------------------------------------------------------
static std::wstring make_name(std::string base, std::string ext, std::set<std::wstring> &used)
{
	std::wstring b = to_wname(base);
	std::wstring e = to_wname(ext);
	if(b.empty()) b = L"_";
	if(isDeviceName(b)) b += L"_";

	for(int i=1; ; i++) {
		std::wstring s = b;
		if(i>1) s += L"~" + std::to_wstring(i);
		if(!e.empty()) s += L"." + e;
		//末尾の "." と空白は Windows で使えない
		for(size_t k=s.size(); k>0 && (s[k-1]==L'.' || s[k-1]==L' '); k--) s[k-1] = L'_';
		std::wstring key = s;
		::CharUpperBuffW(&key[0], (DWORD)key.size());
		if(used.insert(key).second) return s;
	}
}

//---------------------------------------------------------------------------
static std::string field(const uint8_t *p, size_t n)
{
	while(n>0 && (p[n-1]==' ' || p[n-1]=='\0')) n--;
	return std::string((const char*)p, n);
}

//---------------------------------------------------------------------------
bool Image::scanDir(const Volume &v, uint32_t cluster, std::vector<Slot> &items,
					std::vector<uint64_t> *freeSlots, std::vector<uint64_t> *allSlots)
{
	//ディレクトリを構成する領域
	std::vector<std::pair<uint64_t, size_t>> segs;
	if(cluster==0) {
		segs.push_back({v.rootOff, (size_t)v.rootEntries * 32});
	}
	else {
		//長さは分からないので鎖の終わりまで読む
		size_t csize = (size_t)v.bps * v.spc;
		size_t total = 0;
		uint32_t n = 0;
		for(uint32_t c=cluster; c>=2 && c<v.clusters + 2 && n<v.clusters; c=nextCluster(v, c), n++) {
			if(total + csize>4 * 1024 * 1024) break;
			segs.push_back({v.dataOff + (uint64_t)(c - 2) * csize, csize});
			total += csize;
		}
	}

	std::set<std::wstring> used;
	bool end = false;
	std::vector<uint8_t> buf;
	for(const auto &seg : segs) {
		buf.resize(seg.second);
		if(!src->read(seg.first, buf.data(), buf.size())) return false;
		for(size_t o=0; o + 32<=buf.size(); o+=32) {
			uint64_t off = seg.first + o;
			if(allSlots) allSlots->push_back(off);
			if(buf[o]==0x00) end = true;
			if(end || buf[o]==0xe5) {
				if(freeSlots) freeSlots->push_back(off);
				continue;
			}
			Slot s;
			s.off = off;
			memcpy(s.raw, &buf[o], 32);
			uint8_t d[32];
			memcpy(d, s.raw, 32);
			if(d[0]==0x05) d[0] = 0xe5;
			if(d[11] & 0x08) continue;		//ボリュームラベル

			//主部は 8 バイト + 0x0C からの 10 バイト
			std::string base = field(d, 8);
			std::string ext  = field(d + 8, 3);
			if(d[12]) {
				base.assign((const char*)d, 8);
				base += field(d + 12, 10);
			}
			if(base=="." || base=="..") continue;
			if(items.size()>=MAX_ENTRIES) return true;
			s.name = make_name(base, ext, used);
			items.push_back(s);
		}
	}
	return true;
}

//---------------------------------------------------------------------------
void Image::walk(int vi, uint32_t cluster, const std::wstring &path, int depth,
				 std::set<uint32_t> &visited, std::vector<Entry> &out)
{
	const Volume &v = vols[vi];
	std::vector<Slot> items;
	scanDir(v, cluster, items);

	for(const Slot &s : items) {
		if(out.size()>=MAX_ENTRIES) break;
		const uint8_t *d = s.raw;
		Entry e;
		e.path    = path;
		e.name    = s.name;
		e.attr    = d[11];
		e.time    = le16(d + 0x16);
		e.date    = le16(d + 0x18);
		e.cluster = le16(d + 0x1a);
		e.size    = le32(d + 0x1c);
		e.volume  = vi;

		if(e.attr & 0x10) {
			std::wstring sub = path + e.name + L"\\";
			if(sub.size()>MAX_NAME) continue;
			e.path = sub;
			e.name.clear();
			e.size = 0;
			out.push_back(e);
			if(depth<MAX_DEPTH && e.cluster>=2 && visited.insert(e.cluster).second)
				walk(vi, e.cluster, sub, depth + 1, visited, out);
		}
		else {
			if(e.name.size()>MAX_NAME) continue;
			out.push_back(e);
		}
	}
}

//---------------------------------------------------------------------------
void Image::list(std::vector<Entry> &out)
{
	out.clear();
	for(int vi=0; vi<(int)vols.size(); vi++) {
		const Volume &v = vols[vi];
		std::wstring path;
		//複数のパーティションは part1, part2 ... に分ける
		if(vols.size()>1) {
			path = L"part" + std::to_wstring(vi + 1) + L"\\";
			Entry e;
			e.path = path;
			e.attr = 0x10;
			e.volume = vi;
			out.push_back(e);
		}
		std::set<uint32_t> visited;
		walk(vi, 0, path, 0, visited, out);
	}
}

//---------------------------------------------------------------------------
bool Image::extract(const Entry &e, std::vector<uint8_t> &out)
{
	out.clear();
	if(e.name.empty() || e.volume<0 || e.volume>=(int)vols.size()) return false;
	if(e.size==0) return true;
	const Volume &v = vols[e.volume];
	if(e.size>(uint64_t)v.clusters * v.spc * v.bps) return false;
	return readChain(v, e.cluster, e.size, out);
}

} // namespace x68k
