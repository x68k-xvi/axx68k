//----------------------------------------------------------------------//
// Copyright (C) 2026 x68k-xvi
// SPDX-License-Identifier: GPL-3.0-or-later
// axx68k の設定ダイアログ (TwentyOne.x 対応の指定と、ディスクイメージの新規作成)
//   Susie の ConfigurationDlg と、rundll32 の CreateImage から開く
//----------------------------------------------------------------------//
#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <wchar.h>
#include <string>
#include "x68kimg.h"

namespace {

enum {
	ID_LONGNAMES = 100, ID_SOURCE, ID_BROWSE, ID_FORMAT, ID_SYSTEM, ID_MINIMUM, ID_ALL, ID_CREATE,
	ID_SIZE, ID_SIZE_LABEL, ID_SIZE_UNIT, ID_DRIVER
};

const wchar_t *SECTION = L"UserSetting";
//作成できる形式。並びは ini の Type の値なので、追加は末尾にする
//minMB が 0 の形式は、容量を指定しない
struct Format { const wchar_t *label, *ext, *spec, *type, *sizeKey; int minMB, maxMB, defMB; };
const Format FORMATS[] = {
	{ L"XDF", L"xdf", L"*.xdf", L"XDF イメージ", NULL, 0, 0, 0 },
	{ L"DIM", L"dim", L"*.dim", L"DIM イメージ", NULL, 0, 0, 0 },
	{ L"D88", L"d88", L"*.d88", L"D88 イメージ", NULL, 0, 0, 0 },
	{ L"HDF (SASI)", L"hdf", L"*.hdf", L"HDF イメージ", L"SizeHDF", x68k::HDF_MIN_MB, x68k::HDF_MAX_MB, 20 },
	{ L"HDS (SCSI)", L"hds", L"*.hds", L"HDS イメージ", L"SizeHDS", x68k::HDS_MIN_MB, x68k::HDS_MAX_MB, 100 },
};
const int FORMAT_COUNT = sizeof(FORMATS) / sizeof(FORMATS[0]);

const int LONGNAMES_ROW = 16;	//TwentyOne.x の行の高さ (ダイアログ単位)

struct Param {
	std::wstring folder;	//保存ダイアログの初期フォルダ
	bool create_only = false;	//rundll32 から開いた場合は、TwentyOne.x の指定を出さない
	int shown = 0;				//容量欄に出している形式
	bool system = false;		//「システムをコピーする」の指定
	bool driver = true;			//「SCSI ドライバをコピーする」の指定
	std::wstring size[FORMAT_COUNT];	//形式ごとの容量の入力値
};

//---------------------------------------------------------------------------
HMODULE self_module()
{
	static int anchor;
	HMODULE h = NULL;
	::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		(LPCWSTR)&anchor, &h);
	return h;
}

//---------------------------------------------------------------------------
//sph と同じ場所の axx68k.ini
std::wstring ini_name()
{
	wchar_t path[MAX_PATH];
	DWORD n = ::GetModuleFileNameW(self_module(), path, MAX_PATH);
	if(n==0 || n>=MAX_PATH) return std::wstring();
	std::wstring ini = path;
	size_t dot = ini.find_last_of(L'.');
	if(dot==std::wstring::npos) return std::wstring();
	ini.replace(dot, std::wstring::npos, L".ini");
	return ini;
}

//---------------------------------------------------------------------------
std::wstring item_text(HWND dlg, int id)
{
	HWND h = ::GetDlgItem(dlg, id);
	int n = ::GetWindowTextLengthW(h);
	std::wstring s(n + 1, L'\0');
	::GetWindowTextW(h, &s[0], n + 1);
	s.resize(n);
	return s;
}

//---------------------------------------------------------------------------
bool checked(HWND dlg, int id) { return ::IsDlgButtonChecked(dlg, id)==BST_CHECKED; }

//---------------------------------------------------------------------------
int current_format(HWND dlg)
{
	int fmt = (int)::SendDlgItemMessageW(dlg, ID_FORMAT, CB_GETCURSEL, 0, 0);
	return (fmt>=0 && fmt<FORMAT_COUNT)? fmt : 0;
}

//---------------------------------------------------------------------------
//選んだ形式に合わせて、容量欄を切り替える
void show_size(HWND dlg, Param &prm)
{
	if(FORMATS[prm.shown].minMB) prm.size[prm.shown] = item_text(dlg, ID_SIZE);
	int fmt = current_format(dlg);
	const Format &f = FORMATS[fmt];
	prm.shown = fmt;
	::SetDlgItemTextW(dlg, ID_SIZE, prm.size[fmt].c_str());
	wchar_t unit[32] = L"MB";
	if(f.minMB) _snwprintf(unit, 32, L"MB (%d - %d)", f.minMB, f.maxMB);
	::SetDlgItemTextW(dlg, ID_SIZE_UNIT, unit);
	for(int id : { ID_SIZE_LABEL, ID_SIZE, ID_SIZE_UNIT }) ::EnableWindow(::GetDlgItem(dlg, id), f.minMB!=0);
}

//---------------------------------------------------------------------------
bool save_settings(HWND dlg, Param &prm)
{
	std::wstring ini = ini_name();
	if(ini.empty()) return false;
	wchar_t fmt[8];
	_snwprintf(fmt, 8, L"%d", current_format(dlg));
	auto put = [&](const wchar_t *key, const wchar_t *val) {
		return ::WritePrivateProfileStringW(SECTION, key, val, ini.c_str())!=0;
	};
	bool ok = put(L"SystemDisk", item_text(dlg, ID_SOURCE).c_str());
	//項目を出していないときは、今の指定を残す
	if(::GetDlgItem(dlg, ID_LONGNAMES))
		ok = put(L"LongNames", checked(dlg, ID_LONGNAMES)? L"1" : L"0") && ok;
	ok = put(L"Type", fmt) && ok;
	if(FORMATS[prm.shown].minMB) prm.size[prm.shown] = item_text(dlg, ID_SIZE);
	for(int i=0; i<FORMAT_COUNT; i++)
		if(FORMATS[i].sizeKey) ok = put(FORMATS[i].sizeKey, prm.size[i].c_str()) && ok;
	ok = put(L"CopySystem", prm.system? L"1" : L"0") && ok;
	ok = put(L"CopyDriver", prm.driver? L"1" : L"0") && ok;
	ok = put(L"CopyAll", checked(dlg, ID_ALL)? L"1" : L"0") && ok;
	return ok;
}

//---------------------------------------------------------------------------
bool is_hds(int fmt) { return wcscmp(FORMATS[fmt].ext, L"hds")==0; }

//---------------------------------------------------------------------------
//指定できない項目は、チェックを外して無効にする (指定そのものは prm に残す)
//  ドライバ : HDS で、システムの取得元がある場合だけ
//  システム : ドライバを書かない HDS は FORMAT.X で初期化するので、コピーしない
void update_enabled(HWND dlg, const Param &prm)
{
	bool hds = is_hds(current_format(dlg));
	bool driver = hds && !item_text(dlg, ID_SOURCE).empty();
	bool sys = !hds || (driver && prm.driver);
	::EnableWindow(::GetDlgItem(dlg, ID_DRIVER), driver);
	::CheckDlgButton(dlg, ID_DRIVER, (driver && prm.driver)? BST_CHECKED : BST_UNCHECKED);
	::EnableWindow(::GetDlgItem(dlg, ID_SYSTEM), sys);
	::CheckDlgButton(dlg, ID_SYSTEM, (sys && prm.system)? BST_CHECKED : BST_UNCHECKED);
	for(int id : { ID_MINIMUM, ID_ALL }) ::EnableWindow(::GetDlgItem(dlg, id), sys && prm.system);
}

//---------------------------------------------------------------------------
void init(HWND dlg, Param &prm)
{
	//TwentyOne.x の指定を出さない場合は、その行の分だけ上に詰める
	int top = prm.create_only? LONGNAMES_ROW : 0;
	HFONT font = (HFONT)::SendMessageW(dlg, WM_GETFONT, 0, 0);
	auto add = [&](const wchar_t *cls, const wchar_t *text, DWORD style, DWORD ex,
				   int x, int y, int w, int h, int id) {
		RECT r = { x, y - top, x + w, y - top + h };
		::MapDialogRect(dlg, &r);
		HWND c = ::CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style,
					r.left, r.top, r.right - r.left, r.bottom - r.top, dlg, (HMENU)(INT_PTR)id, self_module(), NULL);
		::SendMessageW(c, WM_SETFONT, (WPARAM)font, FALSE);
		return c;
	};

	if(!prm.create_only)
		add(L"BUTTON", L"&TwentyOne.x 対応 (先頭 8 文字が同じ名前も書き込む)", BS_AUTOCHECKBOX | WS_TABSTOP, 0,
			8, 8, 244, 10, ID_LONGNAMES);
	add(L"BUTTON", L"ディスクイメージの新規作成", BS_GROUPBOX, 0, 6, 24, 248, 114, -1);
	add(L"STATIC", L"システムの取得元 (起動できるディスク)", 0, 0, 14, 36, 230, 9, -1);
	add(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 14, 47, 190, 13, ID_SOURCE);
	add(L"BUTTON", L"参照(&B)...", BS_PUSHBUTTON | WS_TABSTOP, 0, 208, 46, 40, 14, ID_BROWSE);
	add(L"STATIC", L"形式", 0, 0, 14, 68, 20, 9, -1);
	add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 0, 38, 66, 60, 90, ID_FORMAT);
	add(L"STATIC", L"容量", 0, 0, 108, 68, 18, 9, ID_SIZE_LABEL);
	add(L"EDIT", L"", ES_NUMBER | ES_RIGHT | WS_TABSTOP, WS_EX_CLIENTEDGE, 128, 66, 32, 13, ID_SIZE);
	::SendDlgItemMessageW(dlg, ID_SIZE, EM_SETLIMITTEXT, 4, 0);
	add(L"STATIC", L"MB", 0, 0, 164, 68, 80, 9, ID_SIZE_UNIT);
	add(L"BUTTON", L"SCSI ドライバをコピーする(&D)", BS_AUTOCHECKBOX | WS_TABSTOP, 0, 14, 83, 180, 10, ID_DRIVER);
	add(L"BUTTON", L"システムをコピーする(&S)", BS_AUTOCHECKBOX | WS_TABSTOP, 0, 14, 96, 120, 10, ID_SYSTEM);
	add(L"BUTTON", L"最小限 (HUMAN.SYS、COMMAND.X)", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 0,
		18, 109, 142, 10, ID_MINIMUM);
	add(L"BUTTON", L"すべてのファイル", BS_AUTORADIOBUTTON, 0, 161, 109, 92, 10, ID_ALL);
	add(L"BUTTON", L"作成(&C)...", BS_PUSHBUTTON | WS_GROUP | WS_TABSTOP, 0, 198, 120, 50, 14, ID_CREATE);
	add(L"BUTTON", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 150, 144, 50, 14, IDOK);
	add(L"BUTTON", L"キャンセル", BS_PUSHBUTTON | WS_TABSTOP, 0, 204, 144, 50, 14, IDCANCEL);

	for(const Format &f : FORMATS)
		::SendDlgItemMessageW(dlg, ID_FORMAT, CB_ADDSTRING, 0, (LPARAM)f.label);

	std::wstring ini = ini_name();
	wchar_t path[MAX_PATH] = L"";
	::GetPrivateProfileStringW(SECTION, L"SystemDisk", L"", path, MAX_PATH, ini.c_str());
	::SetDlgItemTextW(dlg, ID_SOURCE, path);
	//容量を一覧で選んでいた版の設定 (Format = 3 以降) は、形式と容量に読み替える
	static const int old_mb[] = { 10, 20, 40, 40, 100, 200, 500, 1024, 2048 };
	int old = (int)::GetPrivateProfileIntW(SECTION, L"Format", 0, ini.c_str()) - 3;
	int old_type = (old<0 || old>=9)? old + 3 : (old<3)? 3 : 4;
	int fmt = (int)::GetPrivateProfileIntW(SECTION, L"Type", (old_type>=0 && old_type<FORMAT_COUNT)? old_type : 0, ini.c_str());
	for(int i=0; i<FORMAT_COUNT; i++) {
		const Format &f = FORMATS[i];
		if(!f.sizeKey) continue;
		int def = (old>=0 && old<9 && old_type==i)? old_mb[old] : f.defMB;
		prm.size[i] = std::to_wstring(::GetPrivateProfileIntW(SECTION, f.sizeKey, def, ini.c_str()));
	}
	::SendDlgItemMessageW(dlg, ID_FORMAT, CB_SETCURSEL, (fmt>=0 && fmt<FORMAT_COUNT)? fmt : 0, 0);
	show_size(dlg, prm);
	::CheckDlgButton(dlg, ID_LONGNAMES,
		::GetPrivateProfileIntW(SECTION, L"LongNames", 0, ini.c_str())? BST_CHECKED : BST_UNCHECKED);
	prm.system = ::GetPrivateProfileIntW(SECTION, L"CopySystem", 0, ini.c_str())!=0;
	prm.driver = ::GetPrivateProfileIntW(SECTION, L"CopyDriver", 1, ini.c_str())!=0;
	bool all = ::GetPrivateProfileIntW(SECTION, L"CopyAll", 0, ini.c_str())!=0;
	::CheckRadioButton(dlg, ID_MINIMUM, ID_ALL, all? ID_ALL : ID_MINIMUM);
	update_enabled(dlg, prm);
}

//---------------------------------------------------------------------------
void browse(HWND dlg)
{
	wchar_t path[MAX_PATH] = L"";
	OPENFILENAMEW of = { sizeof(of) };
	of.hwndOwner   = dlg;
	of.lpstrFilter = L"2HD ディスクイメージ\0*.xdf;*.dim;*.d88\0すべてのファイル\0*.*\0";
	of.lpstrFile   = path;
	of.nMaxFile    = MAX_PATH;
	of.lpstrTitle  = L"システムの取得元";
	of.Flags       = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if(::GetOpenFileNameW(&of)) ::SetDlgItemTextW(dlg, ID_SOURCE, path);
}

//---------------------------------------------------------------------------
//保存先を選ぶダイアログ。folder が指定されていれば、必ずそこを開く
//(GetSaveFileName の初期フォルダ指定は、無視される場合がある)
bool choose_save_name(HWND owner, const std::wstring &folder, int fmt, std::wstring &name)
{
	const Format &f = FORMATS[fmt];

	HRESULT init = ::CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	IFileSaveDialog *dlg = NULL;
	bool ok = false;
	if(SUCCEEDED(::CoCreateInstance(CLSID_FileSaveDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
		COMDLG_FILTERSPEC filter = { f.type, f.spec };
		dlg->SetFileTypes(1, &filter);
		dlg->SetDefaultExtension(f.ext);
		dlg->SetTitle(L"作成するイメージ");
		//上書きはしないので、上書きの確認は出さない
		DWORD opt = 0;
		dlg->GetOptions(&opt);
		dlg->SetOptions((opt & ~FOS_OVERWRITEPROMPT) | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST);

		IShellItem *dir = NULL;
		if(!folder.empty() && SUCCEEDED(::SHCreateItemFromParsingName(folder.c_str(), NULL, IID_PPV_ARGS(&dir)))) {
			dlg->SetFolder(dir);
			dir->Release();
		}
		//まだ無い名前を初期値にする
		std::wstring base = folder.empty()? std::wstring() : folder;
		if(!base.empty() && base.back()!=L'\\') base += L'\\';
		for(int i = 1; i<100; i++) {
			std::wstring s = L"newdisk" + ((i>1)? std::to_wstring(i) : std::wstring()) + L"." + f.ext;
			if(!base.empty() && ::GetFileAttributesW((base + s).c_str())!=INVALID_FILE_ATTRIBUTES) continue;
			dlg->SetFileName(s.c_str());
			break;
		}

		IShellItem *item = NULL;
		if(SUCCEEDED(dlg->Show(owner)) && SUCCEEDED(dlg->GetResult(&item))) {
			PWSTR path = NULL;
			if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
				name = path;
				::CoTaskMemFree(path);
				ok = true;
			}
			item->Release();
		}
		dlg->Release();
	}
	if(SUCCEEDED(init)) ::CoUninitialize();
	return ok;
}

//---------------------------------------------------------------------------
void create(HWND dlg, const Param &prm)
{
	int fmt = current_format(dlg);
	const Format &f = FORMATS[fmt];

	int mb = 0;
	if(f.minMB) {
		mb = _wtoi(item_text(dlg, ID_SIZE).c_str());
		if(mb<f.minMB || mb>f.maxMB) {
			wchar_t msg[64];
			_snwprintf(msg, 64, L"容量は %d から %d (MB) で指定してください。", f.minMB, f.maxMB);
			::MessageBoxW(dlg, msg, L"axx68k", MB_ICONWARNING);
			::SetFocus(::GetDlgItem(dlg, ID_SIZE));
			return;
		}
	}

	//HDS は、ドライバをコピーする場合に取得元を使う (システムをコピーしない場合も)
	bool driver = checked(dlg, ID_DRIVER);
	bool copy = checked(dlg, ID_SYSTEM);
	std::wstring source;
	if(copy || driver) {
		source = item_text(dlg, ID_SOURCE);
		if(source.empty()) {
			::MessageBoxW(dlg, L"システムの取得元を指定してください。", L"axx68k", MB_ICONWARNING);
			return;
		}
	}
	if(is_hds(fmt) && !driver && ::MessageBoxW(dlg,
		L"SCSI ドライバを書かずに作成します。\n"
		L"このままでは X68000 でドライブとして使えません。\n"
		L"FORMAT.X で初期化 (フォーマット) してから使ってください。\n\n作成しますか？",
		L"axx68k", MB_ICONWARNING | MB_OKCANCEL | MB_DEFBUTTON2)!=IDOK) return;

	std::wstring name;
	if(!choose_save_name(dlg, prm.folder, fmt, name)) return;

	//拡張子は選んだ形式にそろえる
	size_t dot = name.find_last_of(L".\\");
	if(dot==std::wstring::npos || name[dot]!=L'.' || _wcsicmp(name.c_str() + dot + 1, f.ext)!=0)
		name += std::wstring(L".") + f.ext;

	x68k::Result r;
	try {
		r = x68k::createImage(name.c_str(), source.empty()? nullptr : source.c_str(), checked(dlg, ID_ALL), mb, copy);
	}
	catch(...) {
		r = x68k::Result::IoError;
	}
	std::wstring msg;
	if(r==x68k::Result::Ok) msg = L"作成しました。\n" + name;
	else if(r==x68k::Result::NotFound) msg = L"システムの取得元を開けません。\n" + source;
	else msg = std::wstring(x68k::resultText(r)) + L"\n" + name;
	::MessageBoxW(dlg, msg.c_str(), L"axx68k", (r==x68k::Result::Ok)? MB_ICONINFORMATION : MB_ICONWARNING);
}

//---------------------------------------------------------------------------
INT_PTR CALLBACK dlg_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
	switch(msg) {
	case WM_INITDIALOG:
		::SetWindowLongPtrW(dlg, DWLP_USER, lp);
		init(dlg, *(Param*)lp);
		return TRUE;
	case WM_COMMAND: {
		Param *prm = (Param*)::GetWindowLongPtrW(dlg, DWLP_USER);
		switch(LOWORD(wp)) {
		case ID_FORMAT:
			if(HIWORD(wp)==CBN_SELCHANGE) {
				show_size(dlg, *prm);
				update_enabled(dlg, *prm);
			}
			return TRUE;
		case ID_SOURCE:
			//入力欄を作っている途中の通知では、まだ他の項目が無い
			if(HIWORD(wp)==EN_CHANGE && ::GetDlgItem(dlg, IDCANCEL)) update_enabled(dlg, *prm);
			return TRUE;
		case ID_SYSTEM:
			prm->system = checked(dlg, ID_SYSTEM);
			update_enabled(dlg, *prm);
			return TRUE;
		case ID_DRIVER:
			prm->driver = checked(dlg, ID_DRIVER);
			update_enabled(dlg, *prm);
			return TRUE;
		case ID_BROWSE:
			browse(dlg);
			return TRUE;
		case ID_CREATE:
			save_settings(dlg, *prm);
			create(dlg, *prm);
			return TRUE;
		case IDOK:
			if(!save_settings(dlg, *prm))
				::MessageBoxW(dlg, L"設定を保存できません。", L"axx68k", MB_ICONWARNING);
			::EndDialog(dlg, IDOK);
			return TRUE;
		case IDCANCEL:
			::EndDialog(dlg, IDCANCEL);
			return TRUE;
		}
		break;
	}
	}
	return FALSE;
}

//---------------------------------------------------------------------------
//コントロールは WM_INITDIALOG で作るので、テンプレートは枠だけ
void show_dialog(HWND owner, Param &prm)
{
	struct alignas(4) {
		DLGTEMPLATE t;
		WORD menu, cls;
		wchar_t title[12];
		WORD point;
		wchar_t face[13];
	} d = {};
	d.t.style = DS_MODALFRAME | DS_SETFONT | DS_CENTER | DS_SHELLFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU;
	d.t.cx = 260;
	d.t.cy = (short)(prm.create_only? 164 - LONGNAMES_ROW : 164);
	wcscpy(d.title, L"axx68k の設定");
	d.point = 9;
	wcscpy(d.face, L"MS Shell Dlg");
	::DialogBoxIndirectParamW(self_module(), &d.t, owner, dlg_proc, (LPARAM)&prm);
}

} // namespace

//---------------------------------------------------------------------------
//function: 0 = バージョン情報、1 = 設定
extern "C" __declspec(dllexport) int __stdcall ConfigurationDlg(HWND parent, int function)
{
	if(function==0) {
		::MessageBoxW(parent, L"axx68k : X68000 ディスクイメージ用プラグイン", L"axx68k", MB_ICONINFORMATION);
		return 0;
	}
	if(function!=1) return -1;
	Param prm;
	show_dialog(parent, prm);
	return 0;
}

//---------------------------------------------------------------------------
//rundll32.exe "axx68k.sph",CreateImage [保存先の初期フォルダ]
//  省略した場合はカレントディレクトリ
extern "C" __declspec(dllexport) void CALLBACK CreateImageW(HWND, HINSTANCE, LPWSTR cmdline, int)
{
	Param prm;
	prm.create_only = true;
	if(cmdline) prm.folder = cmdline;
	while(!prm.folder.empty() && (prm.folder.front()==L'"' || prm.folder.front()==L' ')) prm.folder.erase(0, 1);
	while(!prm.folder.empty() && (prm.folder.back()==L'"' || prm.folder.back()==L' ')) prm.folder.pop_back();
	//ドライブだけの指定 ("D:") はルートとして扱う
	if(prm.folder.size()==2 && prm.folder[1]==L':') prm.folder += L'\\';

	//相対指定と省略は、カレントディレクトリを基準にする
	wchar_t full[MAX_PATH];
	DWORD n = ::GetFullPathNameW(prm.folder.empty()? L"." : prm.folder.c_str(), MAX_PATH, full, NULL);
	prm.folder = (n>0 && n<MAX_PATH)? std::wstring(full) : std::wstring();
	DWORD attr = ::GetFileAttributesW(prm.folder.c_str());
	if(attr==INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) prm.folder.clear();
	show_dialog(NULL, prm);
}
