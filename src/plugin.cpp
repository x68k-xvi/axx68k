//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// axx68k.sph : X68000 ディスクイメージ用 Susie 64bit 書庫プラグイン
//----------------------------------------------------------------------//
#include <windows.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
#include <mutex>
#include "x68kimg.h"

#define SPI_SUCCESS			0
#define SPI_NOT_IMPLEMENTED	(-1)
#define SPI_USER_CANCEL		1
#define SPI_UNKNOWN_FORMAT	2
#define SPI_DATA_BROKEN		3
#define SPI_NO_MEMORY		4
#define SPI_MEMORY_ERROR	5
#define SPI_FILE_READ_ERROR	6
#define SPI_FILE_WRITE_ERROR	7
#define SPI_OTHER_ERROR		8

#define SPI_SOURCE_MASK		0x0007		//0 = ファイル
#define SPI_DEST_MEMORY		0x0100

#define SPI_EXPORT extern "C" __declspec(dllexport)

//---------------------------------------------------------------------------
//本体 (NyanFi の spiunit.h) と同じ 8 バイト境界のレイアウト
#pragma pack(push, 8)
struct fileInfo {
	unsigned char method[8];
	unsigned __int64 position, compsize, filesize;
	__time64_t timestamp;
	char path[200];
	char filename[200];
	unsigned long crc;
};
struct fileInfoW {
	unsigned char method[8];
	unsigned __int64 position, compsize, filesize;
	__time64_t timestamp;
	wchar_t path[200];
	wchar_t filename[200];
	unsigned long crc;
};
#pragma pack(pop)

static_assert(sizeof(fileInfo)==448,  "fileInfo size mismatch");
static_assert(sizeof(fileInfoW)==848, "fileInfoW size mismatch");

typedef int (CALLBACK *SPI_PROGRESS)(int, int, LONG_PTR);

//---------------------------------------------------------------------------
//直前に開いたイメージの一覧を使い回す (展開のたびに解析し直さない)
namespace {
struct Cache {
	std::wstring name;
	ULONGLONG stamp = 0, size = 0;
	x68k::Image image;
	std::vector<x68k::Entry> entries;
	bool ok = false;
};
Cache g_cache;
std::mutex g_lock;

//---------------------------------------------------------------------------
int load(const wchar_t *fnam)
{
	WIN32_FILE_ATTRIBUTE_DATA a;
	if(!::GetFileAttributesExW(fnam, GetFileExInfoStandard, &a)) return SPI_FILE_READ_ERROR;
	ULONGLONG stamp = ((ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
	ULONGLONG size  = ((ULONGLONG)a.nFileSizeHigh << 32) | a.nFileSizeLow;

	if(g_cache.ok && g_cache.name==fnam && g_cache.stamp==stamp && g_cache.size==size) return SPI_SUCCESS;

	g_cache.ok = false;
	g_cache.entries.clear();
	if(!g_cache.image.open(fnam)) return SPI_UNKNOWN_FORMAT;
	g_cache.image.list(g_cache.entries);
	//ファイルを開いたままにしない (一覧だけ保持し、展開時に開き直す)
	g_cache.image = x68k::Image();
	g_cache.name  = fnam;
	g_cache.stamp = stamp;
	g_cache.size  = size;
	g_cache.ok    = true;
	return SPI_SUCCESS;
}

//---------------------------------------------------------------------------
__time64_t to_time(uint16_t date, uint16_t tm_)
{
	struct tm t = {};
	t.tm_year = (date >> 9) + 80;
	t.tm_mon  = ((date >> 5) & 0x0f) - 1;
	t.tm_mday = date & 0x1f;
	t.tm_hour = tm_ >> 11;
	t.tm_min  = (tm_ >> 5) & 0x3f;
	t.tm_sec  = (tm_ & 0x1f) * 2;
	t.tm_isdst = -1;
	if(date==0 || t.tm_mon<0 || t.tm_mon>11 || t.tm_mday==0) return 0;
	__time64_t r = _mktime64(&t);
	return (r<0)? 0 : r;
}

//---------------------------------------------------------------------------
void set_info(fileInfoW &f, const x68k::Entry &e, size_t pos)
{
	memcpy(f.method, "X68K", 4);
	f.position  = pos;
	f.compsize  = e.size;
	f.filesize  = e.size;
	f.timestamp = to_time(e.date, e.time);
	wcsncpy(f.path, e.path.c_str(), 199);
	wcsncpy(f.filename, e.name.c_str(), 199);
}

//---------------------------------------------------------------------------
void to_ansi(const fileInfoW &w, fileInfo &a)
{
	memcpy(a.method, w.method, sizeof(a.method));
	a.position  = w.position;
	a.compsize  = w.compsize;
	a.filesize  = w.filesize;
	a.timestamp = w.timestamp;
	::WideCharToMultiByte(CP_ACP, 0, w.path, -1, a.path, sizeof(a.path) - 1, NULL, NULL);
	::WideCharToMultiByte(CP_ACP, 0, w.filename, -1, a.filename, sizeof(a.filename) - 1, NULL, NULL);
}

//---------------------------------------------------------------------------
std::wstring from_ansi(const char *s)
{
	int n = ::MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
	if(n<=1) return std::wstring();
	std::wstring w(n - 1, L'\0');
	::MultiByteToWideChar(CP_ACP, 0, s, -1, &w[0], n);
	return w;
}

//---------------------------------------------------------------------------
//position の項目を読み出す
int read_entry(const wchar_t *src, size_t pos, std::vector<uint8_t> &data, std::wstring &name)
{
	std::lock_guard<std::mutex> lock(g_lock);
	int res = load(src);
	if(res!=SPI_SUCCESS) return res;
	if(pos>=g_cache.entries.size()) return SPI_OTHER_ERROR;
	const x68k::Entry &e = g_cache.entries[pos];
	x68k::Image img;
	if(!img.open(src)) return SPI_FILE_READ_ERROR;
	if(!img.extract(e, data)) return SPI_DATA_BROKEN;
	name = e.name;
	return SPI_SUCCESS;
}

const wchar_t *INFO[] = {
	L"00AM",
	L"X68000 disk image plug-in 0.6",
	L"*.xdf;*.hdf;*.hds;*.dim;*.d88",
	L"X68000 ディスクイメージ"
};


//---------------------------------------------------------------------------
//sph と同じ場所の axx68k.ini で [UserSetting] LongNames=1 とすると、
//主部の先頭 8 文字が同じ名前も追加する (TwentyOne.x 環境向け)
bool use_long_names()
{
	HMODULE h = NULL;
	wchar_t path[MAX_PATH];
	if(!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			(LPCWSTR)&g_cache, &h)) return false;
	DWORD n = ::GetModuleFileNameW(h, path, MAX_PATH);
	if(n==0 || n>=MAX_PATH) return false;
	std::wstring ini = path;
	size_t dot = ini.find_last_of(L'.');
	if(dot==std::wstring::npos) return false;
	ini.replace(dot, std::wstring::npos, L".ini");
	return ::GetPrivateProfileIntW(L"UserSetting", L"LongNames", 0, ini.c_str())!=0;
}

} // namespace

//---------------------------------------------------------------------------
//書き込み (Susie の仕様にはない独自の export)
//  ArcWriteOpenW で開き、操作をまとめて行って ArcWriteCloseW で確定する。
//  戻り値は x68k::Result の値 (0 が成功)。path は書庫内の "dir\name" の形
//---------------------------------------------------------------------------
namespace {
int to_code(x68k::Result r) { return (int)r; }
const int CODE_OTHER = (int)x68k::Result::IoError;
}

SPI_EXPORT int __stdcall ArcWriteOpenW(LPCWSTR arc, void **handle)
{
	if(!arc || !handle) return CODE_OTHER;
	*handle = NULL;
	try {
		std::unique_ptr<x68k::Image> img(new x68k::Image());
		//直前に読んでいたプロセスが閉じるまで少し待つ
		x68k::Result r = x68k::Result::IoError;
		for(int i=0; i<5; i++) {
			r = img->openForWrite(arc);
			if(r!=x68k::Result::IoError) break;
			::Sleep(200);
		}
		if(r!=x68k::Result::Ok) return to_code(r);
		img->allowLongNames(use_long_names());
		*handle = img.release();
		return 0;
	}
	catch(...) {
		return CODE_OTHER;
	}
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall ArcWriteAddW(void *handle, LPCWSTR path, LPCWSTR hostFile, int overwrite)
{
	if(!handle || !path || !hostFile) return CODE_OTHER;
	try {
		return to_code(((x68k::Image*)handle)->addHostFile(path, hostFile, overwrite!=0));
	}
	catch(...) {
		return CODE_OTHER;
	}
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall ArcWriteMkDirW(void *handle, LPCWSTR path, LPCWSTR hostDir)
{
	if(!handle || !path) return CODE_OTHER;
	try {
		return to_code(((x68k::Image*)handle)->makeHostDir(path, hostDir));
	}
	catch(...) {
		return CODE_OTHER;
	}
}
//---------------------------------------------------------------------------
//ディレクトリは中身ごと削除する
SPI_EXPORT int __stdcall ArcWriteDeleteW(void *handle, LPCWSTR path)
{
	if(!handle || !path) return CODE_OTHER;
	try {
		return to_code(((x68k::Image*)handle)->remove(path, true));
	}
	catch(...) {
		return CODE_OTHER;
	}
}
//---------------------------------------------------------------------------
//空のディレクトリ (またはファイル) だけを削除する
SPI_EXPORT int __stdcall ArcWriteRmDirW(void *handle, LPCWSTR path)
{
	if(!handle || !path) return CODE_OTHER;
	try {
		return to_code(((x68k::Image*)handle)->remove(path, false));
	}
	catch(...) {
		return CODE_OTHER;
	}
}
//---------------------------------------------------------------------------
//改名と、同じパーティション内の移動
SPI_EXPORT int __stdcall ArcWriteRenameW(void *handle, LPCWSTR from, LPCWSTR to)
{
	if(!handle || !from || !to) return CODE_OTHER;
	try {
		return to_code(((x68k::Image*)handle)->rename(from, to));
	}
	catch(...) {
		return CODE_OTHER;
	}
}
//---------------------------------------------------------------------------
//commit が 0 なら、メモリ上で編集している分は捨てる
SPI_EXPORT int __stdcall ArcWriteCloseW(void *handle, int commit)
{
	if(!handle) return CODE_OTHER;
	int res = 0;
	try {
		std::unique_ptr<x68k::Image> img((x68k::Image*)handle);
		if(commit) res = to_code(img->commit());
	}
	catch(...) {
		res = CODE_OTHER;
	}
	std::lock_guard<std::mutex> lock(g_lock);
	g_cache.ok = false;		//一覧を読み直す
	return res;
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall ArcWriteErrorTextW(int code, LPWSTR buf, int buflen)
{
	if(!buf || buflen<=0) return 0;
	wcsncpy(buf, x68k::resultText((x68k::Result)code), buflen - 1);
	buf[buflen - 1] = L'\0';
	return (int)wcslen(buf);
}

//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall GetPluginInfoW(int infono, LPWSTR buf, int buflen)
{
	if(infono<0 || infono>3 || !buf || buflen<=0) return 0;
	wcsncpy(buf, INFO[infono], buflen - 1);
	buf[buflen - 1] = L'\0';
	return (int)wcslen(buf);
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall GetPluginInfo(int infono, LPSTR buf, int buflen)
{
	if(infono<0 || infono>3 || !buf || buflen<=0) return 0;
	int n = ::WideCharToMultiByte(CP_ACP, 0, INFO[infono], -1, buf, buflen, NULL, NULL);
	return (n>0)? n - 1 : 0;
}

//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall IsSupportedW(LPCWSTR filename, DWORD_PTR)
{
	try {
		x68k::Image img;
		return (filename && img.open(filename))? 1 : 0;
	}
	catch(...) {
		return 0;
	}
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall IsSupported(LPCSTR filename, DWORD_PTR dw)
{
	return filename? IsSupportedW(from_ansi(filename).c_str(), dw) : 0;
}

//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall GetArchiveInfoW(LPCWSTR buf, INT_PTR, unsigned int flag, HLOCAL *lphInf)
{
	if((flag & SPI_SOURCE_MASK)!=0) return SPI_NOT_IMPLEMENTED;
	if(!buf || !lphInf) return SPI_OTHER_ERROR;
	*lphInf = NULL;
	try {
		std::lock_guard<std::mutex> lock(g_lock);
		int res = load(buf);
		if(res!=SPI_SUCCESS) return res;
		size_t n = g_cache.entries.size();
		//末尾は method[0]==0 の項目
		fileInfoW *f = (fileInfoW*)::LocalAlloc(LPTR, (n + 1) * sizeof(fileInfoW));
		if(!f) return SPI_NO_MEMORY;
		for(size_t i=0; i<n; i++) set_info(f[i], g_cache.entries[i], i);
		*lphInf = (HLOCAL)f;
		return SPI_SUCCESS;
	}
	catch(...) {
		return SPI_OTHER_ERROR;
	}
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall GetArchiveInfo(LPCSTR buf, INT_PTR len, unsigned int flag, HLOCAL *lphInf)
{
	if((flag & SPI_SOURCE_MASK)!=0) return SPI_NOT_IMPLEMENTED;
	if(!buf || !lphInf) return SPI_OTHER_ERROR;
	*lphInf = NULL;
	HLOCAL hw = NULL;
	int res = GetArchiveInfoW(from_ansi(buf).c_str(), len, flag, &hw);
	if(res!=SPI_SUCCESS) return res;
	const fileInfoW *w = (const fileInfoW*)hw;
	size_t n = 0;
	while(w[n].method[0]) n++;
	fileInfo *a = (fileInfo*)::LocalAlloc(LPTR, (n + 1) * sizeof(fileInfo));
	if(a) {
		for(size_t i=0; i<n; i++) to_ansi(w[i], a[i]);
		*lphInf = (HLOCAL)a;
	}
	::LocalFree(hw);
	return a? SPI_SUCCESS : SPI_NO_MEMORY;
}

//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall GetFileInfoW(LPCWSTR buf, INT_PTR len, LPCWSTR filename, unsigned int flag, fileInfoW *lpInfo)
{
	if(!filename || !lpInfo) return SPI_OTHER_ERROR;
	HLOCAL h = NULL;
	int res = GetArchiveInfoW(buf, len, flag & SPI_SOURCE_MASK, &h);
	if(res!=SPI_SUCCESS) return res;
	res = SPI_OTHER_ERROR;
	for(const fileInfoW *f = (const fileInfoW*)h; f->method[0]; f++) {
		std::wstring full = std::wstring(f->path) + f->filename;
		if(_wcsicmp(full.c_str(), filename)==0) {
			*lpInfo = *f;
			res = SPI_SUCCESS;
			break;
		}
	}
	::LocalFree(h);
	return res;
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall GetFileInfo(LPCSTR buf, INT_PTR len, LPCSTR filename, unsigned int flag, fileInfo *lpInfo)
{
	if(!buf || !filename || !lpInfo) return SPI_OTHER_ERROR;
	fileInfoW w = {};
	int res = GetFileInfoW(from_ansi(buf).c_str(), len, from_ansi(filename).c_str(), flag, &w);
	if(res==SPI_SUCCESS) to_ansi(w, *lpInfo);
	return res;
}

//---------------------------------------------------------------------------
//src の len は GetArchiveInfo の position
//dest は、メモリ出力なら HLOCAL の格納先、ファイル出力なら出力先フォルダ
SPI_EXPORT int __stdcall GetFileW(LPCWSTR src, INT_PTR len, LPWSTR dest, unsigned int flag,
	SPI_PROGRESS progress, LONG_PTR lData)
{
	if((flag & SPI_SOURCE_MASK)!=0) return SPI_NOT_IMPLEMENTED;
	if(!src || !dest || len<0) return SPI_OTHER_ERROR;
	try {
		if(progress && progress(0, 1, lData)!=0) return SPI_USER_CANCEL;
		std::vector<uint8_t> data;
		std::wstring name;
		int res = read_entry(src, (size_t)len, data, name);
		if(res!=SPI_SUCCESS) return res;

		if(flag & SPI_DEST_MEMORY) {
			HLOCAL h = ::LocalAlloc(LMEM_FIXED, data.size());
			if(!h) return SPI_NO_MEMORY;
			if(!data.empty()) memcpy((void*)h, data.data(), data.size());
			*(HLOCAL*)dest = h;
		}
		else {
			std::wstring path = dest;
			if(!path.empty() && path.back()!=L'\\') path += L'\\';
			path += name;
			FILE *fp = _wfopen(path.c_str(), L"wb");
			if(!fp) return SPI_FILE_WRITE_ERROR;
			bool ok = data.empty() || fwrite(data.data(), 1, data.size(), fp)==data.size();
			if(fclose(fp)!=0) ok = false;
			if(!ok) return SPI_FILE_WRITE_ERROR;
		}
		if(progress) progress(1, 1, lData);
		return SPI_SUCCESS;
	}
	catch(...) {
		return SPI_OTHER_ERROR;
	}
}
//---------------------------------------------------------------------------
SPI_EXPORT int __stdcall GetFile(LPCSTR src, INT_PTR len, LPSTR dest, unsigned int flag,
	SPI_PROGRESS progress, LONG_PTR lData)
{
	if(!src || !dest) return SPI_OTHER_ERROR;
	if(flag & SPI_DEST_MEMORY) return GetFileW(from_ansi(src).c_str(), len, (LPWSTR)dest, flag, progress, lData);
	return GetFileW(from_ansi(src).c_str(), len, &from_ansi(dest)[0], flag, progress, lData);
}
//---------------------------------------------------------------------------
