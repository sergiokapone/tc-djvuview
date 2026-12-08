// Mouse selection of words and of a picture area, and the clipboard.
#pragma once

enum { DRAG_NONE, DRAG_PAN, DRAG_TEXT, DRAG_AREA };
enum { TIMER_AUTOSCROLL = 1, TIMER_NOTICE = 2 };

static void Notice(Viewer* v, const wchar_t* text)
{
	wcsncpy(v->notice, text, 79);
	v->notice[79] = 0;
	SetTimer(v->frame, TIMER_NOTICE, 4000, NULL);
	InvalidateRect(v->frame, NULL, FALSE);
}

static void ClearSelection(Viewer* v)
{
	v->hasText = v->hasArea = false;
	InvalidateRect(v->view, NULL, FALSE);
}

// The page under a point of the view and the place on it (0..1, may be outside
// when the point is between pages and nearest is asked for)
static int PageAt(Viewer* v, int x, int y, bool nearest, float* fx, float* fy)
{
	int docX = x + v->x, docY = y + v->y;
	for (int i = 0; i < PageCount(v); ++i)
	{
		const RECT& r = v->rects[i];
		bool last = i == PageCount(v) - 1;
		if (docY >= r.bottom + v->Gap() / 2 && !last)
			continue;
		if (!nearest && (docX < r.left || docX >= r.right || docY < r.top || docY >= r.bottom))
			return -1;
		*fx = (float)(docX - r.left) / (r.right - r.left);
		*fy = (float)(docY - r.top) / (r.bottom - r.top);
		return i;
	}
	return -1;
}

// The word at a point; with nearest, the closest one on that page
static bool WordAt(Viewer* v, int x, int y, bool nearest, int* page, int* word)
{
	float fx, fy;
	int p = PageAt(v, x, y, nearest, &fx, &fy);
	if (p < 0 || !v->doc)
		return false;

	bool found = false;
	EnterCriticalSection(&v->doc->cs);
	std::map<int, PageText>::const_iterator it = v->doc->texts.find(p);
	if (it != v->doc->texts.end())
	{
		float best = 1e9f;
		const vector<Word>& words = it->second.words;
		for (size_t i = 0; i < words.size(); ++i)
		{
			PartRect r = Rotated(words[i].rect, it->second.orientation + v->Rot(p));
			float dx = std::max(std::max(r.l - fx, fx - r.r), 0.0f);
			float dy = std::max(std::max(r.t - fy, fy - r.b), 0.0f);
			if (!nearest && (dx > 0.004f || dy > 0.002f))
				continue;
			float distance = dy * 20 + dx;	// the line matters more
			if (distance < best)
			{
				best = distance;
				*page = p;
				*word = (int)i;
				found = true;
			}
		}
	}
	LeaveCriticalSection(&v->doc->cs);
	return found;
}

// The link under a point of the view, as a key for v->hover (-1: none)
static int LinkAt(Viewer* v, int x, int y, Link* out)
{
	float fx, fy;
	int page = PageAt(v, x, y, false, &fx, &fy);
	if (page < 0 || !v->doc)
		return -1;
	int key = -1;
	EnterCriticalSection(&v->doc->cs);
	std::map<int, PageText>::const_iterator it = v->doc->texts.find(page);
	if (it != v->doc->texts.end())
	{
		const vector<Link>& links = it->second.links;
		for (size_t i = 0; i < links.size() && key < 0; ++i)
		{
			PartRect r = Rotated(links[i].rect, v->Rot(page));
			if (fx >= r.l && fx <= r.r && fy >= r.t && fy <= r.b)
			{
				key = page * 8192 + (int)i;
				if (out)
					*out = links[i];
			}
		}
	}
	LeaveCriticalSection(&v->doc->cs);
	return key;
}

// Frame of the hovered link and its target in the bottom bar
static void SetHover(Viewer* v, int key, const Link* link)
{
	if (key == v->hover)
		return;
	v->hover = key;
	InvalidateRect(v->view, NULL, FALSE);
	if (key < 0)
	{
		v->notice[0] = 0;
		InvalidateRect(v->frame, NULL, FALSE);
		return;
	}
	wchar_t text[80];
	if (link->page >= 0)
		swprintf(text, 80, L"→ %ls %d", T(L"стор.", L"стр.", L"page"), link->page + 1);
	else
		swprintf(text, 80, L"→ %.70ls", link->url.c_str());
	Notice(v, text);
}

static void FollowLink(Viewer* v, const Link& link)
{
	if (link.page >= 0)
	{
		int n = PageCount(v);
		int page = 0;
		while (page < n - 1 && v->rects[page].bottom <= v->y)
			++page;
		const RECT& r = v->rects[page];
		if (v->back.size() >= 100)
			v->back.erase(v->back.begin());
		v->back.push_back(std::make_pair(page, MulDiv(v->y - r.top, 10000, r.bottom - r.top)));
		SetHover(v, -1, NULL);
		GoToPage(v, link.page);
		return;
	}
	// a book is not trusted: only addresses of the web and of mail are opened
	const wchar_t* url = link.url.c_str();
	if (!_wcsnicmp(url, L"http://", 7) || !_wcsnicmp(url, L"https://", 8) || !_wcsnicmp(url, L"mailto:", 7))
		ShellExecuteW(v->frame, L"open", url, NULL, NULL, SW_SHOWNORMAL);
	else
		Notice(v, T(L"Це посилання не відкривається", L"Эта ссылка не открывается", L"This link cannot be opened"));
}

static void GoBack(Viewer* v)
{
	if (v->back.empty())
		return;
	std::pair<int, int> place = v->back.back();
	v->back.pop_back();
	if (place.first < PageCount(v))
	{
		const RECT& r = v->rects[place.first];
		ScrollTo(v, v->x, r.top + MulDiv(place.second, r.bottom - r.top, 10000));
	}
	InvalidateRect(v->frame, NULL, FALSE);
}

// The selected words of a page, as first..last; false if none
static bool SelectedRange(Viewer* v, int page, const vector<Word>& words, int* first, int* last)
{
	int count = (int)words.size();
	if (!v->hasText || count <= 0)
		return false;
	int p0 = v->anchorPage, w0 = v->anchorWord, p1 = v->focusPage, w1 = v->focusWord;
	if (p1 < p0 || (p1 == p0 && w1 < w0))
	{
		std::swap(p0, p1);
		std::swap(w0, w1);
	}
	if (page < p0 || page > p1)
		return false;
	*first = page == p0 ? std::min(w0, count - 1) : 0;
	*last = page == p1 ? std::min(w1, count - 1) : count - 1;
	while (*last < count - 1 && words[*last].text.empty())
		++*last;
	return true;
}

// Selected words as solid blocks, one per line; lines that follow each other
// touch, so that a paragraph looks like one block
static void LineBlocks(const vector<Word>& words, int first, int last, vector<PartRect>& out)
{
	for (int i = first; i <= last; )
	{
		const PartRect& line = words[i].line;
		PartRect block = words[i].rect;
		int j = i;
		while (j <= last && words[j].line.t == line.t && words[j].line.l == line.l && words[j].line.b == line.b)
		{
			block.l = std::min(block.l, words[j].rect.l);
			block.r = std::max(block.r, words[j].rect.r);
			++j;
		}
		block.t = line.t;
		block.b = line.b;
		// selection that goes on to another line covers this one to its end
		if (i > first)
			block.l = std::min(block.l, line.l);
		if (j <= last)
			block.r = std::max(block.r, line.r);

		if (!out.empty())
		{
			PartRect& above = out.back();
			float height = block.b - block.t;
			if (block.t > above.t && block.t - above.b < height * 0.8f && block.l < above.r && block.r > above.l)
				above.b = block.t = (above.b + block.t) / 2;
		}
		out.push_back(block);
		i = j;
	}
}

static void Tint(HDC dc, HDC src, const RECT& r)
{
	BLENDFUNCTION blend = { AC_SRC_OVER, 0, 90, 0 };
	AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, src, 0, 0, 1, 1, blend);
}

// Called with doc->cs held
static void PaintSelection(Viewer* v, HDC dc, int page, const RECT& r)
{
	bool area = v->hasArea && v->areaPage == page;
	int first = 0, last = -1;
	std::map<int, PageText>::const_iterator it = v->doc->texts.find(page);
	bool words = it != v->doc->texts.end()
		&& SelectedRange(v, page, it->second.words, &first, &last);
	if (v->hover >= 0 && v->hover / 8192 == page && it != v->doc->texts.end()
			&& v->hover % 8192 < (int)it->second.links.size())
	{
		PartRect part = Rotated(it->second.links[v->hover % 8192].rect, v->Rot(page));
		int w = r.right - r.left, h = r.bottom - r.top;
		RECT box = { r.left + (int)(part.l * w), r.top + (int)(part.t * h),
			r.left + (int)(part.r * w), r.top + (int)(part.b * h) };
		SetDCBrushColor(dc, RGB(0, 150, 60));
		for (int i = 0; i < v->S(2); ++i)
		{
			FrameRect(dc, &box, (HBRUSH)GetStockObject(DC_BRUSH));
			InflateRect(&box, -1, -1);
		}
	}
	if (!area && !words)
		return;

	HDC src = CreateCompatibleDC(dc);
	HBITMAP pixel = CreateCompatibleBitmap(dc, 1, 1);
	HGDIOBJ old = SelectObject(src, pixel);
	SetPixel(src, 0, 0, RGB(0, 120, 215));

	if (words)
	{
		vector<PartRect> blocks;
		LineBlocks(it->second.words, first, last, blocks);
		// one fill through the union of the blocks: no darker overlaps
		HRGN region = CreateRectRgn(0, 0, 0, 0);
		for (size_t i = 0; i < blocks.size(); ++i)
		{
			RECT b = PartOnPage(v, page, blocks[i], it->second.orientation, r);
			HRGN one = CreateRectRgnIndirect(&b);
			CombineRgn(region, region, one, RGN_OR);
			DeleteObject(one);
		}
		RECT box;
		GetRgnBox(region, &box);
		SelectClipRgn(dc, region);
		Tint(dc, src, box);
		SelectClipRgn(dc, NULL);
		DeleteObject(region);
	}
	if (area)
	{
		int w = r.right - r.left, h = r.bottom - r.top;
		RECT a = { r.left + (int)(v->area.l * w), r.top + (int)(v->area.t * h),
			r.left + (int)(v->area.r * w), r.top + (int)(v->area.b * h) };
		Tint(dc, src, a);
		SetDCBrushColor(dc, RGB(0, 120, 215));
		FrameRect(dc, &a, (HBRUSH)GetStockObject(DC_BRUSH));
	}

	SelectObject(src, old);
	DeleteObject(pixel);
	DeleteDC(src);
}

//////////////////////////////////////////////////////////////////////////////
// Clipboard

static bool PutClipboard(HWND wnd, UINT format, HGLOBAL data)
{
	if (!data)
		return false;
	for (int attempt = 0; attempt < 10; ++attempt)
	{
		if (OpenClipboard(wnd))
		{
			EmptyClipboard();
			bool ok = SetClipboardData(format, data) != NULL;
			CloseClipboard();
			if (!ok)
				GlobalFree(data);
			return ok;
		}
		Sleep(20);	// another program holds the clipboard
	}
	GlobalFree(data);
	return false;
}

static void CopyText(Viewer* v, const std::wstring& text)
{
	HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
	if (data)
	{
		memcpy(GlobalLock(data), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
		GlobalUnlock(data);
	}
	wchar_t message[80];
	if (PutClipboard(v->frame, CF_UNICODETEXT, data))
		swprintf(message, 80, L"%ls %d", T(L"Скопійовано символів:", L"Скопировано символов:", L"Characters copied:"), (int)text.size());
	else
		wcscpy(message, T(L"Буфер обміну зайнятий", L"Буфер обмена занят", L"The clipboard is busy"));
	Notice(v, message);
}

static void AppendWord(std::wstring& out, const Word& w)
{
	out += w.text;
	if (w.after == 1)
		out += L' ';
	else if (w.after == 2)
	{
		while (!out.empty() && out[out.size() - 1] == L' ')
			out.resize(out.size() - 1);
		out += L"\r\n";
	}
}

static std::wstring SelectedText(Viewer* v)
{
	std::wstring out;
	if (!v->hasText || !v->doc)
		return out;
	int from = std::min(v->anchorPage, v->focusPage), to = std::max(v->anchorPage, v->focusPage);
	EnterCriticalSection(&v->doc->cs);
	for (int page = from; page <= to; ++page)
	{
		std::map<int, PageText>::const_iterator it = v->doc->texts.find(page);
		int first, last;
		if (it == v->doc->texts.end() || !SelectedRange(v, page, it->second.words, &first, &last))
			continue;
		for (int i = first; i <= last; ++i)
			AppendWord(out, it->second.words[i]);
	}
	LeaveCriticalSection(&v->doc->cs);
	while (!out.empty() && out[out.size() - 1] <= L' ')
		out.resize(out.size() - 1);
	return out;
}

// Words whose centre is inside the selected area
static std::wstring AreaText(Viewer* v)
{
	std::wstring out;
	if (!v->hasArea || !v->doc)
		return out;
	EnterCriticalSection(&v->doc->cs);
	std::map<int, PageText>::const_iterator it = v->doc->texts.find(v->areaPage);
	if (it != v->doc->texts.end())
	{
		for (size_t i = 0; i < it->second.words.size(); ++i)
		{
			PartRect r = Rotated(it->second.words[i].rect, it->second.orientation + v->Rot(v->areaPage));
			float x = (r.l + r.r) / 2, y = (r.t + r.b) / 2;
			if (x >= v->area.l && x <= v->area.r && y >= v->area.t && y <= v->area.b)
				AppendWord(out, it->second.words[i]);
		}
	}
	LeaveCriticalSection(&v->doc->cs);
	while (!out.empty() && out[out.size() - 1] <= L' ')
		out.resize(out.size() - 1);
	return out;
}

// file: save there as PNG, otherwise the picture goes to the clipboard
static void RequestClip(Viewer* v, int page, const PartRect& part, const wchar_t* file = L"")
{
	if (!v->doc || page < 0 || page >= PageCount(v))
		return;
	EnterCriticalSection(&v->doc->cs);
	v->doc->clip.pending = true;
	v->doc->clip.page = page;
	v->doc->clip.rotate = v->Rot(page);
	v->doc->clip.part = part;
	v->doc->clip.file = file;
	LeaveCriticalSection(&v->doc->cs);
	SetEvent(v->doc->wake);
}

static bool SavePng(const DIBSECTION& dib, int dpi, const wchar_t* file)
{
	Gdiplus::GdiplusStartupInput input;
	ULONG_PTR token;
	if (Gdiplus::GdiplusStartup(&token, &input, NULL) != Gdiplus::Ok)
		return false;
	bool ok = false;
	{
		int w = dib.dsBm.bmWidth, h = dib.dsBm.bmHeight, stride = (w * 3 + 3) & ~3;
		// the DIB is bottom-up: start at its last row and go back
		Gdiplus::Bitmap bitmap(w, h, -stride, PixelFormat24bppRGB, (BYTE*)dib.dsBm.bmBits + (size_t)(h - 1) * stride);
		if (dpi > 0)
			bitmap.SetResolution((Gdiplus::REAL)dpi, (Gdiplus::REAL)dpi);
		const CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
		ok = bitmap.Save(file, &png, NULL) == Gdiplus::Ok;
	}
	Gdiplus::GdiplusShutdown(token);
	return ok;
}

// Ask for a file name, then let the worker render and save the picture
static void SaveAsPng(Viewer* v, int page, const PartRect& part)
{
	if (!v->doc || page < 0 || page >= PageCount(v))
		return;
	wchar_t file[MAX_PATH], folder[MAX_PATH], title[MAX_PATH];
	wcscpy(title, v->fileName);
	wchar_t* dot = wcsrchr(title, L'.');
	if (dot)
		*dot = 0;
	// library names go on with "(publisher, year)(ru)...": leave that out
	wchar_t* tail = wcsstr(title, L" (");
	if (tail && tail - title > 10)
		*tail = 0;
	swprintf(file, MAX_PATH, L"%.100ls - %ls %d.png", title, T(L"стор.", L"стр.", L"page"), page + 1);
	GetPrivateProfileStringW(L"DjVuView", L"SaveFolder", v->folder, folder, MAX_PATH, g_ini);

	Doc* doc = v->doc;
	int rotate = v->Rot(page);
	HWND frame = v->frame;
	OPENFILENAMEW ofn = {};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = GetAncestor(frame, GA_ROOT);
	ofn.lpstrFilter = L"PNG (*.png)\0*.png\0";
	ofn.lpstrFile = file;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrInitialDir = folder;
	ofn.lpstrDefExt = L"png";
	ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	DarkMenus(true);
	BOOL chosen = GetSaveFileNameW(&ofn);
	DarkMenus(false);
	// the window may have moved to another file meanwhile
	if (!chosen || !IsWindow(frame) || v->doc != doc || v->Rot(page) != rotate)
		return;

	wchar_t dir[MAX_PATH];
	wcscpy(dir, file);
	wchar_t* slash = wcsrchr(dir, L'\\');
	if (slash)
	{
		slash[slash > dir && slash[-1] == L':' ? 1 : 0] = 0;
		WritePrivateProfileStringW(L"DjVuView", L"SaveFolder", dir, g_ini);
	}
	RequestClip(v, page, part, file);
}

// The worker has rendered the picture: to the clipboard or into the file
static void TakeClip(Viewer* v)
{
	if (!v->doc)
		return;
	EnterCriticalSection(&v->doc->cs);
	HBITMAP bitmap = v->doc->clip.bitmap;
	int dpi = v->doc->clip.dpi;
	bool failed = v->doc->clip.failed;
	std::wstring file = v->doc->clip.file;
	v->doc->clip.bitmap = NULL;
	v->doc->clip.failed = false;
	LeaveCriticalSection(&v->doc->cs);

	DIBSECTION dib;
	bool ok = false;
	wchar_t message[80] = L"";
	if (bitmap && !file.empty())
	{
		ok = GetObjectW(bitmap, sizeof(dib), &dib) == sizeof(dib) && SavePng(dib, dpi, file.c_str());
		if (ok)
			swprintf(message, 80, L"%ls %d × %d", T(L"Збережено PNG", L"Сохранён PNG", L"PNG saved"),
				(int)dib.dsBm.bmWidth, (int)dib.dsBm.bmHeight);
		DeleteObject(bitmap);
		if (!ok)
			wcscpy(message, T(L"Не вдалося зберегти файл", L"Не удалось сохранить файл", L"Cannot save the file"));
		Notice(v, message);
		return;
	}
	if (bitmap && GetObjectW(bitmap, sizeof(dib), &dib) == sizeof(dib))
	{
		BITMAPINFOHEADER header = dib.dsBmih;
		size_t size = (size_t)((header.biWidth * 3 + 3) & ~3) * header.biHeight;
		header.biSizeImage = (DWORD)size;
		header.biXPelsPerMeter = header.biYPelsPerMeter = MulDiv(dpi, 10000, 254);
		HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, sizeof(header) + size);
		if (data)
		{
			BYTE* p = (BYTE*)GlobalLock(data);
			memcpy(p, &header, sizeof(header));
			memcpy(p + sizeof(header), dib.dsBm.bmBits, size);
			GlobalUnlock(data);
			ok = PutClipboard(v->frame, CF_DIB, data);
		}
		if (ok)
			swprintf(message, 80, L"%ls %d × %d", T(L"Скопійовано картинку", L"Скопирована картинка", L"Picture copied"),
				(int)header.biWidth, (int)header.biHeight);
	}
	if (bitmap)
		DeleteObject(bitmap);
	if (!ok && (bitmap || failed))
		wcscpy(message, T(L"Не вдалося скопіювати картинку", L"Не удалось скопировать картинку", L"Cannot copy the picture"));
	if (message[0])
		Notice(v, message);
}

static void CopySelection(Viewer* v)
{
	if (v->hasArea)
		RequestClip(v, v->areaPage, v->area);
	else if (v->hasText)
	{
		std::wstring text = SelectedText(v);
		if (!text.empty())
			CopyText(v, text);
	}
}

static void SelectPageText(Viewer* v)
{
	if (!v->doc || PageCount(v) == 0)
		return;
	int page = CurrentPage(v), count = 0;
	EnterCriticalSection(&v->doc->cs);
	std::map<int, PageText>::const_iterator it = v->doc->texts.find(page);
	if (it != v->doc->texts.end())
		count = (int)it->second.words.size();
	LeaveCriticalSection(&v->doc->cs);

	ClearSelection(v);
	if (!count)
	{
		Notice(v, T(L"На сторінці немає тексту", L"На странице нет текста", L"No text on this page"));
		return;
	}
	v->hasText = true;
	v->anchorPage = v->focusPage = page;
	v->anchorWord = 0;
	v->focusWord = count - 1;
}

//////////////////////////////////////////////////////////////////////////////
// Mouse

static void SetViewCursor(Viewer* v)
{
	LPCWSTR cursor = IDC_SIZEALL;
	POINT pt;
	GetCursorPos(&pt);
	ScreenToClient(v->view, &pt);
	int page, word;
	if (v->drag == DRAG_AREA || (v->drag == DRAG_NONE && (v->areaMode || GetKeyState(VK_CONTROL) < 0)))
		cursor = IDC_CROSS;
	else if (v->drag == DRAG_NONE && LinkAt(v, pt.x, pt.y, NULL) >= 0)
		cursor = IDC_HAND;
	else if (v->drag == DRAG_TEXT || (v->drag == DRAG_NONE && WordAt(v, pt.x, pt.y, false, &page, &word)))
		cursor = IDC_IBEAM;
	SetCursor(LoadCursorW(NULL, cursor));
}

static void ExtendSelection(Viewer* v, int x, int y)
{
	if (v->drag == DRAG_TEXT)
	{
		int page, word;
		if (WordAt(v, x, y, true, &page, &word))
		{
			v->hasText = true;
			v->focusPage = page;
			v->focusWord = word;
		}
	}
	else if (v->drag == DRAG_AREA && v->areaPage < PageCount(v))
	{
		// from the point where the button went down, inside that page
		const RECT& r = v->rects[v->areaPage];
		float w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
		float ax = (v->dragFrom.x + v->dragScroll.x - r.left) / w, ay = (v->dragFrom.y + v->dragScroll.y - r.top) / h;
		float bx = (x + v->x - r.left) / w, by = (y + v->y - r.top) / h;
		bx = std::max(0.0f, std::min(bx, 1.0f));
		by = std::max(0.0f, std::min(by, 1.0f));
		v->area.l = std::min(ax, bx);
		v->area.r = std::max(ax, bx);
		v->area.t = std::min(ay, by);
		v->area.b = std::max(ay, by);
		v->hasArea = true;
	}
	InvalidateRect(v->view, NULL, FALSE);
}

static void MouseDown(Viewer* v, UINT msg, int x, int y, WPARAM keys)
{
	v->dragFrom.x = v->mouse.x = x;
	v->dragFrom.y = v->mouse.y = y;
	v->dragScroll.x = v->x;
	v->dragScroll.y = v->y;
	v->drag = DRAG_PAN;
	v->clickLink = msg == WM_LBUTTONDOWN && !v->areaMode && !(keys & (MK_CONTROL | MK_SHIFT));

	if (msg != WM_MBUTTONDOWN)
	{
		float fx, fy;
		int page, word;
		if (v->areaMode || (keys & MK_CONTROL))
		{
			page = PageAt(v, x, y, false, &fx, &fy);
			if (page >= 0)
			{
				ClearSelection(v);
				v->drag = DRAG_AREA;
				v->areaPage = page;
			}
		}
		else if ((keys & MK_SHIFT) && v->hasText)
		{
			v->drag = DRAG_TEXT;
			ExtendSelection(v, x, y);
		}
		else if (WordAt(v, x, y, false, &page, &word))
		{
			ClearSelection(v);
			v->drag = DRAG_TEXT;
			v->anchorPage = v->focusPage = page;
			v->anchorWord = v->focusWord = word;
			v->hasText = msg == WM_LBUTTONDBLCLK;	// a double click takes the word
		}
		else
			ClearSelection(v);
	}

	SetCapture(v->view);
	if (v->drag != DRAG_PAN)
		SetTimer(v->view, TIMER_AUTOSCROLL, 60, NULL);
	SetViewCursor(v);
}

static void MouseMove(Viewer* v, int x, int y)
{
	v->mouse.x = x;
	v->mouse.y = y;
	if (v->drag == DRAG_NONE)
	{
		Link link;
		int key = LinkAt(v, x, y, &link);
		SetHover(v, key, &link);
	}
	// a drag is not a click any more
	if (v->drag != DRAG_NONE && (abs(x - v->dragFrom.x) > 3 || abs(y - v->dragFrom.y) > 3))
		v->clickLink = false;
	if (v->drag == DRAG_PAN)
		ScrollTo(v, v->dragScroll.x - (x - v->dragFrom.x), v->dragScroll.y - (y - v->dragFrom.y));
	else if (v->drag != DRAG_NONE
			&& (v->hasText || v->hasArea || abs(x - v->dragFrom.x) > 3 || abs(y - v->dragFrom.y) > 3))
		ExtendSelection(v, x, y);
}

// Dragging a selection beyond the edge scrolls
static void AutoScroll(Viewer* v)
{
	if (v->drag != DRAG_TEXT && v->drag != DRAG_AREA)
		return;
	int dy = v->mouse.y < 0 ? v->mouse.y : v->mouse.y > v->ch ? v->mouse.y - v->ch : 0;
	int dx = v->mouse.x < 0 ? v->mouse.x : v->mouse.x > v->cw ? v->mouse.x - v->cw : 0;
	if (dx || dy)
	{
		ScrollTo(v, v->x + dx, v->y + dy);
		ExtendSelection(v, v->mouse.x, v->mouse.y);
	}
}

static void AreaMenu(Viewer* v)
{
	std::wstring text = AreaText(v);
	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING, 1, T(L"Копіювати картинку\tCtrl+C", L"Копировать картинку\tCtrl+C", L"Copy picture\tCtrl+C"));
	AppendMenuW(menu, MF_STRING, 4, T(L"Зберегти як PNG…\tCtrl+S", L"Сохранить как PNG…\tCtrl+S", L"Save as PNG…\tCtrl+S"));
	AppendMenuW(menu, text.empty() ? MF_STRING | MF_GRAYED : MF_STRING, 2,
		T(L"Копіювати текст з області", L"Копировать текст из области", L"Copy text of the area"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING, 3, T(L"Зняти виділення\tEsc", L"Снять выделение\tEsc", L"Drop the selection\tEsc"));

	POINT pt;
	GetCursorPos(&pt);
	HWND view = v->view;
	DarkMenus(true);
	int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, view, NULL);
	DarkMenus(false);
	DestroyMenu(menu);
	if (!IsWindow(view))
		return;
	if (cmd == 1)
		CopySelection(v);
	else if (cmd == 2)
		CopyText(v, text);
	else if (cmd == 3)
		ClearSelection(v);
	else if (cmd == 4)
		SaveAsPng(v, v->areaPage, v->area);
}

static void MouseUp(Viewer* v, int x, int y)
{
	int drag = v->drag;
	if (drag == DRAG_NONE)
		return;
	ReleaseCapture();	// resets v->drag
	if (drag != DRAG_AREA)
	{
		Link link;
		if (v->clickLink && LinkAt(v, x, y, &link) >= 0)
		{
			ClearSelection(v);
			FollowLink(v, link);
		}
		return;
	}

	if (v->areaMode)
	{
		v->areaMode = false;
		InvalidateRect(v->frame, NULL, FALSE);
	}
	if (v->hasArea && abs(x - v->dragFrom.x) > 4 && abs(y - v->dragFrom.y) > 4)
		AreaMenu(v);
	else
		ClearSelection(v);
}
