// Sidebar (contents and own bookmarks) and text search - the window side.
// Included by djvuview.cpp after the layout and scrolling functions.
#pragma once

static void Command(Viewer* v, int cmd);

//////////////////////////////////////////////////////////////////////////////
// Own bookmarks: DjVuView.bookmarks.ini next to the plugin. A file is known by
// its name and size, so a moved book keeps its bookmarks.

static void BookmarksPath(wchar_t* out)
{
	wcscpy(out, g_ini);
	wchar_t* dot = wcsrchr(out, L'.');
	if (dot && dot - out < MAX_PATH - 16)
		wcscpy(dot, L".bookmarks.ini");
}

static void LoadMarks(Viewer* v)
{
	wchar_t ini[MAX_PATH + 16], list[4096];
	BookmarksPath(ini);
	v->marks.clear();
	GetPrivateProfileStringW(v->markKey, L"Pages", L"", list, 4096, ini);
	for (wchar_t* p = list; *p; )
	{
		int page = (int)wcstol(p, &p, 10);
		if (page > 0)
			v->marks.push_back(page - 1);
		while (*p && (*p < L'0' || *p > L'9'))
			++p;
	}
}

static void SaveMarks(Viewer* v)
{
	wchar_t ini[MAX_PATH + 16];
	BookmarksPath(ini);
	if (v->marks.empty())
	{
		WritePrivateProfileStringW(v->markKey, NULL, NULL, ini);
		return;
	}
	std::wstring list;
	for (size_t i = 0; i < v->marks.size() && list.size() < 4000; ++i)
	{
		wchar_t n[16];
		swprintf(n, 16, L"%ls%d", i ? L"," : L"", v->marks[i] + 1);
		list += n;
	}
	WritePrivateProfileStringW(v->markKey, L"File", v->fileName, ini);
	WritePrivateProfileStringW(v->markKey, L"Pages", list.c_str(), ini);
}

//////////////////////////////////////////////////////////////////////////////
// The last read place: DjVuView.history.ini, "page,offset" (offset of the top
// of the window in 1/10000 of that page). No entry means the beginning.

static void HistoryPath(wchar_t* out)
{
	wcscpy(out, g_ini);
	wchar_t* dot = wcsrchr(out, L'.');
	if (dot && dot - out < MAX_PATH - 16)
		wcscpy(dot, L".history.ini");
}

static void ShowHit(Viewer* v);

// A file opened from the results of the GrepFS plugin: it knows the page and the searched text
static void AskSearchPlugin(Viewer* v, const wchar_t* path)
{
	v->hitPage = v->hitFlags = 0;
	v->hitText.clear();
	static const wchar_t* const names[] = { L"GrepFS.wfx64", L"GrepFS.wlx64", L"GrepFS.wfx", L"GrepFS.wlx" };
	for (int i = 0; i < 4; ++i)
	{
		HMODULE module = GetModuleHandleW(names[i]);
		typedef int (__stdcall *Hit)(const wchar_t*, wchar_t*, int, int*);
		Hit hit = module ? (Hit)GetProcAddress(module, "GrepFSHit") : NULL;
		if (!hit)
			continue;
		wchar_t text[512] = L"";
		v->hitPage = std::max(0, hit(path, text, 512, &v->hitFlags));
		if (v->hitPage)
			v->hitText = text;
		return;
	}
}

static void SaveLastPage(Viewer* v)
{
	// not if the document never got as far as showing the remembered place
	int n = PageCount(v);
	if (!v->rememberPage || v->restorePending || n == 0)
		return;

	int page = 0;
	while (page < n - 1 && v->rects[page].bottom <= v->y)
		++page;
	// opened on a found page and not read further: the remembered place stays
	if (v->hitPage > 0 && abs(page - (v->hitPage - 1)) <= 1)
		return;
	const RECT& r = v->rects[page];
	int offset = MulDiv(v->y - r.top, 10000, r.bottom - r.top);

	wchar_t ini[MAX_PATH + 16];
	HistoryPath(ini);
	if (page == 0 && offset <= 0)
	{
		if (GetFileAttributesW(ini) != INVALID_FILE_ATTRIBUTES)
			WritePrivateProfileStringW(v->markKey, NULL, NULL, ini);
		return;
	}
	wchar_t value[32];
	swprintf(value, 32, L"%d,%d", page + 1, offset);
	WritePrivateProfileStringW(v->markKey, L"File", v->fileName, ini);
	WritePrivateProfileStringW(v->markKey, L"Last", value, ini);
}

// Called once the pages of a new document are laid out
static void RestoreLastPage(Viewer* v)
{
	if (!v->restorePending || PageCount(v) == 0 || v->ch <= 0)
		return;
	v->restorePending = false;
	if (v->hitPage > PageCount(v))
		v->hitPage = 0;
	if (v->hitPage > 0)
	{
		ShowHit(v);
		return;
	}
	if (!v->rememberPage)
		return;

	wchar_t ini[MAX_PATH + 16], value[32];
	HistoryPath(ini);
	GetPrivateProfileStringW(v->markKey, L"Last", L"", value, 32, ini);
	wchar_t* rest = value;
	int page = (int)wcstol(value, &rest, 10) - 1;
	if (page < 0 || page >= PageCount(v))
		return;
	int offset = *rest == L',' ? (int)wcstol(rest + 1, NULL, 10) : 0;
	offset = std::max(-1000, std::min(offset, 10000));

	const RECT& r = v->rects[page];
	if (v->Paged())
		GoToPage(v, page);
	else
		ScrollTo(v, v->x, r.top + MulDiv(offset, r.bottom - r.top, 10000));
}

static void ResetFile(Viewer* v, const wchar_t* path)
{
	v->restorePending = true;
	AskSearchPlugin(v, path);
	v->back.clear();
	v->hover = -1;
	const wchar_t* name = wcsrchr(path, L'\\');
	name = name ? name + 1 : path;
	wcsncpy(v->fileName, name, MAX_PATH - 1);
	v->fileName[MAX_PATH - 1] = 0;
	size_t length = std::min((size_t)(name - path), (size_t)MAX_PATH - 1);
	wmemcpy(v->folder, path, length);
	v->folder[length] = 0;

	WIN32_FILE_ATTRIBUTE_DATA data = {};
	GetFileAttributesExW(path, GetFileExInfoStandard, &data);

	wchar_t lower[MAX_PATH];
	wcscpy(lower, v->fileName);
	CharLowerW(lower);
	unsigned long long hash = 1469598103934665603ULL;	// FNV-1a
	for (const wchar_t* p = lower; *p; ++p)
		hash = (hash ^ *p) * 1099511628211ULL;
	hash = (hash ^ data.nFileSizeLow) * 1099511628211ULL;
	hash = (hash ^ data.nFileSizeHigh) * 1099511628211ULL;
	swprintf(v->markKey, 20, L"%016llx", hash);

	LoadMarks(v);
	TreeView_DeleteAllItems(v->tree);
	v->treeFilled = false;
	v->outlineCount = 0;
	v->current = 0;
	v->shownSerial = 0;
	ShowWindow(v->find, SW_HIDE);
}

//////////////////////////////////////////////////////////////////////////////
// Sidebar

static bool HasContents(Viewer* v)
{
	return v->outlineCount > 0 || !v->marks.empty();
}

// There is something to show and room for it
static bool CanSidebar(Viewer* v)
{
	RECT r;
	GetClientRect(v->frame, &r);
	return HasContents(v) && r.right >= v->S(500);
}

static bool SidebarShown(Viewer* v)
{
	return v->sidebar && v->treeFilled && CanSidebar(v);
}

static void Arrange(Viewer* v)
{
	RECT r;
	GetClientRect(v->frame, &r);
	int h = std::max((int)r.bottom - BarHeight(v), 0);
	int side = SidebarShown(v) ? std::min(v->S(v->sideWidth), (int)r.right / 2) : 0;
	ShowWindow(v->tree, side ? SW_SHOWNA : SW_HIDE);
	MoveWindow(v->tree, 0, BarHeight(v), side, h, TRUE);
	MoveWindow(v->view, side, BarHeight(v), std::max((int)r.right - side, 0), h, TRUE);
	InvalidateRect(v->frame, NULL, FALSE);
}

static HTREEITEM InsertItem(HWND tree, HTREEITEM parent, const wchar_t* text, LPARAM param)
{
	TVINSERTSTRUCTW in = {};
	in.hParent = parent;
	in.hInsertAfter = TVI_LAST;
	in.item.mask = TVIF_TEXT | TVIF_PARAM;
	in.item.pszText = (wchar_t*)text;
	in.item.lParam = param;
	return (HTREEITEM)SendMessageW(tree, TVM_INSERTITEMW, 0, (LPARAM)&in);
}

static void FillTree(Viewer* v)
{
	vector<OutlineItem> outline;
	if (v->doc)
	{
		EnterCriticalSection(&v->doc->cs);
		outline = v->doc->outline;
		LeaveCriticalSection(&v->doc->cs);
	}
	v->outlineCount = (int)outline.size();

	SendMessageW(v->tree, WM_SETREDRAW, FALSE, 0);
	TreeView_DeleteAllItems(v->tree);

	if (!v->marks.empty())
	{
		HTREEITEM root = InsertItem(v->tree, TVI_ROOT, T(L"★ Мої закладки", L"★ Мои закладки", L"★ My bookmarks"), -1);
		for (size_t i = 0; i < v->marks.size(); ++i)
		{
			// name the bookmark after the chapter it is in
			const OutlineItem* chapter = NULL;
			for (size_t k = 0; k < outline.size(); ++k)
				if (outline[k].page >= 0 && outline[k].page <= v->marks[i]
						&& (!chapter || outline[k].page >= chapter->page))
					chapter = &outline[k];
			wchar_t text[300];
			swprintf(text, 300, L"%ls %d%ls%.200ls", T(L"Стор.", L"Стр.", L"Page"), v->marks[i] + 1,
				chapter ? L" — " : L"", chapter ? chapter->title.c_str() : L"");
			InsertItem(v->tree, root, text, MARK_FLAG | v->marks[i]);
		}
		TreeView_Expand(v->tree, root, TVE_EXPAND);
	}

	vector<HTREEITEM> parents;
	for (size_t i = 0; i < outline.size(); ++i)
	{
		parents.resize(std::min(parents.size(), (size_t)outline[i].depth));
		HTREEITEM item = InsertItem(v->tree, parents.empty() ? TVI_ROOT : parents.back(),
			outline[i].title.c_str(), outline[i].page);
		parents.push_back(item);
	}
	// open the top level of a small outline
	if (outline.size() < 40)
		for (HTREEITEM item = TreeView_GetRoot(v->tree); item; item = TreeView_GetNextSibling(v->tree, item))
			TreeView_Expand(v->tree, item, TVE_EXPAND);

	SendMessageW(v->tree, WM_SETREDRAW, TRUE, 0);
	InvalidateRect(v->tree, NULL, TRUE);
}

static int SelectedMark(Viewer* v)
{
	HTREEITEM item = SidebarShown(v) ? TreeView_GetSelection(v->tree) : NULL;
	if (!item)
		return -1;
	TVITEMW tv = {};
	tv.mask = TVIF_PARAM;
	tv.hItem = item;
	SendMessageW(v->tree, TVM_GETITEMW, 0, (LPARAM)&tv);
	return tv.lParam >= 0 && (tv.lParam & MARK_FLAG) ? (int)(tv.lParam & ~MARK_FLAG) : -1;
}

static void AddMark(Viewer* v)
{
	if (PageCount(v) == 0)
		return;
	int page = CurrentPage(v);
	if (std::find(v->marks.begin(), v->marks.end(), page) == v->marks.end())
	{
		v->marks.push_back(page);
		std::sort(v->marks.begin(), v->marks.end());
		SaveMarks(v);
	}
	v->treeFilled = true;
	v->sidebar = true;
	FillTree(v);
	Arrange(v);
}

static void DeleteMark(Viewer* v)
{
	int page = SelectedMark(v);
	vector<int>::iterator it = std::find(v->marks.begin(), v->marks.end(), page);
	if (page < 0 || it == v->marks.end())
		return;
	v->marks.erase(it);
	SaveMarks(v);
	FillTree(v);
	Arrange(v);
	if (!SidebarShown(v))
		SetFocus(v->view);
}

static void GoToItem(Viewer* v, LPARAM param)
{
	if (param >= 0)
		GoToPage(v, (int)(param & ~MARK_FLAG));
}

static LRESULT OnTreeNotify(Viewer* v, NMHDR* hdr)
{
	if (hdr->hwndFrom != v->tree)
		return 0;
	if (hdr->code == TVN_SELCHANGEDW)
	{
		NMTREEVIEWW* nm = (NMTREEVIEWW*)hdr;
		if (nm->action != TVC_UNKNOWN)
			GoToItem(v, nm->itemNew.lParam);
	}
	else if (hdr->code == NM_CLICK)
	{
		// a click on the already selected item returns to its page
		TVHITTESTINFO hit = {};
		GetCursorPos(&hit.pt);
		ScreenToClient(v->tree, &hit.pt);
		HTREEITEM item = TreeView_HitTest(v->tree, &hit);
		if (item && (hit.flags & TVHT_ONITEM) && item == TreeView_GetSelection(v->tree))
		{
			TVITEMW tv = {};
			tv.mask = TVIF_PARAM;
			tv.hItem = item;
			SendMessageW(v->tree, TVM_GETITEMW, 0, (LPARAM)&tv);
			GoToItem(v, tv.lParam);
		}
	}
	return 0;
}

static LRESULT CALLBACK TreeProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data)
{
	Viewer* v = (Viewer*)data;
	if (msg == WM_KEYDOWN)
	{
		if (wp == VK_DELETE)
		{
			DeleteMark(v);
			return 0;
		}
		if (wp == VK_ESCAPE)
		{
			PostMessageW(GetParent(v->frame), msg, wp, lp);
			return 0;
		}
		if (GetKeyState(VK_CONTROL) < 0 && (wp == 'F' || wp == 'D' || wp == 'G'))
		{
			Command(v, wp == 'F' ? CMD_FIND : wp == 'D' ? CMD_ADDMARK : CMD_GOTO);
			return 0;
		}
	}
	return DefSubclassProc(wnd, msg, wp, lp);
}

//////////////////////////////////////////////////////////////////////////////
// Search

static void ShowFind(Viewer* v)
{
	if (PageCount(v) == 0)
		return;
	ShowWindow(v->find, SW_SHOW);
	InvalidateRect(v->frame, NULL, FALSE);
	UpdateWindow(v->frame);	// places the edit in the bar
	SetFocus(v->find);
	SendMessageW(v->find, EM_SETSEL, 0, -1);
}

static void CloseFind(Viewer* v)
{
	ShowWindow(v->find, SW_HIDE);
	if (v->doc)
	{
		EnterCriticalSection(&v->doc->cs);
		v->doc->search.state = SEARCH_IDLE;
		v->doc->search.matches.clear();
		v->doc->search.needle.clear();
		++v->doc->search.serial;
		LeaveCriticalSection(&v->doc->cs);
	}
	InvalidateRect(v->view, NULL, FALSE);
	InvalidateRect(v->frame, NULL, FALSE);
}

// A part of the page as a rectangle of the page on screen (r)
static RECT PartOnPage(Viewer* v, int page, const PartRect& part, int orientation, const RECT& r)
{
	PartRect p = Rotated(part, orientation + v->Rot(page));
	int w = r.right - r.left, h = r.bottom - r.top;
	RECT out = { r.left + (int)(p.l * w), r.top + (int)(p.t * h),
		r.left + (int)(p.r * w + 0.999f), r.top + (int)(p.b * h + 0.999f) };
	return out;
}

// Called with doc->cs held
static void PaintMatches(Viewer* v, HDC dc, int page, const RECT& r)
{
	const Search& s = v->doc->search;
	if (s.state != SEARCH_FOUND || s.page != page)
		return;

	HDC src = CreateCompatibleDC(dc);
	HBITMAP pixel = CreateCompatibleBitmap(dc, 1, 1);
	HGDIOBJ old = SelectObject(src, pixel);
	for (size_t i = 0; i < s.matches.size(); ++i)
	{
		bool current = (int)i == v->current;
		SetPixel(src, 0, 0, current ? RGB(255, 140, 0) : RGB(255, 230, 0));
		BLENDFUNCTION blend = { AC_SRC_OVER, 0, (BYTE)(current ? 120 : 80), 0 };
		for (size_t k = 0; k < s.matches[i].rects.size(); ++k)
		{
			RECT m = PartOnPage(v, page, s.matches[i].rects[k], s.orientation, r);
			AlphaBlend(dc, m.left, m.top, m.right - m.left, m.bottom - m.top, src, 0, 0, 1, 1, blend);
		}
	}
	SelectObject(src, old);
	DeleteObject(pixel);
	DeleteDC(src);
}

static void ScrollToMatch(Viewer* v)
{
	RECT match = {};
	bool have = false;
	int page = -1;
	EnterCriticalSection(&v->doc->cs);
	const Search& s = v->doc->search;
	if (s.state == SEARCH_FOUND && v->current >= 0 && v->current < (int)s.matches.size()
			&& s.page < PageCount(v))
	{
		page = s.page;
		if (!s.matches[v->current].rects.empty())
		{
			match = PartOnPage(v, page, s.matches[v->current].rects[0], s.orientation, v->rects[page]);
			have = true;
		}
	}
	LeaveCriticalSection(&v->doc->cs);

	if (have)
	{
		int x = v->x;
		if (match.left < v->x || match.right > v->x + v->cw)
			x = match.left - v->cw / 4;
		ScrollTo(v, x, match.top - v->ch / 3);
	}
	else if (page >= 0)
		GoToPage(v, page);
}

static void RequestSearch(Viewer* v, int page, bool backwards)
{
	EnterCriticalSection(&v->doc->cs);
	Search& s = v->doc->search;
	int count = (int)v->doc->pages.size();
	s.backwards = backwards;
	s.page = count ? ((page % count) + count) % count : 0;
	s.left = count;
	s.anyText = false;
	s.matches.clear();
	s.state = count && !s.needle.empty() ? SEARCH_RUNNING : SEARCH_IDLE;
	++s.serial;
	LeaveCriticalSection(&v->doc->cs);
	SetEvent(v->doc->wake);
	InvalidateRect(v->view, NULL, FALSE);
	InvalidateRect(v->frame, NULL, FALSE);
}

// The text as the pages are compared with it: single spaces, folded unless matchCase
static std::wstring NeedleOf(const wchar_t* text, bool matchCase)
{
	std::wstring needle;
	for (const wchar_t* p = text; *p; ++p)
	{
		if (*p > L' ')
			needle += *p;
		else if (!needle.empty() && needle[needle.size() - 1] != L' ')
			needle += L' ';
	}
	if (!needle.empty() && needle[needle.size() - 1] == L' ')
		needle.resize(needle.size() - 1);
	if (!matchCase)
		FoldText(needle);
	return needle;
}

static void StartSearch(Viewer* v, const wchar_t* text, bool matchCase, bool wholeWords,
	bool backwards, bool fromCurrent)
{
	if (!v->doc || PageCount(v) == 0)
		return;

	std::wstring needle = NeedleOf(text, matchCase);
	if (needle.empty())
		return;

	EnterCriticalSection(&v->doc->cs);
	Search& s = v->doc->search;
	bool same = s.needle == needle && s.matchCase == matchCase && s.wholeWords == wholeWords;
	int state = s.state, found = s.page, count = (int)s.matches.size();
	s.needle = needle;
	s.matchCase = matchCase;
	s.wholeWords = wholeWords;
	LeaveCriticalSection(&v->doc->cs);

	if (same && state == SEARCH_RUNNING)
		return;

	if (same && state == SEARCH_FOUND && !fromCurrent)
	{
		// the next match on the same page, then further pages
		int next = v->current + (backwards ? -1 : 1);
		if (next >= 0 && next < count)
		{
			v->current = next;
			ScrollToMatch(v);
			InvalidateRect(v->view, NULL, FALSE);
			InvalidateRect(v->frame, NULL, FALSE);
		}
		else
		{
			v->current = backwards ? -1 : 0;	// -1: the last one
			RequestSearch(v, found + (backwards ? -1 : 1), backwards);
		}
		return;
	}

	v->current = backwards ? -1 : 0;
	RequestSearch(v, CurrentPage(v), backwards);
}

// The found page of a GrepFS result: go there and mark the searched text on it. The search stays on that page,
// so a text this viewer does not find there (a word hyphenated at a line end) does not lead away
static void ShowHit(Viewer* v)
{
	int page = v->hitPage - 1;
	GoToPage(v, page);
	bool matchCase = (v->hitFlags & 1) != 0;
	std::wstring needle = NeedleOf(v->hitText.c_str(), matchCase);
	if (needle.empty())
		return;
	ShowWindow(v->find, SW_SHOW);
	SetWindowTextW(v->find, v->hitText.c_str());
	v->current = 0;
	EnterCriticalSection(&v->doc->cs);
	Search& s = v->doc->search;
	s.needle = needle;
	s.matchCase = matchCase;
	s.wholeWords = (v->hitFlags & 2) != 0;
	s.backwards = s.anyText = false;
	s.page = page;
	s.left = 1;
	s.matches.clear();
	s.state = SEARCH_RUNNING;
	++s.serial;
	LeaveCriticalSection(&v->doc->cs);
	SetEvent(v->doc->wake);
	InvalidateRect(v->view, NULL, FALSE);
	InvalidateRect(v->frame, NULL, FALSE);
}

// Next / previous match of the text in the search box
static void FindStep(Viewer* v, bool backwards)
{
	wchar_t text[256];
	GetWindowTextW(v->find, text, 256);
	if (!text[0])
	{
		ShowFind(v);
		return;
	}
	ShowWindow(v->find, SW_SHOW);
	StartSearch(v, text, false, false, backwards, false);
}

static void SearchStatus(Viewer* v, wchar_t* out, int size)
{
	out[0] = 0;
	if (!v->doc)
		return;
	EnterCriticalSection(&v->doc->cs);
	const Search& s = v->doc->search;
	switch (s.state)
	{
	case SEARCH_RUNNING:
		swprintf(out, size, L"%ls %d…", T(L"Шукаю, стор.", L"Ищу, стр.", L"Searching page"), s.page + 1);
		break;
	case SEARCH_FOUND:
		swprintf(out, size, L"%d / %d %ls", v->current + 1, (int)s.matches.size(),
			T(L"на сторінці · Enter — далі", L"на странице · Enter — дальше", L"on the page · Enter for next"));
		break;
	case SEARCH_NOTFOUND:
		swprintf(out, size, L"%ls", T(L"Не знайдено", L"Не найдено", L"Not found"));
		break;
	case SEARCH_NOTEXT:
		swprintf(out, size, L"%ls", T(L"У книжці немає текстового шару", L"В книге нет текстового слоя",
			L"The book has no text layer"));
		break;
	}
	LeaveCriticalSection(&v->doc->cs);
}

// The worker has something new: the contents or a search result
static void OnUpdate(Viewer* v)
{
	EnterCriticalSection(&v->doc->cs);
	bool ready = v->doc->state == STATE_READY;
	bool outline = !v->doc->outline.empty();
	bool outlineNew = (int)v->doc->outline.size() != v->outlineCount;
	int state = v->doc->search.state;
	LONG serial = v->doc->search.serial;
	int matches = (int)v->doc->search.matches.size();
	LeaveCriticalSection(&v->doc->cs);

	if (ready && (outlineNew || (!v->treeFilled && !v->marks.empty())))
	{
		v->treeFilled = outline || !v->marks.empty();
		FillTree(v);
		Arrange(v);
	}

	if (state == SEARCH_FOUND && v->shownSerial != serial)
	{
		v->shownSerial = serial;
		if (v->current < 0 || v->current >= matches)
			v->current = matches - 1;
		ScrollToMatch(v);
	}
	if (state != SEARCH_IDLE)
		InvalidateRect(v->frame, NULL, FALSE);
}

static LRESULT CALLBACK FindProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data)
{
	Viewer* v = (Viewer*)data;
	switch (msg)
	{
	case WM_GETDLGCODE:
		return DLGC_WANTALLKEYS;
	case WM_KEYDOWN:
		if (wp == VK_RETURN || wp == VK_F3)
		{
			FindStep(v, GetKeyState(VK_SHIFT) < 0);
			return 0;
		}
		if (wp == VK_ESCAPE)
		{
			SetFocus(v->view);
			CloseFind(v);
			return 0;
		}
		break;
	case WM_CHAR:
		if (wp == VK_RETURN || wp == VK_ESCAPE)
			return 0;
		break;
	}
	return DefSubclassProc(wnd, msg, wp, lp);
}

static void CreateSideAndFind(Viewer* v)
{
	v->tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | WS_BORDER | TVS_HASLINES | TVS_HASBUTTONS
		| TVS_LINESATROOT | TVS_SHOWSELALWAYS, 0, 0, 0, 0, v->frame, NULL, g_inst, NULL);
	SendMessageW(v->tree, WM_SETFONT, (WPARAM)v->font, FALSE);
	SetWindowSubclass(v->tree, TreeProc, 1, (DWORD_PTR)v);

	v->find = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | ES_AUTOHSCROLL,
		0, 0, 10, 10, v->frame, NULL, g_inst, NULL);
	SendMessageW(v->find, WM_SETFONT, (WPARAM)v->font, FALSE);
	SetWindowSubclass(v->find, FindProc, 1, (DWORD_PTR)v);
}
