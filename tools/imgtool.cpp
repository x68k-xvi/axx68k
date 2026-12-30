//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// imgtool : X68000 ディスクイメージの確認と書き込み
//----------------------------------------------------------------------//
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <string>
#include <vector>
#include "../src/x68kimg.h"

using x68k::Result;

//---------------------------------------------------------------------------
static int usage()
{
	wprintf(L"imgtool new   <イメージ> [-sys <起動ディスク>] [-all] [-nofiles] [-mb 容量]  (XDF / DIM / D88 / HDF / HDS)\n"
			L"imgtool ls    <イメージ>\n"
			L"imgtool check <イメージ>\n"
			L"imgtool get   <イメージ> <イメージ内のファイル> <出力ファイル>\n"
			L"imgtool add   <イメージ> <ファイルかフォルダ> [イメージ内のフォルダ] [-f] [-21]  (-f: 上書き)\n"
			L"imgtool mkdir <イメージ> <イメージ内のフォルダ> [-21]\n"
			L"imgtool ren   <イメージ> <イメージ内の名前> <新しい名前 (フォルダ付き)> [-21]\n"
			L"imgtool del   <イメージ> <イメージ内の名前> [-r]  (-r: 中身ごと削除)\n"
			L"-21: TwentyOne.x 環境向け。先頭 8 文字と拡張子が同じ名前も追加する\n"
			L"書き込めるのは XDF / HDF / HDS / DIM / D88 です。事前にイメージの複製を作ってください。\n");
	return 1;
}

//---------------------------------------------------------------------------
static int fail(const std::wstring &what, Result r)
{
	wprintf(L"%ls: %ls\n", what.c_str(), x68k::resultText(r));
	return 1;
}

//---------------------------------------------------------------------------
//ホストのファイルかフォルダを dest に追加する
static void add_item(x68k::Image &img, const std::wstring &host, const std::wstring &dest,
					 bool overwrite, int &ok, int &ng)
{
	WIN32_FILE_ATTRIBUTE_DATA a;
	if(!::GetFileAttributesExW(host.c_str(), GetFileExInfoStandard, &a)) {
		wprintf(L"%ls: 読めません\n", host.c_str());
		ng++;
		return;
	}
	if(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
		if(a.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return;	//リンクはたどらない
		Result r = img.makeHostDir(dest, host.c_str());
		if(r!=Result::Ok && r!=Result::Exists) {
			fail(dest, r);
			ng++;
			return;
		}
		if(r==Result::Ok) ok++;
		WIN32_FIND_DATAW f;
		HANDLE h = ::FindFirstFileW((host + L"\\*").c_str(), &f);
		if(h==INVALID_HANDLE_VALUE) return;
		do {
			if(wcscmp(f.cFileName, L".")==0 || wcscmp(f.cFileName, L"..")==0) continue;
			add_item(img, host + L"\\" + f.cFileName, dest + L"\\" + f.cFileName, overwrite, ok, ng);
		} while(::FindNextFileW(h, &f));
		::FindClose(h);
		return;
	}

	Result r = img.addHostFile(dest, host.c_str(), overwrite);
	if(r!=Result::Ok) {
		fail(dest, r);
		ng++;
	}
	else ok++;
}

//---------------------------------------------------------------------------
int wmain(int argc, wchar_t **argv)
{
	_setmode(_fileno(stdout), _O_U8TEXT);
	if(argc<3) return usage();
	std::wstring cmd = argv[1];
	const wchar_t *image = argv[2];

	//新規作成
	if(cmd==L"new") {
		const wchar_t *sys = nullptr;
		bool all = false;
		int mb = 0;			//HDD の容量
		bool files = true;	//false は、起動コードだけ書く (HDS)
		for(int i=3; i<argc; i++) {
			if(wcscmp(argv[i], L"-sys")==0 && i + 1<argc) sys = argv[++i];
			else if(wcscmp(argv[i], L"-all")==0) all = true;
			else if(wcscmp(argv[i], L"-mb")==0 && i + 1<argc) mb = _wtoi(argv[++i]);
			else if(wcscmp(argv[i], L"-nofiles")==0) files = false;
			else return usage();
		}
		if(mb==0)
			mb = (wcslen(image)>4 && _wcsicmp(image + wcslen(image) - 4, L".hds")==0)? 100 : 20;
		Result r = x68k::createImage(image, sys, all, mb, files);
		if(r!=Result::Ok) return fail(image, r);
		wprintf(L"作成しました: %ls\n", image);
		if(!sys && wcslen(image)>4 && _wcsicmp(image + wcslen(image) - 4, L".hds")==0)
			wprintf(L"SCSI ドライバが無いので、X68000 では FORMAT.X で初期化してから使ってください\n");
		return 0;
	}

	std::vector<std::wstring> args;
	bool force = false, recursive = false, long_names = false;
	for(int i=3; i<argc; i++) {
		if(wcscmp(argv[i], L"-f")==0) force = true;
		else if(wcscmp(argv[i], L"-r")==0) recursive = true;
		else if(wcscmp(argv[i], L"-21")==0) long_names = true;
		else args.push_back(argv[i]);
	}

	x68k::Image img;

	if(cmd==L"ls" || cmd==L"get" || cmd==L"check") {
		if(!img.open(image)) {
			wprintf(L"%ls: 読めない形式です\n", image);
			return 1;
		}
		if(cmd==L"check") {
			x68k::CheckResult res;
			img.check(res);
			for(const auto &s : res.errors)   wprintf(L"エラー: %ls\n", s.c_str());
			for(const auto &s : res.warnings) wprintf(L"警告: %ls\n", s.c_str());
			wprintf(L"エラー %zu 件、警告 %zu 件\n", res.errors.size(), res.warnings.size());
			return res.errors.empty()? 0 : 1;
		}
		std::vector<x68k::Entry> list;
		img.list(list);
		if(cmd==L"ls") {
			for(const auto &e : list)
				wprintf(L"%10llu  %ls%ls\n", (unsigned long long)e.size, e.path.c_str(), e.name.c_str());
			return 0;
		}
		if(args.size()!=2) return usage();
		for(const auto &e : list) {
			if(e.name.empty() || _wcsicmp((e.path + e.name).c_str(), args[0].c_str())!=0) continue;
			std::vector<uint8_t> data;
			if(!img.extract(e, data)) return fail(args[0], Result::IoError);
			FILE *fp = _wfopen(args[1].c_str(), L"wb");
			if(!fp) return fail(args[1], Result::IoError);
			bool ok = data.empty() || fwrite(data.data(), 1, data.size(), fp)==data.size();
			if(fclose(fp)!=0) ok = false;
			return ok? 0 : fail(args[1], Result::IoError);
		}
		return fail(args[0], Result::NotFound);
	}

	if((cmd!=L"add" && cmd!=L"mkdir" && cmd!=L"del" && cmd!=L"ren") || args.empty() || args.size()>2) return usage();
	Result r = img.openForWrite(image);
	if(r!=Result::Ok) return fail(image, r);
	img.allowLongNames(long_names);

	int ok = 0, ng = 0;
	if(cmd==L"add") {
		std::wstring host = args[0];
		while(host.size()>1 && (host.back()==L'\\' || host.back()==L'/')) host.pop_back();
		std::wstring name = host.substr(host.find_last_of(L"\\/") + 1);
		std::wstring dir  = (args.size()>1)? args[1] : std::wstring();
		if(!dir.empty() && dir.back()!=L'\\' && dir.back()!=L'/') dir += L'\\';
		add_item(img, host, dir + name, force, ok, ng);
	}
	else if(cmd==L"ren") {
		if(args.size()!=2) return usage();
		r = img.rename(args[0], args[1]);
		if(r==Result::Ok) ok++;
		else {
			fail(args[0], r);
			ng++;
		}
	}
	else {
		if(args.size()!=1) return usage();
		if(cmd==L"mkdir") {
			r = img.makeHostDir(args[0], nullptr);
		}
		else r = img.remove(args[0], recursive);
		if(r==Result::Ok) ok++;
		else {
			fail(args[0], r);
			ng++;
		}
	}

	//成功した分は反映する
	r = img.commit();
	if(r!=Result::Ok) return fail(image, r);
	wprintf(L"成功 %d 件、失敗 %d 件\n", ok, ng);
	return (ng>0)? 1 : 0;
}
