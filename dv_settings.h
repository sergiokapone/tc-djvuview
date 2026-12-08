// The settings window (the gear in the bottom bar and the context menu).
// Only the values the user changed are written to the ini; an emptied field
// deletes its key (= the default). The window follows gr_settings.h of GitRepos.
#pragma once

#define SETTINGS_CLASS L"DjVuViewTCSettings"

static void Fill(HDC dc, const RECT& r, COLORREF color);
static void DarkMenus(bool on);

enum { SK_CHECK, SK_NUMBER, SK_LIST };

struct SettingItem
{
	int kind;
	const wchar_t* key;
	const wchar_t* def;
	const wchar_t* uk;
	const wchar_t* ru;
	const wchar_t* en;
	const wchar_t* values;	// SK_LIST: ini values, separated by |
};

static const SettingItem g_settings[] = {
	{ SK_LIST, L"ZoomMode", L"1", L"Масштаб (пам'ятається останній)", L"Масштаб (запоминается последний)",
		L"Zoom (the last one is remembered)", L"1|3|2|0" },
	{ SK_NUMBER, L"Zoom", L"100", L"Власний масштаб, %", L"Свой масштаб, %", L"Custom zoom, %", NULL },
	{ SK_NUMBER, L"WheelStep", L"100", L"Крок колеса миші, пікселів", L"Шаг колеса мыши, пикселей",
		L"Mouse wheel step, pixels", NULL },
	{ SK_NUMBER, L"SideWidth", L"260", L"Ширина панелі змісту", L"Ширина панели содержания",
		L"Width of the contents panel", NULL },
	{ SK_LIST, L"Language", L"auto", L"Мова", L"Язык", L"Language", L"auto|uk|ru|en" },
	{ SK_LIST, L"Theme", L"auto", L"Тема", L"Тема", L"Theme", L"auto|light|dark" },
	{ SK_CHECK, L"Sidebar", L"1", L"Показувати зміст і закладки, якщо вони є",
		L"Показывать содержание и закладки, если они есть", L"Show contents and bookmarks when there are any", NULL },
	{ SK_CHECK, L"RememberPage", L"1", L"Відкривати книжку на останній прочитаній сторінці",
		L"Открывать книгу на последней прочитанной странице", L"Open a book at the last read page", NULL },
	{ SK_CHECK, L"Invert", L"0", L"Інвертувати кольори сторінок", L"Инвертировать цвета страниц",
		L"Invert page colours", NULL },
};

#define SETTING_COUNT ((int)(sizeof(g_settings) / sizeof(g_settings[0])))

// What the user sees for a value of a list
static const wchar_t* ValueName(const wchar_t* key, const wchar_t* value)
{
	if (!wcscmp(key, L"ZoomMode"))
		return value[0] == L'1' ? T(L"по ширині", L"по ширине", L"fit width")
			: value[0] == L'2' ? T(L"сторінка цілком", L"страница целиком", L"whole page")
			: value[0] == L'3' ? T(L"по висоті", L"по высоте", L"fit height")
			: T(L"власний", L"свой", L"custom");
	if (!wcscmp(value, L"auto"))
		return T(L"як у Total Commander", L"как в Total Commander", L"as in Total Commander");
	if (!wcscmp(value, L"uk"))
		return L"Українська";
	if (!wcscmp(value, L"ru"))
		return L"Русский";
	if (!wcscmp(value, L"en"))
		return L"English";
	if (!wcscmp(value, L"light"))
		return T(L"світла", L"светлая", L"light");
	return T(L"темна", L"тёмная", L"dark");
}

static void SplitValues(const wchar_t* list, vector<std::wstring>& out)
{
	std::wstring item;
	for (const wchar_t* p = list; ; ++p)
	{
		if (*p == L'|' || !*p)
		{
			out.push_back(item);
			item.clear();
			if (!*p)
				break;
		}
		else
			item += *p;
	}
}

struct SettingsDialog
{
	HWND wnd;
	HWND ctl[SETTING_COUNT];
	std::wstring original[SETTING_COUNT];
	HFONT font;
	HBRUSH back, field;
	int dpi;
	bool done, saved;
};

static void EnsureIni()
{
	if (GetFileAttributesW(g_ini) != INVALID_FILE_ATTRIBUTES)
		return;
	wchar_t example[MAX_PATH + 16];
	swprintf(example, MAX_PATH + 16, L"%ls.example", g_ini);
	CopyFileW(example, g_ini, TRUE);
}

static std::wstring ControlValue(SettingsDialog* d, int i)
{
	const SettingItem& s = g_settings[i];
	if (s.kind == SK_CHECK)
		return GetWindowLongPtrW(d->ctl[i], GWLP_USERDATA) ? L"1" : L"0";
	if (s.kind == SK_LIST)
	{
		vector<std::wstring> values;
		SplitValues(s.values, values);
		int sel = (int)SendMessageW(d->ctl[i], CB_GETCURSEL, 0, 0);
		return sel >= 0 && sel < (int)values.size() ? values[sel] : std::wstring(s.def);
	}
	wchar_t text[32];
	GetWindowTextW(d->ctl[i], text, 32);
	return text;
}

static void SaveDialog(SettingsDialog* d)
{
	EnsureIni();
	for (int i = 0; i < SETTING_COUNT; ++i)
	{
		std::wstring value = ControlValue(d, i);
		if (value == d->original[i])
			continue;
		d->saved = true;
		WritePrivateProfileStringW(L"DjVuView", g_settings[i].key, value.empty() ? NULL : value.c_str(), g_ini);
	}
}

// Check boxes and buttons are drawn here: visual styles stay light in the dark theme
static void DrawButton(SettingsDialog* d, DRAWITEMSTRUCT* item)
{
	HDC dc = item->hDC;
	RECT r = item->rcItem;
	COLORREF text = g_dark ? RGB(235, 235, 235) : GetSysColor(COLOR_BTNTEXT);
	COLORREF frame = g_dark ? RGB(130, 130, 130) : RGB(110, 110, 110);
	int id = item->CtlID;
	bool focus = (item->itemState & ODS_FOCUS) != 0 && !(item->itemState & ODS_NOFOCUSRECT);

	wchar_t label[200];
	GetWindowTextW(item->hwndItem, label, 200);
	HGDIOBJ oldFont = SelectObject(dc, d->font);
	SetTextColor(dc, text);

	if (id >= 300 && id < 300 + SETTING_COUNT)
	{
		FillRect(dc, &r, d->back);
		int size = MulDiv(15, d->dpi, 96), top = (r.top + r.bottom - size) / 2;
		RECT box = { r.left + 1, top, r.left + 1 + size, top + size };
		Fill(dc, box, g_dark ? RGB(45, 45, 45) : RGB(255, 255, 255));
		SetDCBrushColor(dc, frame);
		FrameRect(dc, &box, (HBRUSH)GetStockObject(DC_BRUSH));
		if (GetWindowLongPtrW(item->hwndItem, GWLP_USERDATA))
		{
			HPEN pen = CreatePen(PS_SOLID, MulDiv(2, d->dpi, 96), text);
			HGDIOBJ old = SelectObject(dc, pen);
			MoveToEx(dc, box.left + size / 5, top + size / 2, NULL);
			LineTo(dc, box.left + size * 2 / 5, top + size * 7 / 10);
			LineTo(dc, box.left + size * 4 / 5, top + size / 5);
			SelectObject(dc, old);
			DeleteObject(pen);
		}
		RECT t = { box.right + MulDiv(8, d->dpi, 96), r.top, r.right, r.bottom };
		SetBkMode(dc, TRANSPARENT);
		DrawTextW(dc, label, -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
		if (focus)
		{
			RECT f = t;
			DrawTextW(dc, label, -1, &f, DT_LEFT | DT_SINGLELINE | DT_CALCRECT);
			OffsetRect(&f, 0, ((r.bottom - r.top) - (f.bottom - f.top)) / 2);
			InflateRect(&f, 2, 1);
			DrawFocusRect(dc, &f);
		}
	}
	else
	{
		bool down = (item->itemState & ODS_SELECTED) != 0;
		Fill(dc, r, g_dark ? (down ? RGB(95, 95, 95) : RGB(60, 60, 60))
			: (down ? RGB(200, 200, 200) : RGB(225, 225, 225)));
		SetDCBrushColor(dc, id == IDOK || focus ? RGB(0, 120, 215) : frame);
		FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
		SetBkMode(dc, TRANSPARENT);
		DrawTextW(dc, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	}
	SelectObject(dc, oldFont);
}

static LRESULT CALLBACK SettingsProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
	SettingsDialog* d = (SettingsDialog*)GetWindowLongPtrW(wnd, GWLP_USERDATA);
	if (!d)
		return DefWindowProcW(wnd, msg, wp, lp);

	switch (msg)
	{
	case WM_COMMAND:
		{
			int id = LOWORD(wp);
			if (id >= 300 && id < 300 + SETTING_COUNT && g_settings[id - 300].kind == SK_CHECK && HIWORD(wp) == BN_CLICKED)
			{
				HWND c = d->ctl[id - 300];
				SetWindowLongPtrW(c, GWLP_USERDATA, !GetWindowLongPtrW(c, GWLP_USERDATA));
				InvalidateRect(c, NULL, TRUE);
				return 0;
			}
			if (id == IDOK)
			{
				SaveDialog(d);
				d->done = true;
				return 0;
			}
			if (id == IDCANCEL)
			{
				d->done = true;
				return 0;
			}
			if (id == 200)
			{
				EnsureIni();
				if ((INT_PTR)ShellExecuteW(wnd, L"edit", g_ini, NULL, NULL, SW_SHOWNORMAL) <= 32)
					ShellExecuteW(wnd, L"open", g_ini, NULL, NULL, SW_SHOWNORMAL);
				return 0;
			}
		}
		break;
	case WM_DRAWITEM:
		if (((DRAWITEMSTRUCT*)lp)->CtlType == ODT_BUTTON)
		{
			DrawButton(d, (DRAWITEMSTRUCT*)lp);
			return TRUE;
		}
		break;
	case WM_CLOSE:
		d->done = true;
		return 0;
	case WM_DESTROY:
		d->done = true;
		break;
	case WM_ERASEBKGND:
		{
			RECT r;
			GetClientRect(wnd, &r);
			FillRect((HDC)wp, &r, d->back);
		}
		return 1;
	case WM_CTLCOLORSTATIC:
	case WM_CTLCOLORBTN:
		SetTextColor((HDC)wp, g_dark ? RGB(230, 230, 230) : GetSysColor(COLOR_BTNTEXT));
		SetBkColor((HDC)wp, g_dark ? RGB(32, 32, 32) : GetSysColor(COLOR_BTNFACE));
		return (LRESULT)d->back;
	case WM_CTLCOLOREDIT:
	case WM_CTLCOLORLISTBOX:
		if (g_dark)
		{
			SetTextColor((HDC)wp, RGB(235, 235, 235));
			SetBkColor((HDC)wp, RGB(48, 48, 48));
			return (LRESULT)d->field;
		}
		break;
	}
	return DefWindowProcW(wnd, msg, wp, lp);
}

static void DarkTitle(HWND wnd)
{
	HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
	if (!dwm)
		return;
	typedef HRESULT (WINAPI* SetAttribute)(HWND, DWORD, LPCVOID, DWORD);
	SetAttribute set = (SetAttribute)GetProcAddress(dwm, "DwmSetWindowAttribute");
	BOOL on = TRUE;
	if (set)
		set(wnd, 20, &on, sizeof(on));
	FreeLibrary(dwm);
}

static HWND MakeControl(SettingsDialog* d, const wchar_t* cls, const wchar_t* text, DWORD style,
	int x, int y, int w, int h, int id)
{
	HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, MulDiv(x, d->dpi, 96), MulDiv(y, d->dpi, 96),
		MulDiv(w, d->dpi, 96), MulDiv(h, d->dpi, 96), d->wnd, (HMENU)(INT_PTR)id, g_inst, NULL);
	SendMessageW(c, WM_SETFONT, (WPARAM)d->font, TRUE);
	if (g_dark && (!wcscmp(cls, L"EDIT") || !wcscmp(cls, L"COMBOBOX")))
	{
		// uxtheme ordinal 133: AllowDarkModeForWindow
		typedef BOOL (WINAPI* Allow)(HWND, BOOL);
		HMODULE theme = GetModuleHandleW(L"uxtheme.dll");
		Allow allow = theme ? (Allow)GetProcAddress(theme, MAKEINTRESOURCEA(133)) : NULL;
		if (allow)
			allow(c, TRUE);
		SetWindowTheme(c, L"DarkMode_CFD", NULL);
	}
	return c;
}

// Returns true if something was changed and saved
static bool SettingsWindow(HWND from, int dpi)
{
	static bool registered = false;
	if (!registered)
	{
		WNDCLASSW wc = {};
		wc.lpfnWndProc = SettingsProc;
		wc.hInstance = g_inst;
		wc.lpszClassName = SETTINGS_CLASS;
		wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
		RegisterClassW(&wc);
		registered = true;
	}

	HWND owner = GetAncestor(from, GA_ROOT);
	SettingsDialog d;
	d.done = d.saved = false;
	d.dpi = dpi;
	d.font = CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
		0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	d.back = CreateSolidBrush(g_dark ? RGB(32, 32, 32) : GetSysColor(COLOR_BTNFACE));
	d.field = CreateSolidBrush(RGB(48, 48, 48));

	const int W = 500, ROW = 30, TOP = 16;
	const int buttonsY = TOP + SETTING_COUNT * ROW + 14;
	RECT rc = { 0, 0, MulDiv(W, dpi, 96), MulDiv(buttonsY + 44, dpi, 96) };
	DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
	AdjustWindowRect(&rc, style, FALSE);
	int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
	RECT o = { 0, 0, 800, 600 };
	GetWindowRect(owner, &o);

	d.wnd = CreateWindowExW(WS_EX_DLGMODALFRAME, SETTINGS_CLASS,
		T(L"DjVuView — налаштування", L"DjVuView — настройки", L"DjVuView — settings"), style,
		o.left + (o.right - o.left - ww) / 2, o.top + (o.bottom - o.top - wh) / 3, ww, wh, owner, NULL, g_inst, NULL);
	if (!d.wnd)
	{
		DeleteObject(d.font);
		DeleteObject(d.back);
		DeleteObject(d.field);
		return false;
	}
	SetWindowLongPtrW(d.wnd, GWLP_USERDATA, (LONG_PTR)&d);
	if (g_dark)
		DarkTitle(d.wnd);

	DarkMenus(true);	// also makes the arrows of the lists dark

	int y = TOP;
	for (int i = 0; i < SETTING_COUNT; ++i, y += ROW)
	{
		const SettingItem& s = g_settings[i];
		const wchar_t* label = T(s.uk, s.ru, s.en);
		wchar_t value[32];
		GetPrivateProfileStringW(L"DjVuView", s.key, s.def, value, 32, g_ini);
		if (s.kind == SK_CHECK)
		{
			d.ctl[i] = MakeControl(&d, L"BUTTON", label, WS_TABSTOP | BS_OWNERDRAW, 20, y, W - 40, 24, 300 + i);
			SetWindowLongPtrW(d.ctl[i], GWLP_USERDATA, _wtoi(value) != 0);
		}
		else
		{
			MakeControl(&d, L"STATIC", label, SS_LEFT | SS_ENDELLIPSIS | SS_CENTERIMAGE, 20, y, 260, 24, 0);
			if (s.kind == SK_LIST)
			{
				d.ctl[i] = MakeControl(&d, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
					290, y, W - 310, 200, 300 + i);
				vector<std::wstring> values;
				SplitValues(s.values, values);
				int sel = 0;
				for (size_t k = 0; k < values.size(); ++k)
				{
					SendMessageW(d.ctl[i], CB_ADDSTRING, 0, (LPARAM)ValueName(s.key, values[k].c_str()));
					if (!_wcsicmp(values[k].c_str(), value))
						sel = (int)k;
				}
				SendMessageW(d.ctl[i], CB_SETCURSEL, sel, 0);
			}
			else
			{
				d.ctl[i] = MakeControl(&d, L"EDIT", value, WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL,
					290, y, 80, 24, 300 + i);
				SendMessageW(d.ctl[i], EM_SETLIMITTEXT, 4, 0);
			}
		}
		d.original[i] = ControlValue(&d, i);
	}

	MakeControl(&d, L"BUTTON", T(L"Відкрити ini", L"Открыть ini", L"Open ini"), WS_TABSTOP | BS_OWNERDRAW,
		16, buttonsY, 120, 28, 200);
	MakeControl(&d, L"BUTTON", L"OK", WS_TABSTOP | BS_OWNERDRAW, W - 220, buttonsY, 96, 28, IDOK);
	MakeControl(&d, L"BUTTON", T(L"Скасувати", L"Отмена", L"Cancel"), WS_TABSTOP | BS_OWNERDRAW,
		W - 116, buttonsY, 100, 28, IDCANCEL);

	EnableWindow(owner, FALSE);
	ShowWindow(d.wnd, SW_SHOW);
	SetForegroundWindow(d.wnd);
	SetFocus(d.ctl[0]);

	MSG msg;
	BOOL got = TRUE;
	while (!d.done && (got = GetMessageW(&msg, NULL, 0, 0)) > 0)
	{
		// IsDialogMessage does not know the default button of an own class
		if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && IsChild(d.wnd, msg.hwnd))
		{
			SendMessageW(d.wnd, WM_COMMAND, GetDlgCtrlID(msg.hwnd) == IDCANCEL ? IDCANCEL : IDOK, 0);
			continue;
		}
		if (!IsDialogMessageW(d.wnd, &msg))
		{
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
	}
	if (got == 0)
		PostQuitMessage((int)msg.wParam);

	DarkMenus(false);
	EnableWindow(owner, TRUE);
	SetForegroundWindow(owner);
	if (IsWindow(d.wnd))
	{
		SetWindowLongPtrW(d.wnd, GWLP_USERDATA, 0);
		DestroyWindow(d.wnd);
	}
	DeleteObject(d.font);
	DeleteObject(d.back);
	DeleteObject(d.field);
	return d.saved;
}

// The values of the ini that a viewer window uses
static void ReadViewSettings(Viewer* v)
{
	v->zoomMode = GetPrivateProfileIntW(L"DjVuView", L"ZoomMode", ZOOM_WIDTH, g_ini);
	if (v->zoomMode < ZOOM_CUSTOM || v->zoomMode > ZOOM_HEIGHT)
		v->zoomMode = ZOOM_WIDTH;
	v->zoom = std::max(5, std::min((int)GetPrivateProfileIntW(L"DjVuView", L"Zoom", 100, g_ini), 800)) / 100.0;
	v->invert = GetPrivateProfileIntW(L"DjVuView", L"Invert", 0, g_ini) != 0;
	v->rememberPage = GetPrivateProfileIntW(L"DjVuView", L"RememberPage", 1, g_ini) != 0;
	v->sidebar = GetPrivateProfileIntW(L"DjVuView", L"Sidebar", 1, g_ini) != 0;
	v->wheelStep = std::max(10, std::min((int)GetPrivateProfileIntW(L"DjVuView", L"WheelStep", 100, g_ini), 2000));
	v->sideWidth = std::max(120, std::min((int)GetPrivateProfileIntW(L"DjVuView", L"SideWidth", 260, g_ini), 1000));
}

static void ApplyTheme(Viewer* v)
{
	const wchar_t* theme = g_dark ? L"DarkMode_Explorer" : NULL;
	SetWindowTheme(v->view, theme, NULL);
	SetWindowTheme(v->tree, theme, NULL);
	TreeView_SetBkColor(v->tree, g_dark ? RGB(38, 38, 38) : (COLORREF)-1);
	TreeView_SetTextColor(v->tree, g_dark ? RGB(220, 220, 220) : (COLORREF)-1);
}

// Open the window and apply the changes at once
static void Settings(Viewer* v)
{
	HWND frame = v->frame;
	ShowWindow(v->edit, SW_HIDE);
	if (!SettingsWindow(frame, v->dpi) || !IsWindow(frame))
		return;

	int page = CurrentPage(v);
	LoadEnvironment();
	ReadViewSettings(v);
	ApplyTheme(v);
	if (v->treeFilled)
		FillTree(v);
	Arrange(v);
	ComputeLayout(v);
	GoToPage(v, page);
	InvalidateRect(frame, NULL, TRUE);
	InvalidateRect(v->tree, NULL, TRUE);
	SetFocus(v->view);
}
