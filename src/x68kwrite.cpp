//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// X68000 ディスクイメージの書き込み (XDF / HDF / HDS / DIM / D88)
//
// HDD イメージは直接書き換える。途中で失敗しても他のファイルが壊れないように、
// データ → FAT → ディレクトリ項目の順に書く (削除は逆順)。
// 16MB 以下のイメージはメモリ上で編集し、commit() で別ファイルに書いて置き換える。
//----------------------------------------------------------------------//
#include <windows.h>
#include <share.h>
#include <string.h>
#include <wchar.h>
#include <algorithm>
#include "x68kimg.h"

namespace x68k {

static const uint64_t MEM_EDIT_MAX = 16 * 1024 * 1024;
static const int      MAX_TREE     = 32;

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) { return le16(p) | ((uint32_t)le16(p + 2) << 16); }

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

//---------------------------------------------------------------------------
const wchar_t *resultText(Result r)
{
	switch(r) {
	case Result::Ok:			return L"OK";
	case Result::NotFound:		return L"見つかりません";
	case Result::Exists:		return L"同じ名前があります";
	case Result::NoSpace:		return L"空き容量が足りません";
	case Result::DirFull:		return L"ルートディレクトリに空きがありません";
	case Result::BadName:		return L"Human68k で使えない名前です";
	case Result::ReadOnly:		return L"読み取り専用の属性があります";
	case Result::NotDir:		return L"ディレクトリではありません";
	case Result::IsDir:			return L"ディレクトリです";
	case Result::NotEmpty:		return L"ディレクトリが空ではありません";
	case Result::Broken:		return L"ファイルシステムに問題があるので書き込めません";
	case Result::IoError:		return L"読み書きできません (使用中か書き込み禁止の可能性があります)";
	case Result::Unsupported:	return L"この形式や構成への書き込みには対応していません";
	case Result::Protected:		return L"ディスクが書き込み禁止になっています";
	case Result::SameShortName:	return L"先頭 8 文字と拡張子が同じ名前があります (TwentyOne.x 環境なら -21)";
	case Result::NotSystem:		return L"起動できる 2HD のシステムディスクではありません";
	case Result::NoHddBoot:		return L"起動ディスクの BIN\\FORMAT.X から HDD の起動コードを取り出せません (対応は Human68k 3.02)";
	}
	return L"";
}

//---------------------------------------------------------------------------
//書き込みできるソース
//---------------------------------------------------------------------------
namespace {

class RwFileSource : public Source
{
	FILE *fp;
	uint64_t len;
public:
	RwFileSource(FILE *f, uint64_t n) : fp(f), len(n) {}
	~RwFileSource() override { fclose(fp); }
	uint64_t size() const override { return len; }
	bool read(uint64_t off, void *buf, size_t n) override
	{
		if(off>len || n>len - off) return false;
		if(_fseeki64(fp, (__int64)off, SEEK_SET)!=0) return false;
		return fread(buf, 1, n, fp)==n;
	}
	bool write(uint64_t off, const void *buf, size_t n) override
	{
		if(off>len || n>len - off) return false;
		if(_fseeki64(fp, (__int64)off, SEEK_SET)!=0) return false;
		return fwrite(buf, 1, n, fp)==n;
	}
	bool flush() override { return fflush(fp)==0; }
};

} // namespace

//---------------------------------------------------------------------------
Result Image::openForWrite(const wchar_t *fnam)
{
	vols.clear();
	src.reset();
	lockFile.reset();
	writable = dirty = false;

	FILE *fp = _wfsopen(fnam, L"r+b", _SH_DENYRW);
	if(!fp) return Result::IoError;
	_fseeki64(fp, 0, SEEK_END);
	__int64 len = _ftelli64(fp);
	if(len<=0) {
		fclose(fp);
		return Result::IoError;
	}

	MemSource *mem = nullptr;
	if((uint64_t)len<=MEM_EDIT_MAX) {
		std::vector<uint8_t> img((size_t)len);
		if(_fseeki64(fp, 0, SEEK_SET)!=0 || fread(img.data(), 1, img.size(), fp)!=img.size()) {
			fclose(fp);
			return Result::IoError;
		}
		lockFile.reset(fp);
		std::unique_ptr<MemSource> m = loadMemSource(fnam, std::move(img));
		if(!m) return Result::Unsupported;
		if(m->writeProtected()) return Result::Protected;
		if(!m->canWrite()) return Result::Unsupported;
		mem = m.get();
		src = std::move(m);
	}
	else {
		if(isFloppyContainer(fnam)) {
			fclose(fp);
			return Result::Unsupported;
		}
		src.reset(new RwFileSource(fp, (uint64_t)len));
	}

	if(!(isFloppyContainer(fnam)? openVolume(0, true) : probe((uint64_t)len))) return Result::Unsupported;
	if(mem)
		for(const Volume &v : vols) mem->grow(v.dataOff + (uint64_t)v.clusters * v.spc * v.bps);

	//2つ目の FAT は使われていないイメージがある。一致している場合だけ追従させる
	for(Volume &v : vols) {
		if(v.fats<2) continue;
		std::vector<uint8_t> a((size_t)v.fatLen), b((size_t)v.fatLen);
		v.mirror = src->read(v.fatOff, a.data(), a.size()) && src->read(v.fatOff + v.fatLen, b.data(), b.size())
				&& a==b;
	}
	target   = fnam;
	writable = true;
	return Result::Ok;
}

//---------------------------------------------------------------------------
Result Image::commit()
{
	if(!writable) return Result::Unsupported;
	if(!lockFile) return src->flush()? Result::Ok : Result::IoError;
	if(!dirty) return Result::Ok;

	MemSource *mem = static_cast<MemSource*>(src.get());
	//途中で書けなかった場合は、中途半端な内容を反映しない
	if(mem->failed) return Result::IoError;
	std::vector<uint8_t> img = mem->image();
	std::wstring tmp = target + L".axxtmp";
	FILE *fp = _wfopen(tmp.c_str(), L"wb");
	if(!fp) return Result::IoError;
	bool ok = fwrite(img.data(), 1, img.size(), fp)==img.size();
	if(fflush(fp)!=0) ok = false;
	if(fclose(fp)!=0) ok = false;

	if(ok) {
		lockFile.reset();
		ok = ::ReplaceFileW(target.c_str(), tmp.c_str(), NULL, 0, NULL, NULL)!=0;
		writable = false;		//ロックを外したので、続けて書くには開き直す
	}
	if(!ok) {
		::DeleteFileW(tmp.c_str());
		return Result::IoError;
	}
	dirty = false;
	return Result::Ok;
}

//---------------------------------------------------------------------------
//FAT の値をそのまま取り出す
uint32_t Image::fatGet(const Volume &v, uint32_t c) const
{
	if(v.fat16) {
		size_t o = (size_t)c * 2;
		if(o + 1>=v.fat.size()) return 0;
		return v.bigEndian? (uint32_t)((v.fat[o] << 8) | v.fat[o + 1]) : le16(&v.fat[o]);
	}
	size_t o = (size_t)c + c / 2;
	if(o + 1>=v.fat.size()) return 0;
	uint32_t n = le16(&v.fat[o]);
	return (c & 1)? (n >> 4) : (n & 0x0fff);
}

//---------------------------------------------------------------------------
void Image::fatSet(Volume &v, uint32_t c, uint32_t val)
{
	size_t o;
	if(v.fat16) {
		o = (size_t)c * 2;
		if(o + 1>=v.fat.size()) return;
		v.fat[o]     = (uint8_t)(v.bigEndian? (val >> 8) : val);
		v.fat[o + 1] = (uint8_t)(v.bigEndian? val : (val >> 8));
	}
	else {
		o = (size_t)c + c / 2;
		if(o + 1>=v.fat.size()) return;
		if(c & 1) {
			v.fat[o]     = (uint8_t)((v.fat[o] & 0x0f) | (val << 4));
			v.fat[o + 1] = (uint8_t)(val >> 4);
		}
		else {
			v.fat[o]     = (uint8_t)val;
			v.fat[o + 1] = (uint8_t)((v.fat[o + 1] & 0xf0) | ((val >> 8) & 0x0f));
		}
	}
	fatDirty.insert(o);
	fatDirty.insert(o + 1);
}

//---------------------------------------------------------------------------
//変更した位置だけを書き戻す
bool Image::flushFat(Volume &v)
{
	bool ok = true;
	auto it = fatDirty.begin();
	while(it!=fatDirty.end()) {
		size_t top = *it, end = top + 1;
		for(++it; it!=fatDirty.end() && *it==end; ++it) end++;
		if(!src->write(v.fatOff + top, &v.fat[top], end - top)) ok = false;
		if(v.mirror && !src->write(v.fatOff + v.fatLen + top, &v.fat[top], end - top)) ok = false;
	}
	fatDirty.clear();
	dirty = true;
	return ok && src->flush();
}

//---------------------------------------------------------------------------
//使えるクラスタ番号の上限 (FAT に項目があるものまで)
uint32_t Image::clusterLimit(const Volume &v) const
{
	uint32_t entries = (uint32_t)(v.fat16? v.fat.size() / 2 : v.fat.size() * 2 / 3);
	return std::min(v.clusters + 2, entries);
}

//---------------------------------------------------------------------------
//ファイルの鎖をたどって使用中にする。鎖に問題があれば false
bool Image::markChain(Volume &v, uint32_t cluster, const std::wstring &name, CheckResult &res)
{
	uint32_t eof = v.fat16? 0xfff8 : 0xff8;
	uint32_t limit = clusterLimit(v);
	for(uint32_t c=cluster; ; ) {
		if(c<2 || c>=limit) {
			res.errors.push_back(name + L": 範囲外のクラスタを参照しています");
			return false;
		}
		if(v.used[c]) {
			res.errors.push_back(name + L": クラスタが重複しています");
			return false;
		}
		v.used[c] = 1;
		uint32_t n = fatGet(v, c);
		if(n>=eof) return true;
		if(n==0) {
			res.errors.push_back(name + L": 鎖が空きクラスタで途切れています");
			return false;
		}
		c = n;
	}
}

//---------------------------------------------------------------------------
void Image::checkDir(int vi, uint32_t cluster, const std::wstring &path, int depth, CheckResult &res)
{
	Volume &v = vols[vi];
	std::vector<Slot> items;
	if(!scanDir(v, cluster, items)) {
		res.errors.push_back(path + L": ディレクトリを読めません");
		return;
	}
	uint64_t csize = (uint64_t)v.bps * v.spc;
	for(const Slot &s : items) {
		if(res.errors.size()>=100) return;
		std::wstring name = path + s.name;
		bool is_dir = (s.raw[11] & 0x10)!=0;
		uint32_t top  = le16(s.raw + 0x1a);
		uint32_t size = le32(s.raw + 0x1c);
		if(top==0) {
			if(is_dir || size>0) res.warnings.push_back(name + L": クラスタがありません");
			continue;
		}
		if(!markChain(v, top, name, res)) continue;
		if(is_dir) {
			if(depth>=MAX_TREE) res.errors.push_back(name + L": 階層が深すぎます");
			else checkDir(vi, top, name + L"\\", depth + 1, res);
		}
		else if(chain(v, top).size() * csize<size) {
			res.warnings.push_back(name + L": サイズに対してクラスタが足りません");
		}
	}
}

//---------------------------------------------------------------------------
void Image::checkVolume(int vi, CheckResult &res)
{
	Volume &v = vols[vi];
	std::wstring path = (vols.size()>1)? L"part" + std::to_wstring(vi + 1) + L"\\" : std::wstring();
	size_t before = res.errors.size();
	v.used.assign(v.clusters + 2, 0);
	checkDir(vi, 0, path, 0, res);

	uint32_t bad = v.fat16? 0xfff7 : 0xff7;
	uint32_t lost = 0;
	for(uint32_t c=2; c<clusterLimit(v); c++) {
		uint32_t n = fatGet(v, c);
		if(n!=0 && n!=bad && !v.used[c]) lost++;
	}
	if(lost>0) res.warnings.push_back(path + L"どこからも参照されないクラスタが " + std::to_wstring(lost) + L" 個あります");
	v.scanned = true;
	v.broken  = (res.errors.size()>before);
}

//---------------------------------------------------------------------------
void Image::check(CheckResult &res)
{
	for(int vi=0; vi<(int)vols.size(); vi++) checkVolume(vi, res);
}

//---------------------------------------------------------------------------
bool Image::prepare(Volume &v, int vi)
{
	if(!v.scanned) {
		CheckResult res;
		checkVolume(vi, res);
	}
	return !v.broken;
}

//---------------------------------------------------------------------------
std::vector<uint32_t> Image::chain(const Volume &v, uint32_t cluster) const
{
	std::vector<uint32_t> out;
	for(uint32_t c=cluster; c>=2 && c<v.clusters + 2 && out.size()<v.clusters; c=nextCluster(v, c))
		out.push_back(c);
	return out;
}

//---------------------------------------------------------------------------
//空きクラスタを need 個まで集める
std::vector<uint32_t> Image::freeClusters(const Volume &v, size_t need) const
{
	std::vector<uint32_t> out;
	uint64_t csize = (uint64_t)v.bps * v.spc;
	uint32_t limit = clusterLimit(v);
	for(uint32_t c=2; c<limit && out.size()<need; c++) {
		if(fatGet(v, c)!=0 || v.used[c]) continue;
		//途中で切れたイメージの外は使わない
		//D88 で抜けているセクタなども使わない
		if(!src->writable(v.dataOff + (uint64_t)(c - 2) * csize, (size_t)csize)) continue;
		out.push_back(c);
	}
	return out;
}

//---------------------------------------------------------------------------
//データを書き、FAT をつなぐ
bool Image::writeChain(Volume &v, const std::vector<uint32_t> &cl, const uint8_t *data, size_t len)
{
	size_t csize = (size_t)v.bps * v.spc;
	std::vector<uint8_t> buf(csize);
	for(size_t i=0; i<cl.size(); i++) {
		size_t off = i * csize;
		size_t n = (off<len)? std::min(csize, len - off) : 0;
		std::fill(buf.begin(), buf.end(), 0);
		if(n>0) memcpy(buf.data(), data + off, n);
		if(!src->write(v.dataOff + (uint64_t)(cl[i] - 2) * csize, buf.data(), csize)) return false;
	}
	dirty = true;
	for(size_t i=0; i<cl.size(); i++) {
		fatSet(v, cl[i], (i + 1<cl.size())? cl[i + 1] : (v.fat16? 0xffff : 0xfff));
		v.used[cl[i]] = 1;
	}
	return flushFat(v);
}

//---------------------------------------------------------------------------
void Image::freeChain(Volume &v, const std::vector<uint32_t> &cl)
{
	for(uint32_t c : cl) {
		fatSet(v, c, 0);
		v.used[c] = 0;
	}
}

//---------------------------------------------------------------------------
//Shift_JIS の名前をディレクトリ項目に入れる
bool encodeName(const std::wstring &name, uint8_t (&entry)[32])
{
	if(name.empty() || name.front()==L'.' || name.front()==L' ' || name.back()==L'.' || name.back()==L' ')
		return false;
	for(wchar_t c : name)
		if(c<0x20 || wcschr(L"\\/:*?\"<>|;,=+[]", c)) return false;

	size_t dot = name.find(L'.');
	if(dot!=std::wstring::npos && name.find(L'.', dot + 1)!=std::wstring::npos) return false;
	std::wstring base = name.substr(0, dot);
	std::wstring ext  = (dot==std::wstring::npos)? std::wstring() : name.substr(dot + 1);
	if(isDeviceName(base)) return false;

	auto conv = [](const std::wstring &w, std::string &s) {
		s.clear();
		if(w.empty()) return true;
		BOOL used_def = FALSE;
		char buf[64];
		int n = ::WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, w.data(), (int)w.size(),
					buf, sizeof(buf), NULL, &used_def);
		if(n<=0 || used_def) return false;
		s.assign(buf, n);
		return true;
	};

	std::string b, e;
	if(!conv(base, b) || !conv(ext, e) || b.empty() || b.size()>18 || e.size()>3) return false;

	memset(entry, 0, 32);
	memset(entry, ' ', 11);
	memcpy(entry, b.data(), std::min<size_t>(b.size(), 8));
	memcpy(entry + 8, e.data(), e.size());
	if(b.size()>8) memcpy(entry + 12, b.data() + 8, b.size() - 8);
	if(entry[0]==0xe5) entry[0] = 0x05;		//削除の印と区別する
	return true;
}

//---------------------------------------------------------------------------
static const Slot *find_slot(const std::vector<Slot> &items, const std::wstring &name)
{
	for(const Slot &s : items)
		if(s.name==name) return &s;
	for(const Slot &s : items)
		if(_wcsicmp(s.name.c_str(), name.c_str())==0) return &s;
	return nullptr;
}

//---------------------------------------------------------------------------
//標準の Human68k が区別するのは、主部の先頭 8 バイトと拡張子だけ (大文字小文字は同じ)
static bool same_short_name(const uint8_t *a, const uint8_t *b)
{
	bool lead = false;		//Shift_JIS の 2 バイト目は大文字小文字の変換をしない
	for(int i=0; i<11; i++) {
		if(i==8) lead = false;
		uint8_t x = a[i], y = b[i];
		if(!lead) {
			if(x>='a' && x<='z') x -= 0x20;
			if(y>='a' && y<='z') y -= 0x20;
		}
		if(x!=y) return false;
		lead = !lead && ((x>=0x81 && x<=0x9f) || (x>=0xe0 && x<=0xfc) || (i==0 && x==0x05));
	}
	return true;
}

//---------------------------------------------------------------------------
static bool has_short_name(const std::vector<Slot> &items, const uint8_t *ent)
{
	for(const Slot &s : items)
		if(same_short_name(s.raw, ent)) return true;
	return false;
}

//---------------------------------------------------------------------------
//path の親ディレクトリを探す
Result Image::resolveParent(const std::wstring &path, int &vi, uint32_t &dirCluster, std::wstring &leaf)
{
	if(!writable) return Result::Unsupported;

	std::vector<std::wstring> parts;
	std::wstring part;
	for(wchar_t c : path + L"\\") {
		if(c!=L'\\' && c!=L'/') {
			part += c;
		}
		else if(!part.empty()) {
			parts.push_back(part);
			part.clear();
		}
	}

	size_t i = 0;
	vi = 0;
	if(vols.size()>1) {
		if(parts.empty()) return Result::NotFound;
		for(vi=0; vi<(int)vols.size(); vi++)
			if(_wcsicmp(parts[0].c_str(), (L"part" + std::to_wstring(vi + 1)).c_str())==0) break;
		if(vi==(int)vols.size()) return Result::NotFound;
		i = 1;
	}
	if(i>=parts.size()) return Result::BadName;
	if(!prepare(vols[vi], vi)) return Result::Broken;

	dirCluster = 0;
	for(; i + 1<parts.size(); i++) {
		std::vector<Slot> items;
		if(!scanDir(vols[vi], dirCluster, items)) return Result::IoError;
		const Slot *s = find_slot(items, parts[i]);
		if(!s) return Result::NotFound;
		if(!(s->raw[11] & 0x10) || le16(s->raw + 0x1a)<2) return Result::NotDir;
		dirCluster = le16(s->raw + 0x1a);
	}
	leaf = parts.back();
	return Result::Ok;
}

//---------------------------------------------------------------------------
//新しい項目の位置を用意する。足りなければサブディレクトリを伸ばす
//dataClusters 個の空きが残らない場合は、何も変更せずに NoSpace
Result Image::newSlot(Volume &v, uint32_t dirCluster, size_t dataClusters, uint64_t &off)
{
	std::vector<Slot> items;
	std::vector<uint64_t> frees, all;
	if(!scanDir(v, dirCluster, items, &frees, &all)) return Result::IoError;

	if(!frees.empty()) {
		if(freeClusters(v, dataClusters).size()<dataClusters) return Result::NoSpace;
		off = frees.front();
		//終端の項目を使う場合は、次の項目を新しい終端にする
		uint8_t first;
		if(!src->read(off, &first, 1)) return Result::IoError;
		auto it = std::find(all.begin(), all.end(), off);
		if(first==0x00 && it + 1!=all.end()) {
			uint8_t zero = 0;
			if(!src->write(*(it + 1), &zero, 1)) return Result::IoError;
			dirty = true;
		}
		return Result::Ok;
	}

	if(dirCluster==0) return Result::DirFull;
	std::vector<uint32_t> add = freeClusters(v, dataClusters + 1);
	if(add.size()<dataClusters + 1) return Result::NoSpace;
	add.resize(1);
	std::vector<uint32_t> cur = chain(v, dirCluster);
	if(!writeChain(v, add, nullptr, 0)) return Result::IoError;
	fatSet(v, cur.back(), add[0]);
	if(!flushFat(v)) return Result::IoError;
	off = v.dataOff + (uint64_t)(add[0] - 2) * v.bps * v.spc;
	return Result::Ok;
}

//---------------------------------------------------------------------------
Result Image::addFile(const std::wstring &path, const uint8_t *data, size_t len,
					  uint16_t date, uint16_t time, bool overwrite)
{
	int vi;
	uint32_t dir;
	std::wstring leaf;
	Result r = resolveParent(path, vi, dir, leaf);
	if(r!=Result::Ok) return r;
	Volume &v = vols[vi];

	std::vector<Slot> items;
	if(!scanDir(v, dir, items)) return Result::IoError;
	const Slot *old = find_slot(items, leaf);

	uint64_t csize = (uint64_t)v.bps * v.spc;
	if(len>(uint64_t)v.clusters * csize) return Result::NoSpace;
	size_t need = (size_t)((len + csize - 1) / csize);

	uint8_t ent[32];
	uint64_t off;
	std::vector<uint32_t> old_chain;
	if(old) {
		if(old->raw[11] & 0x10) return Result::IsDir;
		if(!overwrite) return Result::Exists;
		if(old->raw[11] & 0x01) return Result::ReadOnly;
		memcpy(ent, old->raw, 32);		//名前と属性は引き継ぐ
		off = old->off;
		old_chain = chain(v, le16(old->raw + 0x1a));
		//失敗しても元の内容が残るように、新しい内容は空きに書く
		if(freeClusters(v, need).size()<need) return Result::NoSpace;
	}
	else {
		if(!encodeName(leaf, ent)) return Result::BadName;
		if(!longNames && has_short_name(items, ent)) return Result::SameShortName;
		r = newSlot(v, dir, need, off);
		if(r!=Result::Ok) return r;
	}

	std::vector<uint32_t> cl = freeClusters(v, need);
	if(!writeChain(v, cl, data, len)) return Result::IoError;

	ent[11] |= 0x20;
	put16(ent + 0x16, time);
	put16(ent + 0x18, date);
	put16(ent + 0x1a, cl.empty()? 0 : cl[0]);
	put32(ent + 0x1c, (uint32_t)len);
	if(!src->write(off, ent, 32)) return Result::IoError;
	dirty = true;

	freeChain(v, old_chain);
	return flushFat(v)? Result::Ok : Result::IoError;
}

//---------------------------------------------------------------------------
Result Image::makeDir(const std::wstring &path, uint16_t date, uint16_t time)
{
	int vi;
	uint32_t dir;
	std::wstring leaf;
	Result r = resolveParent(path, vi, dir, leaf);
	if(r!=Result::Ok) return r;
	Volume &v = vols[vi];

	std::vector<Slot> items;
	if(!scanDir(v, dir, items)) return Result::IoError;
	if(find_slot(items, leaf)) return Result::Exists;

	uint8_t ent[32];
	if(!encodeName(leaf, ent)) return Result::BadName;
	if(!longNames && has_short_name(items, ent)) return Result::SameShortName;
	uint64_t off;
	r = newSlot(v, dir, 1, off);
	if(r!=Result::Ok) return r;

	std::vector<uint32_t> cl = freeClusters(v, 1);
	ent[11] = 0x10;
	put16(ent + 0x16, time);
	put16(ent + 0x18, date);
	put16(ent + 0x1a, cl[0]);

	//"." と ".."
	uint8_t dots[64] = {};
	for(int i=0; i<2; i++) {
		uint8_t *d = dots + i * 32;
		memcpy(d, ent, 32);
		memset(d, ' ', 11);
		memset(d + 12, 0, 10);
		memcpy(d, "..", i + 1);
		put16(d + 0x1a, (i==0)? cl[0] : dir);
	}
	if(!writeChain(v, cl, dots, sizeof(dots))) return Result::IoError;
	if(!src->write(off, ent, 32)) return Result::IoError;
	return src->flush()? Result::Ok : Result::IoError;
}

//---------------------------------------------------------------------------
//from の項目を、名前、属性、日時を変えずに複製する
Result Image::copySlot(Image &from, const Slot &s, uint32_t dirCluster, int depth)
{
	Volume &v = vols[0];
	const Volume &fv = from.vols[0];
	bool is_dir = (s.raw[11] & 0x10)!=0;
	uint32_t top  = le16(s.raw + 0x1a);
	uint32_t size = le32(s.raw + 0x1c);
	uint64_t csize = (uint64_t)v.bps * v.spc;

	std::vector<uint8_t> data;
	if(!is_dir && size>0) {
		if(size>(uint64_t)fv.clusters * csize || !from.readChain(fv, top, size, data)) return Result::Broken;
	}
	size_t need = is_dir? 1 : (size_t)((data.size() + csize - 1) / csize);

	uint64_t off;
	Result r = newSlot(v, dirCluster, need, off);
	if(r!=Result::Ok) return r;
	std::vector<uint32_t> cl = freeClusters(v, need);

	uint8_t ent[32];
	memcpy(ent, s.raw, 32);
	put16(ent + 0x1a, cl.empty()? 0 : cl[0]);
	if(is_dir) {
		uint8_t dots[64] = {};
		for(int i=0; i<2; i++) {
			uint8_t *d = dots + i * 32;
			memcpy(d, ent, 32);
			memset(d, ' ', 11);
			memset(d + 12, 0, 10);
			memcpy(d, "..", i + 1);
			d[11] = 0x10;
			put16(d + 0x1a, (i==0)? cl[0] : dirCluster);
		}
		if(!writeChain(v, cl, dots, sizeof(dots))) return Result::IoError;
	}
	else if(!writeChain(v, cl, data.data(), data.size())) return Result::IoError;
	if(!src->write(off, ent, 32)) return Result::IoError;
	dirty = true;

	if(is_dir && top>=2) {
		if(depth>=MAX_TREE) return Result::Broken;
		std::vector<Slot> items;
		if(!from.scanDir(fv, top, items)) return Result::IoError;
		for(const Slot &x : items) {
			r = copySlot(from, x, cl[0], depth + 1);
			if(r!=Result::Ok) return r;
		}
	}
	return Result::Ok;
}

//---------------------------------------------------------------------------
Result Image::copySystem(Image &from, bool allFiles)
{
	if(!writable || vols.size()!=1 || from.vols.size()!=1) return Result::NotSystem;
	const Volume &v = vols[0], &fv = from.vols[0];
	//2HD 同士は構成が同じであること。HDD (パーティション) には、ファイルだけを複製する
	bool hdd = (v.base!=0);
	if(fv.base!=0 || (!hdd && (v.bps!=fv.bps || v.spc!=fv.spc || v.clusters!=fv.clusters
		|| v.rootEntries!=fv.rootEntries))) return Result::NotSystem;

	std::vector<uint8_t> boot(v.bps);
	if(!from.src->read(0, boot.data(), boot.size()) || boot[0]!=0x60) return Result::NotSystem;

	std::vector<Slot> items;
	if(!from.scanDir(fv, 0, items)) return Result::IoError;
	const char *first[] = { "HUMAN   SYS", "COMMAND X  " };
	std::vector<const Slot*> order;
	for(const char *name : first)
		for(const Slot &s : items)
			if(_strnicmp((const char*)s.raw, name, 11)==0) order.push_back(&s);
	//HUMAN.SYS は必須
	if(order.empty() || _strnicmp((const char*)order[0]->raw, first[0], 11)!=0) return Result::NotSystem;
	if(allFiles) {
		for(const Slot &s : items)
			if(_strnicmp((const char*)s.raw, first[0], 11)!=0 && _strnicmp((const char*)s.raw, first[1], 11)!=0)
				order.push_back(&s);
	}

	if(!prepare(vols[0], 0)) return Result::Broken;
	for(const Slot *s : order) {
		Result r = copySlot(from, *s, 0, 0);
		if(r!=Result::Ok) return r;
	}
	//HDD の起動コードは、作成時に書いてある
	if(!hdd && !src->write(0, boot.data(), boot.size())) return Result::IoError;
	dirty = true;
	return Result::Ok;
}

//---------------------------------------------------------------------------
//ディレクトリ以下で使っているクラスタを集める
Result Image::collect(const Volume &v, uint32_t cluster, int depth, std::set<uint32_t> &visited,
					  std::vector<uint32_t> &clusters)
{
	if(depth>MAX_TREE || !visited.insert(cluster).second) return Result::Broken;
	std::vector<Slot> items;
	if(!scanDir(v, cluster, items)) return Result::IoError;
	for(const Slot &s : items) {
		if(s.raw[11] & 0x01) return Result::ReadOnly;
		uint32_t top = le16(s.raw + 0x1a);
		if(top<2) continue;
		if(s.raw[11] & 0x10) {
			Result r = collect(v, top, depth + 1, visited, clusters);
			if(r!=Result::Ok) return r;
		}
		std::vector<uint32_t> cl = chain(v, top);
		clusters.insert(clusters.end(), cl.begin(), cl.end());
	}
	return Result::Ok;
}

//---------------------------------------------------------------------------
Result Image::remove(const std::wstring &path, bool recursive)
{
	int vi;
	uint32_t dir;
	std::wstring leaf;
	Result r = resolveParent(path, vi, dir, leaf);
	if(r!=Result::Ok) return r;
	Volume &v = vols[vi];

	std::vector<Slot> items;
	if(!scanDir(v, dir, items)) return Result::IoError;
	const Slot *s = find_slot(items, leaf);
	if(!s) return Result::NotFound;
	if(s->raw[11] & 0x01) return Result::ReadOnly;

	uint32_t top = le16(s->raw + 0x1a);
	std::vector<uint32_t> clusters = chain(v, top);
	if((s->raw[11] & 0x10) && top>=2) {
		std::vector<Slot> sub;
		if(!scanDir(v, top, sub)) return Result::IoError;
		if(!sub.empty() && !recursive) return Result::NotEmpty;
		std::set<uint32_t> visited;
		r = collect(v, top, 0, visited, clusters);
		if(r!=Result::Ok) return r;
	}

	//先に項目を消してから、クラスタを解放する
	uint8_t mark = 0xe5;
	if(!src->write(s->off, &mark, 1) || !src->flush()) return Result::IoError;
	dirty = true;
	freeChain(v, clusters);
	return flushFat(v)? Result::Ok : Result::IoError;
}

//---------------------------------------------------------------------------
//"a\\b\\" のような区切りをそろえる
static std::wstring normalize(const std::wstring &path)
{
	std::wstring out;
	for(wchar_t c : path) {
		if(c==L'/') c = L'\\';
		if(c==L'\\' && (out.empty() || out.back()==L'\\')) continue;
		out += c;
	}
	if(!out.empty() && out.back()==L'\\') out.pop_back();
	return out;
}

//---------------------------------------------------------------------------
Result Image::rename(const std::wstring &from, const std::wstring &to)
{
	std::wstring src_path = normalize(from), dst_path = normalize(to);
	int vi, vi2;
	uint32_t dir, dir2;
	std::wstring leaf, leaf2;
	Result r = resolveParent(src_path, vi, dir, leaf);
	if(r!=Result::Ok) return r;
	r = resolveParent(dst_path, vi2, dir2, leaf2);
	if(r!=Result::Ok) return r;
	if(vi!=vi2) return Result::Unsupported;
	Volume &v = vols[vi];

	std::vector<Slot> items;
	if(!scanDir(v, dir, items)) return Result::IoError;
	const Slot *s = find_slot(items, leaf);
	if(!s) return Result::NotFound;
	if(s->raw[11] & 0x01) return Result::ReadOnly;
	Slot old = *s;
	bool is_dir = (old.raw[11] & 0x10)!=0;

	//自分の下には移動できない
	if(is_dir && dst_path.size()>src_path.size() && dst_path[src_path.size()]==L'\\'
		&& _wcsnicmp(dst_path.c_str(), src_path.c_str(), src_path.size())==0) return Result::Unsupported;

	std::vector<Slot> dst_items;
	if(!scanDir(v, dir2, dst_items)) return Result::IoError;
	const Slot *d = find_slot(dst_items, leaf2);
	if(d && d->off!=old.off) return Result::Exists;

	uint8_t ent[32];
	memcpy(ent, old.raw, 32);
	//名前を変えない移動は、元のバイト列をそのまま使う
	if(leaf2!=old.name) {
		uint8_t name[32];
		if(!encodeName(leaf2, name)) return Result::BadName;
		memcpy(ent, name, 11);
		memcpy(ent + 12, name + 12, 10);
	}
	if(!longNames) {
		for(const Slot &x : dst_items)
			if(x.off!=old.off && same_short_name(x.raw, ent)) return Result::SameShortName;
	}

	if(dir==dir2) {
		if(!src->write(old.off, ent, 32)) return Result::IoError;
		dirty = true;
		return src->flush()? Result::Ok : Result::IoError;
	}

	uint64_t off;
	r = newSlot(v, dir2, 0, off);
	if(r!=Result::Ok) return r;
	if(!src->write(off, ent, 32)) return Result::IoError;
	uint8_t mark = 0xe5;
	if(!src->write(old.off, &mark, 1)) return Result::IoError;
	dirty = true;

	//移動したディレクトリの ".." を新しい親にする
	uint32_t top = le16(old.raw + 0x1a);
	if(is_dir && top>=2) {
		uint8_t dots[32];
		uint64_t pos = v.dataOff + (uint64_t)(top - 2) * v.bps * v.spc + 32;
		if(!src->read(pos, dots, 32)) return Result::IoError;
		if(memcmp(dots, "..         ", 11)==0) {
			put16(dots + 0x1a, dir2);
			if(!src->write(pos, dots, 32)) return Result::IoError;
		}
	}
	return src->flush()? Result::Ok : Result::IoError;
}

//---------------------------------------------------------------------------
static void dos_time(const FILETIME &ft, uint16_t &date, uint16_t &time)
{
	FILETIME local;
	WORD d = 0, t = 0;
	::FileTimeToLocalFileTime(&ft, &local);
	if(!::FileTimeToDosDateTime(&local, &d, &t)) d = t = 0;
	date = d;
	time = t;
}

//---------------------------------------------------------------------------
Result Image::addHostFile(const std::wstring &path, const wchar_t *hostFile, bool overwrite)
{
	WIN32_FILE_ATTRIBUTE_DATA a;
	if(!::GetFileAttributesExW(hostFile, GetFileExInfoStandard, &a)) return Result::IoError;
	uint64_t len = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
	if(len>0x7fffffff) return Result::NoSpace;

	FILE *fp = _wfopen(hostFile, L"rb");
	if(!fp) return Result::IoError;
	std::vector<uint8_t> data((size_t)len);
	bool ok = data.empty() || fread(data.data(), 1, data.size(), fp)==data.size();
	fclose(fp);
	if(!ok) return Result::IoError;

	uint16_t date, time;
	dos_time(a.ftLastWriteTime, date, time);
	return addFile(path, data.data(), data.size(), date, time, overwrite);
}

//---------------------------------------------------------------------------
Result Image::makeHostDir(const std::wstring &path, const wchar_t *hostDir)
{
	FILETIME ft;
	::GetSystemTimeAsFileTime(&ft);
	WIN32_FILE_ATTRIBUTE_DATA a;
	if(hostDir && ::GetFileAttributesExW(hostDir, GetFileExInfoStandard, &a)) ft = a.ftLastWriteTime;
	uint16_t date, time;
	dos_time(ft, date, time);
	return makeDir(path, date, time);
}

} // namespace x68k
