// The tool bar above the pages: line icons drawn with GDI+ (a system library,
// no pictures inside the plugin), tooltips, the rotation and information menus.
#pragma once

static ULONG_PTR g_gdiplus;
static int g_gdiplusUsers;

static void IconsStart()
{
	Gdiplus::GdiplusStartupInput input;
	if (g_gdiplusUsers++ == 0 && Gdiplus::GdiplusStartup(&g_gdiplus, &input, NULL) != Gdiplus::Ok)
		g_gdiplus = 0;
}

static void IconsStop()
{
	if (--g_gdiplusUsers == 0 && g_gdiplus)
		Gdiplus::GdiplusShutdown(g_gdiplus);
}

// One icon in a 16 x 16 grid scaled into size pixels at (left, top)
static void DrawIcon(Viewer* v, HDC dc, int chip, int left, int top, int size, COLORREF color)
{
	using namespace Gdiplus;
	if (!g_gdiplus)
		return;
	Graphics g(dc);
	g.SetSmoothingMode(SmoothingModeAntiAlias);
	g.SetPixelOffsetMode(PixelOffsetModeHalf);
	g.TranslateTransform((REAL)left, (REAL)top);
	g.ScaleTransform(size / 16.0f, size / 16.0f);

	Color c(255, GetRValue(color), GetGValue(color), GetBValue(color));
	Pen pen(c, 1.3f);
	pen.SetStartCap(LineCapRound);
	pen.SetEndCap(LineCapRound);
	pen.SetLineJoin(LineJoinRound);
	SolidBrush brush(c);

	switch (chip)
	{
	case CHIP_SIDE:
		g.DrawRectangle(&pen, 1.5f, 2.5f, 13.0f, 11.0f);
		g.DrawLine(&pen, 6.0f, 2.5f, 6.0f, 13.5f);
		break;
	case CHIP_BACK:
		g.DrawLine(&pen, 2.5f, 8.0f, 13.5f, 8.0f);
		g.DrawLine(&pen, 2.5f, 8.0f, 7.0f, 3.5f);
		g.DrawLine(&pen, 2.5f, 8.0f, 7.0f, 12.5f);
		break;
	case CHIP_PREV:
	case CHIP_NEXT:
		{
			REAL tip = chip == CHIP_PREV ? 5.0f : 11.0f, base = 16.0f - tip;
			PointF p[3] = { PointF(3, base), PointF(8, tip), PointF(13, base) };
			g.DrawLines(&pen, p, 3);
		}
		break;
	case CHIP_ZOOMOUT:
	case CHIP_ZOOMIN:
	case CHIP_FIND:
		g.DrawEllipse(&pen, 2.0f, 2.0f, 9.0f, 9.0f);
		g.DrawLine(&pen, 10.0f, 10.0f, 14.0f, 14.0f);
		if (chip != CHIP_FIND)
			g.DrawLine(&pen, 4.5f, 6.5f, 8.5f, 6.5f);
		if (chip == CHIP_ZOOMIN)
			g.DrawLine(&pen, 6.5f, 4.5f, 6.5f, 8.5f);
		break;
	case CHIP_FITWIDTH:		// arrows to the sides
		g.DrawLine(&pen, 1.5f, 2.5f, 1.5f, 13.5f);
		g.DrawLine(&pen, 14.5f, 2.5f, 14.5f, 13.5f);
		g.DrawLine(&pen, 4.0f, 8.0f, 12.0f, 8.0f);
		g.DrawLine(&pen, 4.0f, 8.0f, 6.0f, 6.0f);
		g.DrawLine(&pen, 4.0f, 8.0f, 6.0f, 10.0f);
		g.DrawLine(&pen, 12.0f, 8.0f, 10.0f, 6.0f);
		g.DrawLine(&pen, 12.0f, 8.0f, 10.0f, 10.0f);
		break;
	case CHIP_FITHEIGHT:	// arrows up and down
		g.DrawLine(&pen, 2.5f, 1.5f, 13.5f, 1.5f);
		g.DrawLine(&pen, 2.5f, 14.5f, 13.5f, 14.5f);
		g.DrawLine(&pen, 8.0f, 4.0f, 8.0f, 12.0f);
		g.DrawLine(&pen, 8.0f, 4.0f, 6.0f, 6.0f);
		g.DrawLine(&pen, 8.0f, 4.0f, 10.0f, 6.0f);
		g.DrawLine(&pen, 8.0f, 12.0f, 6.0f, 10.0f);
		g.DrawLine(&pen, 8.0f, 12.0f, 10.0f, 10.0f);
		break;
	case CHIP_FITPAGE:		// a sheet inside corner marks
		g.DrawRectangle(&pen, 5.0f, 4.0f, 6.0f, 8.0f);
		for (int i = 0; i < 4; ++i)
		{
			REAL x = (i & 1) ? 14.5f : 1.5f, y = (i & 2) ? 14.5f : 1.5f;
			g.DrawLine(&pen, x, y, x + ((i & 1) ? -3.0f : 3.0f), y);
			g.DrawLine(&pen, x, y, x, y + ((i & 2) ? -3.0f : 3.0f));
		}
		break;
	case CHIP_AREA:
		{
			Pen dashed(c, 1.3f);
			REAL dashes[2] = { 2.0f, 1.6f };
			dashed.SetDashPattern(dashes, 2);
			g.DrawRectangle(&dashed, 2.0f, 3.0f, 12.0f, 10.0f);
		}
		break;
	case CHIP_ROTATE:
		{
			// the arrow and a small "there is a menu" mark
			g.DrawArc(&pen, 1.0f, 3.0f, 10.0f, 10.0f, -30.0f, 290.0f);
			PointF head[3] = { PointF(12.2f, 3.2f), PointF(11.4f, 7.6f), PointF(7.6f, 5.4f) };
			g.FillPolygon(&brush, head, 3);
			PointF more[3] = { PointF(11.5f, 11.5f), PointF(13.5f, 13.5f), PointF(15.5f, 11.5f) };
			g.DrawLines(&pen, more, 3);
		}
		break;
	case CHIP_INVERT:
		{
			GraphicsPath moon;
			moon.AddArc(2.0f, 2.0f, 12.0f, 12.0f, 0.0f, 270.0f);
			moon.AddBezier(8.0f, 2.0f, 6.0f, 7.0f, 9.0f, 10.0f, 14.0f, 8.0f);
			moon.CloseFigure();
			if (v->invert)
				g.FillPath(&brush, &moon);
			g.DrawPath(&pen, &moon);
		}
		break;
	case CHIP_INFO:
		g.DrawEllipse(&pen, 2.0f, 2.0f, 12.0f, 12.0f);
		g.DrawLine(&pen, 8.0f, 7.5f, 8.0f, 11.0f);
		g.FillEllipse(&brush, 7.2f, 4.2f, 1.6f, 1.6f);
		break;
	case CHIP_SETTINGS:
		g.DrawEllipse(&pen, 4.0f, 4.0f, 8.0f, 8.0f);
		g.DrawEllipse(&pen, 6.8f, 6.8f, 2.4f, 2.4f);
		for (int i = 0; i < 8; ++i)
		{
			double a = i * 3.14159265358979 / 4;
			g.DrawLine(&pen, (REAL)(8 + 4.2 * cos(a)), (REAL)(8 + 4.2 * sin(a)),
				(REAL)(8 + 6.4 * cos(a)), (REAL)(8 + 6.4 * sin(a)));
		}
		break;
	case CHIP_MENU:
		for (int i = 0; i < 3; ++i)
			g.DrawLine(&pen, 2.5f, 4.0f + 4 * i, 13.5f, 4.0f + 4 * i);
		break;
	}
}

static const wchar_t* ChipTip(Viewer* v, int chip)
{
	switch (chip)
	{
	case CHIP_SIDE:
		return HasContents(v) ? T(L"Зміст і закладки (C)", L"Содержание и закладки (C)", L"Contents and bookmarks (C)")
			: T(L"Немає змісту й закладок (Ctrl+D — додати)", L"Нет содержания и закладок (Ctrl+D — добавить)",
				L"No contents or bookmarks (Ctrl+D adds one)");
	case CHIP_BACK:     return T(L"Назад після переходу за посиланням (Alt+←)", L"Назад после перехода по ссылке (Alt+←)", L"Back after following a link (Alt+Left)");
	case CHIP_PREV:     return T(L"Попередня сторінка (Ctrl+PgUp)", L"Предыдущая страница (Ctrl+PgUp)", L"Previous page (Ctrl+PgUp)");
	case CHIP_PAGE:     return T(L"Перейти на сторінку (Ctrl+G)", L"Перейти на страницу (Ctrl+G)", L"Go to page (Ctrl+G)");
	case CHIP_NEXT:     return T(L"Наступна сторінка (Ctrl+PgDn)", L"Следующая страница (Ctrl+PgDn)", L"Next page (Ctrl+PgDn)");
	case CHIP_ZOOMOUT:  return T(L"Зменшити (-)", L"Уменьшить (-)", L"Zoom out (-)");
	case CHIP_ZOOM:     return T(L"Масштаб 100% (Ctrl+1)", L"Масштаб 100% (Ctrl+1)", L"Zoom 100% (Ctrl+1)");
	case CHIP_ZOOMIN:   return T(L"Збільшити (+)", L"Увеличить (+)", L"Zoom in (+)");
	case CHIP_FITWIDTH:  return T(L"По ширині (/)", L"По ширине (/)", L"Fit width (/)");
	case CHIP_FITHEIGHT: return T(L"По висоті (Ctrl+2)", L"По высоте (Ctrl+2)", L"Fit height (Ctrl+2)");
	case CHIP_FITPAGE:   return T(L"Сторінка цілком (*)", L"Страница целиком (*)", L"Fit page (*)");
	case CHIP_AREA:     return T(L"Виділити картинку (Ctrl+миша)", L"Выделить картинку (Ctrl+мышь)", L"Select a picture (Ctrl+mouse)");
	case CHIP_ROTATE:   return T(L"Поворот сторінок", L"Поворот страниц", L"Rotate pages");
	case CHIP_INVERT:   return T(L"Інвертувати кольори (I)", L"Инвертировать цвета (I)", L"Invert colors (I)");
	case CHIP_FIND:     return T(L"Пошук (Ctrl+F)", L"Поиск (Ctrl+F)", L"Find (Ctrl+F)");
	case CHIP_INFO:     return T(L"Про документ", L"О документе", L"About the document");
	case CHIP_SETTINGS: return T(L"Налаштування", L"Настройки", L"Settings");
	case CHIP_MENU:     return T(L"Меню", L"Меню", L"Menu");
	}
	return L"";
}

static void CreateTips(Viewer* v)
{
	v->tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
		0, 0, 0, 0, v->frame, NULL, g_inst, NULL);
	if (!v->tips)
		return;
	if (g_dark)
		SetWindowTheme(v->tips, L"DarkMode_Explorer", NULL);
	for (int i = 0; i < CHIP_COUNT; ++i)
	{
		TOOLINFOW tool = {};
		tool.cbSize = TTTOOLINFOW_V2_SIZE;
		tool.uFlags = TTF_SUBCLASS;
		tool.hwnd = v->frame;
		tool.uId = i;
		tool.lpszText = LPSTR_TEXTCALLBACKW;
		SendMessageW(v->tips, TTM_ADDTOOLW, 0, (LPARAM)&tool);
	}
}

static int ChipAt(Viewer* v, int x, int y)
{
	POINT pt = { x, y };
	for (int i = 0; i < CHIP_COUNT; ++i)
		if (PtInRect(&v->chips[i], pt))
			return i;
	return -1;
}

static void InvalidateBar(Viewer* v)
{
	RECT bar;
	GetClientRect(v->frame, &bar);
	bar.bottom = BarHeight(v);
	InvalidateRect(v->frame, &bar, FALSE);
}

static void PaintBar(Viewer* v, HDC target)
{
	RECT bar;
	GetClientRect(v->frame, &bar);
	bar.bottom = BarHeight(v);
	if (bar.right <= 0)
		return;

	HDC dc = CreateCompatibleDC(target);
	HBITMAP back = CreateCompatibleBitmap(target, bar.right, bar.bottom);
	HGDIOBJ oldBack = SelectObject(dc, back);
	HGDIOBJ oldFont = SelectObject(dc, v->font);
	COLORREF face = g_dark ? RGB(45, 45, 45) : GetSysColor(COLOR_BTNFACE);
	COLORREF ink = g_dark ? RGB(220, 220, 220) : RGB(40, 40, 40);
	COLORREF faint = g_dark ? RGB(110, 110, 110) : RGB(160, 160, 160);
	COLORREF hover = g_dark ? RGB(70, 70, 70) : RGB(205, 226, 248);
	COLORREF pressed = g_dark ? RGB(85, 85, 85) : RGB(185, 212, 242);
	Fill(dc, bar, face);
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, ink);

	int n = PageCount(v);
	bool finding = IsWindowVisible(v->find) != FALSE;
	wchar_t page[32], zoom[16];
	swprintf(page, 32, L"%d / %d", n ? CurrentPage(v) + 1 : 0, n);
	swprintf(zoom, 16, L"%d %%", (int)(EffectiveZoom(v) * 100 + 0.5));

	int button = v->S(28), gap = v->S(2), edge = v->S(4);
	int width[CHIP_COUNT];
	for (int i = 0; i < CHIP_COUNT; ++i)
		width[i] = button;
	SIZE size;
	GetTextExtentPoint32W(dc, page, (int)wcslen(page), &size);
	width[CHIP_PAGE] = std::max((int)size.cx + v->S(20), v->S(64));
	width[CHIP_ZOOM] = v->S(46);
	width[CHIP_ROTATE] = v->S(32);
	if (v->back.empty())
		width[CHIP_BACK] = 0;

	// a narrow window (Quick View) loses the less needed buttons; all of them
	// stay in the menu
	static const int drop[] = { CHIP_INFO, CHIP_SETTINGS, CHIP_AREA, CHIP_FIND, CHIP_INVERT, CHIP_FITPAGE,
		CHIP_FITHEIGHT, CHIP_FITWIDTH, CHIP_ZOOMOUT, CHIP_ZOOMIN, CHIP_ZOOM, CHIP_ROTATE, CHIP_PREV, CHIP_NEXT };
	int need = 2 * edge + (finding ? v->S(220) : 0);
	for (int i = 0; i < CHIP_COUNT; ++i)
		if (width[i])
			need += width[i] + gap;
	for (int i = 0; i < (int)(sizeof(drop) / sizeof(drop[0])) && need > bar.right; ++i)
	{
		need -= width[drop[i]] + gap;
		width[drop[i]] = 0;
	}

	// the first group from the left edge, the rest against the right one
	int x = edge;
	for (int i = 0; i <= CHIP_NEXT; ++i)
	{
		SetRect(&v->chips[i], x, edge / 2, x + width[i], bar.bottom - edge / 2);
		if (width[i])
			x += width[i] + gap;
	}
	int right = bar.right - edge;
	for (int i = CHIP_COUNT - 1; i > CHIP_NEXT; --i)
	{
		SetRect(&v->chips[i], right - width[i], edge / 2, right, bar.bottom - edge / 2);
		if (width[i])
			right -= width[i] + gap;
	}

	for (int i = 0; i < CHIP_COUNT; ++i)
	{
		RECT r = v->chips[i];
		if (v->tips)
		{
			TOOLINFOW tool = {};
			tool.cbSize = TTTOOLINFOW_V2_SIZE;
			tool.hwnd = v->frame;
			tool.uId = i;
			tool.rect = r;
			SendMessageW(v->tips, TTM_NEWTOOLRECTW, 0, (LPARAM)&tool);
		}
		if (!width[i])
		{
			SetRectEmpty(&v->chips[i]);
			continue;
		}
		bool disabled = !n || (i == CHIP_PREV && CurrentPage(v) == 0)
			|| (i == CHIP_NEXT && CurrentPage(v) == n - 1);
		if (i == CHIP_SETTINGS || i == CHIP_MENU)
			disabled = false;
		if (i == CHIP_SIDE)
			disabled = !CanSidebar(v);
		bool on = (i == CHIP_AREA && v->areaMode) || (i == CHIP_SIDE && SidebarShown(v))
			|| (i == CHIP_INVERT && v->invert) || (i == CHIP_FIND && finding)
			|| (i == CHIP_FITWIDTH && v->zoomMode == ZOOM_WIDTH)
			|| (i == CHIP_FITHEIGHT && v->zoomMode == ZOOM_HEIGHT)
			|| (i == CHIP_FITPAGE && v->zoomMode == ZOOM_PAGE);
		if (on || (i == v->barHover && !disabled))
			Fill(dc, r, on && i != v->barHover ? pressed : hover);

		if (i == CHIP_PAGE || i == CHIP_ZOOM)
		{
			if (i == CHIP_PAGE)
			{
				SetDCBrushColor(dc, faint);
				FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
			}
			DrawTextW(dc, i == CHIP_PAGE ? page : zoom, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
		}
		else
		{
			int icon = v->S(16);
			DrawIcon(v, dc, i, (r.left + r.right - icon) / 2, (r.top + r.bottom - icon) / 2, icon,
				disabled ? faint : ink);
		}
	}

	// the free middle: the search box with its state, or a message
	int from = x + v->S(6), to = right - v->S(4);
	if (finding)
	{
		// narrower when that leaves room for the state of the search
		int w = std::max(std::min(v->S(200), std::max(v->S(110), to - from - v->S(240))), v->S(60));
		w = std::min(w, std::max(to - from, v->S(60)));
		int h = v->S(22);
		MoveWindow(v->find, from, (bar.bottom - h) / 2, w, h, TRUE);
		from += w + v->S(8);
	}
	if (from < to)
	{
		RECT status = { from, 0, to, bar.bottom };
		wchar_t line[96];
		if (finding)
			SearchStatus(v, line, 96);
		else
			lstrcpynW(line, v->notice, 96);
		DrawTextW(dc, line, -1, &status, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}

	// a thin line between the bar and the pages
	RECT line = { 0, bar.bottom - 1, bar.right, bar.bottom };
	Fill(dc, line, g_dark ? RGB(70, 70, 70) : RGB(200, 200, 200));

	// the find and page boxes are children: clipped out by the frame style
	BitBlt(target, 0, 0, bar.right, bar.bottom, dc, 0, 0, SRCCOPY);
	SelectObject(dc, oldFont);
	SelectObject(dc, oldBack);
	DeleteObject(back);
	DeleteDC(dc);
}

static bool Rotations(Viewer* v)
{
	if (v->rotate)
		return true;
	for (std::map<int, int>::const_iterator it = v->turns.begin(); it != v->turns.end(); ++it)
		if (it->second)
			return true;
	return false;
}

static HMENU RotateMenu(Viewer* v)
{
	HMENU menu = CreatePopupMenu();
	UINT off = PageCount(v) ? MF_STRING : MF_STRING | MF_GRAYED;
	AppendMenuW(menu, off, CMD_PAGERIGHT, T(L"Повернути поточну сторінку за годинниковою стрілкою\tCtrl+R",
		L"Повернуть текущую страницу по часовой стрелке\tCtrl+R", L"Rotate this page clockwise\tCtrl+R"));
	AppendMenuW(menu, off, CMD_PAGELEFT, T(L"Повернути поточну сторінку проти годинникової стрілки\tCtrl+L",
		L"Повернуть текущую страницу против часовой стрелки\tCtrl+L", L"Rotate this page counterclockwise\tCtrl+L"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, off, CMD_ROTATERIGHT, T(L"Повернути всі сторінки за годинниковою стрілкою\tCtrl+Shift+R",
		L"Повернуть все страницы по часовой стрелке\tCtrl+Shift+R", L"Rotate all pages clockwise\tCtrl+Shift+R"));
	AppendMenuW(menu, off, CMD_ROTATELEFT, T(L"Повернути всі сторінки проти годинникової стрілки\tCtrl+Shift+L",
		L"Повернуть все страницы против часовой стрелки\tCtrl+Shift+L", L"Rotate all pages counterclockwise\tCtrl+Shift+L"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, Rotations(v) ? MF_STRING : MF_STRING | MF_GRAYED, CMD_ROTRESET,
		T(L"Скинути поворот", L"Сбросить поворот", L"Reset rotation"));
	return menu;
}

// What is known about the document and the current page
static HMENU InfoMenu(Viewer* v)
{
	HMENU menu = CreatePopupMenu();
	wchar_t line[MAX_PATH + 64];
	// a menu takes "&" for the mark of a hot key
	std::wstring name = v->fileName;
	for (size_t i = 0; i < name.size(); ++i)
		if (name[i] == L'&')
			name.insert(i++, 1, L'&');
	if (name.size() > 80)
		name = name.substr(0, 77) + L"...";
	AppendMenuW(menu, MF_STRING, 0, name.c_str());
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);

	WIN32_FILE_ATTRIBUTE_DATA data = {};
	wchar_t path[2 * MAX_PATH];
	swprintf(path, 2 * MAX_PATH, L"%ls%ls", v->folder, v->fileName);
	if (GetFileAttributesExW(path, GetFileExInfoStandard, &data))
	{
		double bytes = data.nFileSizeHigh * 4294967296.0 + data.nFileSizeLow;
		swprintf(line, MAX_PATH, T(L"Розмір файлу: %.1f МБ", L"Размер файла: %.1f МБ", L"File size: %.1f MB"), bytes / 1048576);
		AppendMenuW(menu, MF_STRING, 0, line);
	}
	swprintf(line, MAX_PATH, T(L"Сторінок: %d", L"Страниц: %d", L"Pages: %d"), PageCount(v));
	AppendMenuW(menu, MF_STRING, 0, line);

	int page = CurrentPage(v);
	PageSize p;
	bool known = false, text = false, asked = false;
	if (v->doc)
	{
		EnterCriticalSection(&v->doc->cs);
		if (page < (int)v->doc->pages.size() && v->doc->pages[page].known)
		{
			p = v->doc->pages[page];
			known = true;
		}
		std::map<int, PageText>::const_iterator it = v->doc->texts.find(page);
		asked = it != v->doc->texts.end();
		text = asked && !it->second.words.empty();
		LeaveCriticalSection(&v->doc->cs);
	}
	if (known && p.dpi > 0)
	{
		swprintf(line, MAX_PATH, T(L"Сторінка %d: %d × %d мм, %d dpi", L"Страница %d: %d × %d мм, %d dpi", L"Page %d: %d × %d mm, %d dpi"),
			page + 1, (int)(p.w * 25.4 / p.dpi + 0.5), (int)(p.h * 25.4 / p.dpi + 0.5), (int)p.dpi);
		AppendMenuW(menu, MF_STRING, 0, line);
	}
	if (asked)
		AppendMenuW(menu, MF_STRING, 0, text
			? T(L"Текстовий шар: є", L"Текстовый слой: есть", L"Text layer: yes")
			: T(L"Текстовий шар: на цій сторінці немає", L"Текстовый слой: на этой странице нет", L"Text layer: none on this page"));
	return menu;
}

// A menu that drops from a button of the bar
static void DropMenu(Viewer* v, int chip, HMENU menu)
{
	RECT r = v->chips[chip];
	POINT pt = { r.left, r.bottom };
	ClientToScreen(v->frame, &pt);
	HWND view = v->view;
	DarkMenus(true);
	int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, view, NULL);
	DarkMenus(false);
	DestroyMenu(menu);
	if (cmd && IsWindow(view))
		Command(v, cmd);
}
