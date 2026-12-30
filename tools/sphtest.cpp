//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// axx68k.sph の確認用
//   sphtest <plugin.sph> <image> [出力先]
//   出力先を指定すると全ファイルを展開する (出力先は空のフォルダを指定)
//----------------------------------------------------------------------//
#include <windows.h>
#include <stdio.h>
#include <time.h>
#include <string>

#pragma pack(push, 8)
struct fileInfoW {
	unsigned char method[8];
	unsigned __int64 position, compsize, filesize;
	__time64_t timestamp;
	wchar_t path[200];
	wchar_t filename[200];
	unsigned long crc;
};
#pragma pack(pop)

typedef int (__stdcall *F_Sup)(LPCWSTR, DWORD_PTR);
typedef int (__stdcall *F_Arc)(LPCWSTR, INT_PTR, unsigned int, HLOCAL*);
typedef int (__stdcall *F_Get)(LPCWSTR, INT_PTR, LPWSTR, unsigned int, void*, LONG_PTR);

//---------------------------------------------------------------------------
static void put(const wchar_t *s)
{
	char buf[1024] = {};
	::WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, sizeof(buf) - 1, NULL, NULL);
	fputs(buf, stdout);
}

//---------------------------------------------------------------------------
int wmain(int argc, wchar_t **argv)
{
	if(argc<3) {
		puts("usage: sphtest plugin.sph image [outdir]");
		return 1;
	}
	HMODULE h = ::LoadLibraryW(argv[1]);
	if(!h) {
		puts("LoadLibrary failed");
		return 1;
	}
	F_Sup sup = (F_Sup)::GetProcAddress(h, "IsSupportedW");
	F_Arc arc = (F_Arc)::GetProcAddress(h, "GetArchiveInfoW");
	F_Get get = (F_Get)::GetProcAddress(h, "GetFileW");
	if(!sup || !arc || !get) {
		puts("export not found");
		return 1;
	}

	printf("supported=%d\n", sup(argv[2], 0));
	HLOCAL hinf = NULL;
	int res = arc(argv[2], 0, 0, &hinf);
	printf("GetArchiveInfoW=%d\n", res);
	if(res!=0) return 1;

	int n_file = 0, n_dir = 0, n_err = 0;
	unsigned __int64 total = 0;
	for(const fileInfoW *f = (const fileInfoW*)hinf; f->method[0]; f++) {
		bool is_dir = !f->filename[0];
		struct tm t = {};
		if(f->timestamp) _localtime64_s(&t, &f->timestamp);
		printf("%10llu %04d-%02d-%02d %02d:%02d:%02d ", f->filesize,
			t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
		put(f->path);
		put(f->filename);
		puts("");
		(is_dir? n_dir : n_file)++;

		if(argc<4) continue;
		std::wstring dir = std::wstring(argv[3]) + L"\\" + f->path;
		for(size_t i=wcslen(argv[3]) + 1; i<dir.size(); i++)
			if(dir[i]==L'\\') ::CreateDirectoryW(dir.substr(0, i).c_str(), NULL);
		if(is_dir) continue;

		HLOCAL mem = NULL;
		if(get(argv[2], (INT_PTR)f->position, (LPWSTR)&mem, 0x100, NULL, 0)!=0) {
			n_err++;
			continue;
		}
		size_t sz = (f->filesize>0)? ::LocalSize(mem) : 0;
		if(sz!=f->filesize) n_err++;
		FILE *fp = _wfopen((dir + f->filename).c_str(), L"wb");
		if(fp) {
			if(sz) fwrite((void*)mem, 1, sz, fp);
			fclose(fp);
			total += sz;
		}
		else n_err++;
		::LocalFree(mem);
	}
	::LocalFree(hinf);
	printf("files=%d dirs=%d extracted=%llu errors=%d\n", n_file, n_dir, total, n_err);
	return (n_err>0)? 1 : 0;
}
