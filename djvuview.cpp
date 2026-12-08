// DjVuView - DjVu Lister plugin for Total Commander.
// Copyright (C) 2026 sergiokapone
// Decoder (libdjvu) and Scaling.cpp come from WinDjView by Andrew Zhezherun,
// the rendering logic follows its RenderThread.cpp / DjVuSource.cpp.
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2 or later
// (see COPYING).
//
// Threads: libdjvu is touched only by the worker thread of a document. The
// window thread reads page sizes and ready bitmaps under Doc::cs.

#include "stdafx.h"
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <commdlg.h>
#include <objidl.h>
#include <algorithm>
using std::min;		// gdiplus.h expects them (NOMINMAX)
using std::max;
#include <gdiplus.h>
#include <uxtheme.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <vector>
#include <map>
#include <algorithm>

#include "Scaling.h"
#include "libdjvu/DjVuDocument.h"
#include "libdjvu/DjVuImage.h"
#include "libdjvu/DjVuInfo.h"
#include "libdjvu/DataPool.h"
#include "libdjvu/IFFByteStream.h"
#include "libdjvu/GURL.h"
#include "libdjvu/GThreads.h"
#include "libdjvu/GException.h"

using std::vector;

#include "dv_text.h"

#define FRAME_CLASS L"DjVuViewTCFrame"
#define VIEW_CLASS  L"DjVuViewTCView"

#define WM_APP_UPDATE (WM_APP + 1)

#define LISTPLUGIN_OK    0
#define LISTPLUGIN_ERROR 1

typedef struct {
	int size;
	DWORD PluginInterfaceVersionLow;
	DWORD PluginInterfaceVersionHi;
	char DefaultIniName[MAX_PATH];
} ListDefaultParamStruct;

static HINSTANCE g_inst;
static CRITICAL_SECTION g_djvuLock;	// one libdjvu operation at a time

//////////////////////////////////////////////////////////////////////////////
// Settings, language, theme

enum { ZOOM_CUSTOM = 0, ZOOM_WIDTH = 1, ZOOM_PAGE = 2, ZOOM_HEIGHT = 3 };
enum { LANG_UK, LANG_RU, LANG_EN };

static wchar_t g_ini[MAX_PATH];
static int g_lang = LANG_EN;
static bool g_dark = false;

static const wchar_t* T(const wchar_t* uk, const wchar_t* ru, const wchar_t* en)
{
	return g_lang == LANG_UK ? uk : g_lang == LANG_RU ? ru : en;
}

static void IniPath()
{
	GetModuleFileNameW(g_inst, g_ini, MAX_PATH - 4);
	wchar_t* dot = wcsrchr(g_ini, L'.');
	if (dot)
		wcscpy(dot, L".ini");
}

static void TcIniPath(wchar_t* out)
{
	wchar_t env[MAX_PATH];
	out[0] = 0;
	DWORD n = GetEnvironmentVariableW(L"COMMANDER_INI", env, MAX_PATH);
	if (n && n < MAX_PATH)
		wcscpy(out, env);
}

static void LoadEnvironment()
{
	wchar_t tc[MAX_PATH], v[MAX_PATH];
	TcIniPath(tc);

	GetPrivateProfileStringW(L"DjVuView", L"Language", L"auto", v, MAX_PATH, g_ini);
	if (!_wcsicmp(v, L"auto") && tc[0])
		GetPrivateProfileStringW(L"Configuration", L"LanguageIni", L"", v, MAX_PATH, tc);
	_wcsupr(v);
	g_lang = (wcsstr(v, L"UKR") || !wcscmp(v, L"UK")) ? LANG_UK
		: (wcsstr(v, L"RUS") || !wcscmp(v, L"RU")) ? LANG_RU : LANG_EN;

	GetPrivateProfileStringW(L"DjVuView", L"Theme", L"auto", v, MAX_PATH, g_ini);
	if (!_wcsicmp(v, L"dark"))
		g_dark = true;
	else if (!_wcsicmp(v, L"light"))
		g_dark = false;
	else
	{
		int dm = tc[0] ? GetPrivateProfileIntW(L"Configuration", L"DarkMode", 0, tc) : 0;
		g_dark = dm == 1;
		if (dm == 2)
		{
			DWORD light = 1, size = sizeof(light);
			HKEY key;
			if (RegOpenKeyExW(HKEY_CURRENT_USER,
					L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
					0, KEY_READ, &key) == ERROR_SUCCESS)
			{
				RegQueryValueExW(key, L"AppsUseLightTheme", NULL, NULL, (BYTE*)&light, &size);
				RegCloseKey(key);
			}
			g_dark = light == 0;
		}
	}
}

static void SaveInt(const wchar_t* key, int value)
{
	wchar_t v[16];
	swprintf(v, 16, L"%d", value);
	WritePrivateProfileStringW(L"DjVuView", key, v, g_ini);
}

//////////////////////////////////////////////////////////////////////////////
// Document: shared between the window and the worker thread

struct PageSize
{
	int w, h, dpi;
	bool known;
};

struct RenderKey
{
	int page, w, h, rotate;
	bool invert;

	bool operator==(const RenderKey& k) const
	{
		return page == k.page && w == k.w && h == k.h && rotate == k.rotate && invert == k.invert;
	}
};

struct CacheItem
{
	RenderKey key;
	HBITMAP bitmap;		// NULL = the page could not be rendered
	int w, h;
	DWORD used;
};

enum { STATE_OPENING, STATE_READY, STATE_FAILED };

enum { SEARCH_IDLE, SEARCH_RUNNING, SEARCH_FOUND, SEARCH_NOTFOUND, SEARCH_NOTEXT };

struct Search
{
	int state;
	LONG serial;		// changes with every request
	std::wstring needle;
	bool matchCase, wholeWords, backwards;
	int page;		// being searched, or where the matches are
	int left;		// pages still to look at
	bool anyText;
	vector<Match> matches;
	int orientation;

	Search() : state(SEARCH_IDLE), serial(0), matchCase(false), wholeWords(false),
		backwards(false), page(0), left(0), anyText(false), orientation(0) {}
};

// A part of a page to be copied as a picture, in the original resolution
struct Clip
{
	bool pending;
	int page, rotate;
	PartRect part;		// of the page as shown
	HBITMAP bitmap;		// the result, taken over by the window
	int dpi;
	bool failed;
	std::wstring file;	// PNG to write; empty = clipboard

	Clip() : pending(false), page(0), rotate(0), bitmap(NULL), dpi(0), failed(false) {}
};

// A quarter turn counterclockwise n times: (x, y) -> (y, 1 - x)
static PartRect Rotated(PartRect p, int n)
{
	for (n &= 3; n > 0; --n)
	{
		PartRect q = { p.t, 1 - p.r, p.b, 1 - p.l };
		p = q;
	}
	return p;
}

struct Doc
{
	LONG refs;
	CRITICAL_SECTION cs;
	HANDLE wake, thread;
	volatile LONG quit;
	HWND notify;
	wchar_t path[1024];

	// guarded by cs
	int state;
	vector<PageSize> pages;
	vector<RenderKey> wanted;	// most important first
	vector<CacheItem> cache;
	DWORD clock;
	vector<OutlineItem> outline;
	Search search;
	vector<int> textWanted;		// pages whose words are needed for selection
	std::map<int, PageText> texts;
	Clip clip;

	Doc() : refs(2), thread(NULL), quit(0), notify(NULL), state(STATE_OPENING), clock(0)
	{
		path[0] = 0;
		InitializeCriticalSection(&cs);
		wake = CreateEventW(NULL, FALSE, FALSE, NULL);
	}
	~Doc()
	{
		for (size_t i = 0; i < cache.size(); ++i)
			if (cache[i].bitmap)
				DeleteObject(cache[i].bitmap);
		if (clip.bitmap)
			DeleteObject(clip.bitmap);
		CloseHandle(wake);
		DeleteCriticalSection(&cs);
	}
	void Release()
	{
		if (InterlockedDecrement(&refs) == 0)
			delete this;
	}
	CacheItem* Find(const RenderKey& key)
	{
		for (size_t i = 0; i < cache.size(); ++i)
			if (cache[i].key == key)
				return &cache[i];
		return NULL;
	}
};

static void Notify(Doc* doc)
{
	if (!doc->quit)
		PostMessageW(doc->notify, WM_APP_UPDATE, 0, (LPARAM)doc);
}

// Page size from the INFO chunk, without decoding the page (as in DjVuSource).
static PageSize ReadPageSize(DjVuDocument* djvu, int page)
{
	PageSize size = { 2550, 3300, 300, true };
	try
	{
		GURL url = djvu->page_to_url(page);
		GP<DataPool> pool = djvu->request_data(NULL, url);
		GP<ByteStream> stream = pool->get_stream();
		GP<IFFByteStream> iff = IFFByteStream::create(stream);

		GUTF8String id;
		if (!iff->get_chunk(id))
			return size;

		while (iff->get_chunk(id) != 0)
		{
			GP<ByteStream> chunk = iff->get_bytestream();
			if (id == "INFO")
			{
				GP<DjVuInfo> info = DjVuInfo::create();
				info->decode(*chunk);
				if (info->width > 0 && info->height > 0)
				{
					size.w = info->width;
					size.h = info->height;
					size.dpi = info->dpi > 0 ? info->dpi : 300;
					if (info->orientation & 1)
						std::swap(size.w, size.h);
				}
				break;
			}
			if (id == "PM44" || id == "BM44")
			{
				unsigned char head[8];
				if (chunk->readall(head, 8) == 8)
				{
					int w = (head[4] << 8) | head[5];
					int h = (head[6] << 8) | head[7];
					if (w > 0 && h > 0)
					{
						size.w = w;
						size.h = h;
						size.dpi = 100;
					}
				}
				break;
			}
			iff->seek_close_chunk();
		}
	}
	catch (...)
	{
	}
	return size;
}

static HBITMAP CreateBitmap24(int w, int h, BYTE** bits, int* stride)
{
	BITMAPINFO bmi = {};
	bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bmi.bmiHeader.biWidth = w;
	bmi.bmiHeader.biHeight = h;	// bottom-up, like GPixmap and GBitmap
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 24;
	bmi.bmiHeader.biCompression = BI_RGB;
	*stride = (w * 3 + 3) & ~3;
	return CreateDIBSection(NULL, &bmi, DIB_RGB_COLORS, (void**)bits, NULL, 0);
}

static HBITMAP ToBitmap(const GP<GPixmap>& pm, const GP<GBitmap>& bm, bool invert, int* outW, int* outH)
{
	int w = pm != NULL ? pm->columns() : bm->columns();
	int h = pm != NULL ? pm->rows() : bm->rows();
	BYTE* bits;
	int stride;
	HBITMAP bitmap = CreateBitmap24(w, h, &bits, &stride);
	if (!bitmap)
		return NULL;

	BYTE flip = invert ? 0xff : 0;
	if (pm != NULL)
	{
		for (int y = 0; y < h; ++y)
		{
			BYTE* dst = bits + (size_t)y * stride;
			const BYTE* src = (const BYTE*)(*pm)[y];
			for (int x = 0; x < w * 3; ++x)
				dst[x] = src[x] ^ flip;
		}
	}
	else
	{
		// GBitmap: 0 is white, grays-1 is black
		int grays = bm->get_grays();
		BYTE lut[256];
		for (int i = 0; i < 256; ++i)
			lut[i] = (BYTE)(i < grays && grays > 1 ? 255 - i * 255 / (grays - 1) : 0) ^ flip;
		for (int y = 0; y < h; ++y)
		{
			BYTE* dst = bits + (size_t)y * stride;
			const unsigned char* src = (*bm)[y];
			for (int x = 0; x < w; ++x, dst += 3)
				dst[0] = dst[1] = dst[2] = lut[src[x]];
		}
	}

	*outW = w;
	*outH = h;
	return bitmap;
}

static HBITMAP RenderImage(const GP<DjVuImage>& image, const RenderKey& key, int* outW, int* outH)
{
	GP<DjVuInfo> info = image->get_info();
	if (info == NULL || info->width <= 0 || info->height <= 0)
		return NULL;

	int total = (key.rotate + info->orientation) % 4;
	int sw = key.w, sh = key.h;
	if (total & 1)
		std::swap(sw, sh);
	int iw = info->width, ih = info->height;

	// Strong reduction of a black-and-white page: render in full resolution and
	// shrink with pnmscale, text stays readable (WinDjView does the same).
	bool color = image->get_bg44() != NULL || image->get_bgpm() != NULL || image->get_fgpm() != NULL;
	bool pnm = !color && sw >= 100 && sh >= 100 && sw < iw / 2 && sh < ih / 2
		&& (double)iw * ih < 80e6;
	for (int r = 1; pnm && r <= 15; ++r)
		if (sw * r > iw - r && sw * r < iw + r && sh * r > ih - r && sh * r < ih + r)
			pnm = false;

	GRect rect(0, 0, pnm ? iw : sw, pnm ? ih : sh);

	GP<GPixmap> pm = image->get_pixmap(rect, rect);
	GP<GBitmap> bm;
	if (pm == NULL)
		bm = image->get_bitmap(rect, rect, 4);

	if (pm != NULL)
	{
		if (total != 0)
			pm = pm->rotate(total);
		if (pnm)
			pm = RescalePnm(pm, key.w, key.h);
	}
	else if (bm != NULL)
	{
		if (total != 0)
			bm = bm->rotate(total);
		if (pnm)
			bm = RescalePnm(bm, key.w, key.h);
	}
	else
		return NULL;

	return ToBitmap(pm, bm, key.invert, outW, outH);
}

// The part of a page in the resolution of the scan
static HBITMAP RenderPart(const GP<DjVuImage>& image, const PartRect& shown, int rotate, int* outW, int* outH)
{
	GP<DjVuInfo> info = image->get_info();
	if (info == NULL || info->width <= 0 || info->height <= 0)
		return NULL;

	int total = (rotate + info->orientation) % 4;
	PartRect p = Rotated(shown, 4 - total);
	int iw = info->width, ih = info->height;
	double area = (double)(p.r - p.l) * iw * (p.b - p.t) * ih;
	if (area > 30e6)
	{
		double f = sqrt(30e6 / area);
		iw = (int)(iw * f);
		ih = (int)(ih * f);
	}

	int x0 = std::max(0, (int)(p.l * iw)), x1 = std::min(iw, (int)(p.r * iw + 0.999f));
	int y0 = std::max(0, (int)(p.t * ih)), y1 = std::min(ih, (int)(p.b * ih + 0.999f));
	if (x1 <= x0 || y1 <= y0)
		return NULL;
	GRect all(0, 0, iw, ih);
	GRect rect(x0, ih - y1, x1 - x0, y1 - y0);	// GRect counts from the bottom

	GP<GPixmap> pm = image->get_pixmap(rect, all);
	GP<GBitmap> bm;
	if (pm == NULL)
		bm = image->get_bitmap(rect, all, 4);
	if (pm != NULL && total != 0)
		pm = pm->rotate(total);
	if (pm == NULL && bm != NULL && total != 0)
		bm = bm->rotate(total);
	if (pm == NULL && bm == NULL)
		return NULL;
	return ToBitmap(pm, bm, false, outW, outH);
}

struct Decoded
{
	int page;
	GP<DjVuImage> image;
};

static void StoreResult(Doc* doc, const RenderKey& key, HBITMAP bitmap, int w, int h)
{
	EnterCriticalSection(&doc->cs);

	CacheItem item = { key, bitmap, w, h, ++doc->clock };
	doc->cache.push_back(item);

	// Keep what is wanted now, drop the least recently used of the rest
	for (;;)
	{
		size_t bytes = 0;
		int oldest = -1;
		for (size_t i = 0; i < doc->cache.size(); ++i)
		{
			const CacheItem& c = doc->cache[i];
			bytes += (size_t)c.w * c.h * 3;
			if (std::find(doc->wanted.begin(), doc->wanted.end(), c.key) == doc->wanted.end()
					&& (oldest < 0 || c.used < doc->cache[oldest].used))
				oldest = (int)i;
		}
		if (oldest < 0 || (bytes <= 160 * 1024 * 1024 && doc->cache.size() <= 40))
			break;
		if (doc->cache[oldest].bitmap)
			DeleteObject(doc->cache[oldest].bitmap);
		doc->cache.erase(doc->cache.begin() + oldest);
	}

	LeaveCriticalSection(&doc->cs);
}

static void Work(Doc* doc)
{
	GP<DjVuDocument> djvu;
	vector<Decoded> decoded;
	int count = 0, nextSize = 0;

	EnterCriticalSection(&g_djvuLock);
	try
	{
		char utf8[4096];
		WideCharToMultiByte(CP_UTF8, 0, doc->path, -1, utf8, sizeof(utf8), NULL, NULL);
		djvu = DjVuDocument::create(GURL::Filename::UTF8(utf8));
		djvu->wait_get_pages_num();
		count = djvu->get_pages_num();
	}
	catch (...)
	{
		count = 0;
	}
	PageSize first = { 2550, 3300, 300, false };
	vector<OutlineItem> outline;
	if (count > 0)
	{
		first = ReadPageSize(djvu, 0);
		ReadOutline(djvu, outline);
	}
	LeaveCriticalSection(&g_djvuLock);

	EnterCriticalSection(&doc->cs);
	if (count > 0)
	{
		PageSize guess = first;
		guess.known = false;
		doc->pages.assign(count, guess);
		doc->pages[0] = first;
		doc->outline.swap(outline);
		doc->state = STATE_READY;
		nextSize = 1;
	}
	else
		doc->state = STATE_FAILED;
	LeaveCriticalSection(&doc->cs);
	Notify(doc);

	DWORD lastNotify = GetTickCount();
	while (!doc->quit)
	{
		// 0. a picture to be copied
		Clip clip;
		EnterCriticalSection(&doc->cs);
		if (doc->clip.pending)
		{
			clip = doc->clip;
			doc->clip.pending = false;
		}
		LeaveCriticalSection(&doc->cs);

		if (clip.pending && clip.page >= 0 && clip.page < count)
		{
			HBITMAP bitmap = NULL;
			int w = 0, h = 0, dpi = 0;
			EnterCriticalSection(&g_djvuLock);
			try
			{
				GP<DjVuImage> image = djvu->get_page(clip.page);
				if (image != NULL)
				{
					if (THREADMODEL != NOTHREADS)
						image->wait_for_complete_decode();
					dpi = image->get_dpi();
					bitmap = RenderPart(image, clip.part, clip.rotate, &w, &h);
				}
			}
			catch (...)
			{
				bitmap = NULL;
			}
			LeaveCriticalSection(&g_djvuLock);

			EnterCriticalSection(&doc->cs);
			if (doc->clip.bitmap)
				DeleteObject(doc->clip.bitmap);
			doc->clip.bitmap = bitmap;
			doc->clip.dpi = dpi;
			doc->clip.failed = bitmap == NULL;
			LeaveCriticalSection(&doc->cs);
			Notify(doc);
			continue;
		}

		// 1. a page somebody is waiting for
		RenderKey key;
		bool have = false;
		EnterCriticalSection(&doc->cs);
		for (size_t i = 0; i < doc->wanted.size() && !have; ++i)
		{
			if (!doc->Find(doc->wanted[i]))
			{
				key = doc->wanted[i];
				have = true;
			}
		}
		LeaveCriticalSection(&doc->cs);

		if (have && count > 0 && key.page >= 0 && key.page < count)
		{
			HBITMAP bitmap = NULL;
			int w = 0, h = 0;

			EnterCriticalSection(&g_djvuLock);
			try
			{
				GP<DjVuImage> image;
				for (size_t i = 0; i < decoded.size(); ++i)
				{
					if (decoded[i].page == key.page)
					{
						image = decoded[i].image;
						break;
					}
				}
				if (image == NULL)
				{
					image = djvu->get_page(key.page);
					if (image != NULL)
					{
						if (THREADMODEL != NOTHREADS)
							image->wait_for_complete_decode();
						if (decoded.size() >= 4)
							decoded.erase(decoded.begin());
						Decoded d = { key.page, image };
						decoded.push_back(d);
					}
				}
				if (image != NULL && !doc->quit)
					bitmap = RenderImage(image, key, &w, &h);
			}
			catch (...)
			{
				// broken page or out of memory: show it as unreadable
				bitmap = NULL;
				decoded.clear();
			}
			LeaveCriticalSection(&g_djvuLock);

			if (doc->quit)
			{
				if (bitmap)
					DeleteObject(bitmap);
				break;
			}
			StoreResult(doc, key, bitmap, w, h);
			Notify(doc);
			continue;
		}

		// words of the visible pages
		int textPage = -1;
		EnterCriticalSection(&doc->cs);
		for (size_t i = 0; i < doc->textWanted.size() && textPage < 0; ++i)
			if (!doc->texts.count(doc->textWanted[i]))
				textPage = doc->textWanted[i];
		LeaveCriticalSection(&doc->cs);

		if (textPage >= 0 && textPage < count)
		{
			PageText text;
			text.orientation = 0;
			EnterCriticalSection(&g_djvuLock);
			try
			{
				ReadPageText(djvu, textPage, text);
			}
			catch (...)
			{
				text.words.clear();
			}
			try
			{
				ReadPageLinks(djvu, textPage, text.links);
			}
			catch (...)
			{
				text.links.clear();
			}
			LeaveCriticalSection(&g_djvuLock);

			EnterCriticalSection(&doc->cs);
			doc->texts[textPage] = text;
			LeaveCriticalSection(&doc->cs);
			Notify(doc);
			continue;
		}

		// 2. one page of a running search
		std::wstring needle;
		int searchPage = -1;
		LONG serial = 0;
		bool matchCase = false, wholeWords = false;
		EnterCriticalSection(&doc->cs);
		if (doc->search.state == SEARCH_RUNNING)
		{
			needle = doc->search.needle;
			searchPage = doc->search.page;
			serial = doc->search.serial;
			matchCase = doc->search.matchCase;
			wholeWords = doc->search.wholeWords;
		}
		LeaveCriticalSection(&doc->cs);

		if (searchPage >= 0 && searchPage < count)
		{
			vector<Match> matches;
			int orientation = 0;
			bool hasText = false;
			EnterCriticalSection(&g_djvuLock);
			try
			{
				hasText = SearchPage(djvu, searchPage, needle, matchCase, wholeWords, matches, &orientation);
			}
			catch (...)
			{
				matches.clear();
			}
			LeaveCriticalSection(&g_djvuLock);

			bool tell = false;
			EnterCriticalSection(&doc->cs);
			Search& s = doc->search;
			if (s.serial == serial && s.state == SEARCH_RUNNING)
			{
				s.anyText = s.anyText || hasText;
				if (!matches.empty())
				{
					s.matches.swap(matches);
					s.orientation = orientation;
					s.state = SEARCH_FOUND;
					tell = true;
				}
				else if (--s.left <= 0)
				{
					s.state = s.anyText ? SEARCH_NOTFOUND : SEARCH_NOTEXT;
					tell = true;
				}
				else
					s.page = (s.page + (s.backwards ? count - 1 : 1)) % count;
			}
			LeaveCriticalSection(&doc->cs);

			if (tell || GetTickCount() - lastNotify > 200)
			{
				Notify(doc);
				lastNotify = GetTickCount();
			}
			continue;
		}

		// 3. sizes of the remaining pages, a few at a time
		if (nextSize < count)
		{
			PageSize sizes[16];
			int n = std::min(16, count - nextSize);
			EnterCriticalSection(&g_djvuLock);
			for (int i = 0; i < n; ++i)
				sizes[i] = ReadPageSize(djvu, nextSize + i);
			LeaveCriticalSection(&g_djvuLock);

			EnterCriticalSection(&doc->cs);
			for (int i = 0; i < n; ++i)
				doc->pages[nextSize + i] = sizes[i];
			LeaveCriticalSection(&doc->cs);
			nextSize += n;

			if (nextSize >= count || GetTickCount() - lastNotify > 300)
			{
				Notify(doc);
				lastNotify = GetTickCount();
			}
			continue;
		}

		// 4. nothing to do: do not hold the file, so that it can be renamed or
		// deleted while it is shown (libdjvu reopens it when needed)
		EnterCriticalSection(&g_djvuLock);
		try
		{
			DataPool::close_all();
		}
		catch (...)
		{
		}
		LeaveCriticalSection(&g_djvuLock);
		WaitForSingleObject(doc->wake, INFINITE);
	}

	// Release the document and close the file, so it can be renamed or deleted
	EnterCriticalSection(&g_djvuLock);
	try
	{
		decoded.clear();
		djvu = NULL;
		DataPool::close_all();
	}
	catch (...)
	{
	}
	LeaveCriticalSection(&g_djvuLock);
}

static unsigned __stdcall WorkerProc(void* param)
{
	// keep the DLL loaded while the thread runs
	HMODULE self = NULL;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&WorkerProc, &self);

	Doc* doc = (Doc*)param;
	Work(doc);
	doc->Release();

	FreeLibraryAndExitThread(self, 0);
}

static Doc* OpenDoc(const wchar_t* path, HWND notify)
{
	Doc* doc = new Doc();
	doc->notify = notify;
	wcsncpy(doc->path, path, 1023);
	doc->path[1023] = 0;
	doc->thread = (HANDLE)_beginthreadex(NULL, 0, WorkerProc, doc, 0, NULL);
	if (!doc->thread)
	{
		doc->Release();
		doc->Release();
		return NULL;
	}
	return doc;
}

static void CloseDoc(Doc* doc)
{
	if (!doc)
		return;
	InterlockedExchange(&doc->quit, 1);
	SetEvent(doc->wake);
	// Normally the thread ends at once; a page being decoded is not awaited for long
	WaitForSingleObject(doc->thread, 2000);
	CloseHandle(doc->thread);
	doc->Release();
}

// The first bytes of every DjVu file are "AT&TFORM"
static bool IsDjVu(const wchar_t* path)
{
	HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING, 0, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	char head[16] = {};
	DWORD read = 0;
	ReadFile(file, head, sizeof(head), &read, NULL);
	CloseHandle(file);
	return read == sizeof(head) && (!memcmp(head, "AT&TFORM", 8) || !memcmp(head, "SDJVFORM", 8));
}

//////////////////////////////////////////////////////////////////////////////
// Viewer window

enum {
	CMD_PREV = 100, CMD_NEXT, CMD_FIRST, CMD_LAST, CMD_GOTO,
	CMD_ZOOMIN, CMD_ZOOMOUT, CMD_FITWIDTH, CMD_FITHEIGHT, CMD_FITPAGE, CMD_ACTUAL,
	CMD_ROTATERIGHT, CMD_ROTATELEFT, CMD_INVERT,
	CMD_SIDEBAR, CMD_FIND, CMD_FINDNEXT, CMD_FINDPREV, CMD_ADDMARK, CMD_DELMARK, CMD_SETTINGS,
	CMD_COPY, CMD_SELECTPAGE, CMD_AREA, CMD_COPYPAGE,
	CMD_SAVE, CMD_SAVEPAGE, CMD_BACK, CMD_PAGERIGHT, CMD_PAGELEFT, CMD_ROTRESET
};

// buttons of the bar from the left; those after CHIP_NEXT stand on the right
enum { CHIP_SIDE, CHIP_BACK, CHIP_PREV, CHIP_PAGE, CHIP_NEXT,
	CHIP_ZOOMOUT, CHIP_ZOOM, CHIP_ZOOMIN, CHIP_FITWIDTH, CHIP_FITHEIGHT, CHIP_FITPAGE, CHIP_AREA, CHIP_ROTATE, CHIP_INVERT, CHIP_FIND,
	CHIP_INFO, CHIP_SETTINGS, CHIP_MENU, CHIP_COUNT };

#define MARK_FLAG 0x40000000	// tree item of an own bookmark

struct Viewer
{
	HWND frame, view, edit, tree, find;
	bool sidebar;		// wanted by the user
	int sideWidth, wheelStep;
	bool rememberPage, restorePending;
	int hitPage, hitFlags;		// the found page of a GrepFS result, from 1; 0 = none
	std::wstring hitText;
	bool treeFilled;
	int outlineCount;
	vector<int> marks;	// own bookmarks, page numbers
	wchar_t markKey[20], fileName[MAX_PATH], folder[MAX_PATH];
	int current;		// match on the found page
	int shownSerial;	// search result already scrolled to
	HFONT font;
	Doc* doc;

	int zoomMode;
	double zoom;		// 1.0 = natural size of the page on the screen
	int rotate;		// of all pages, quarter turns counterclockwise
	std::map<int, int> turns;	// extra turns of single pages
	bool invert;
	HWND tips;
	int barHover;		// button of the bar under the mouse

	// a whole height of a page is on screen: wheel and PgDn go page by page
	bool Paged() const { return zoomMode == ZOOM_PAGE || zoomMode == ZOOM_HEIGHT; }

	int Rot(int page) const
	{
		std::map<int, int>::const_iterator it = turns.find(page);
		return (rotate + (it == turns.end() ? 0 : it->second)) % 4;
	}

	int dpi;
	int cw, ch;		// client size of the view
	int x, y;		// scroll position
	int totalW, totalH;
	vector<RECT> rects;	// page rectangles in document coordinates

	int drag;		// DRAG_*
	bool areaMode;		// the next drag selects a picture
	bool hasText;		// selection of words: anchor .. focus
	int anchorPage, anchorWord, focusPage, focusWord;
	bool hasArea;		// selected picture
	int areaPage;
	PartRect area;		// of the page as shown
	POINT mouse;
	wchar_t notice[80];
	int hover;		// link under the mouse: page * 8192 + index, or -1
	bool clickLink;		// the button went down in a way that may follow a link
	vector<std::pair<int, int> > back;	// places left by following links
	POINT dragFrom, dragScroll;
	int wheel;
	RECT chips[CHIP_COUNT];

	int S(int v) const { return MulDiv(v, dpi, 96); }
	int Gap() const { return S(8); }
};

static int PageCount(Viewer* v) { return (int)v->rects.size(); }
static int BarHeight(Viewer* v) { return v->S(34); }

static int CurrentPage(Viewer* v)
{
	int n = PageCount(v);
	if (n == 0)
		return 0;
	int mark = v->y + v->ch / 3;
	int lo = 0, hi = n - 1;
	while (lo < hi)
	{
		int mid = (lo + hi) / 2;
		if (v->rects[mid].bottom + v->Gap() > mark)
			hi = mid;
		else
			lo = mid + 1;
	}
	return lo;
}

static void ComputeLayout(Viewer* v)
{
	v->rects.clear();
	v->totalW = v->totalH = 0;
	if (!v->doc)
		return;

	int gap = v->Gap();
	EnterCriticalSection(&v->doc->cs);
	size_t n = v->doc->pages.size();
	v->rects.resize(n);
	// Fit height: decided from the height without the horizontal scroll bar,
	// so that showing the bar cannot change the decision (and flicker)
	int tall = v->ch;
	if (v->zoomMode == ZOOM_HEIGHT)
	{
		int bar = GetSystemMetrics(SM_CYHSCROLL);
		if (GetWindowLongW(v->view, GWL_STYLE) & WS_HSCROLL)
			tall += bar;
		for (size_t i = 0; i < n; ++i)
		{
			PageSize p = v->doc->pages[i];
			if (v->Rot((int)i) & 1)
				std::swap(p.w, p.h);
			if ((double)p.w * (tall - 2 * gap) / p.h > v->cw - 2 * gap)
			{
				tall -= bar;
				break;
			}
		}
	}
	int y = gap, maxW = 0;
	for (size_t i = 0; i < n; ++i)
	{
		PageSize p = v->doc->pages[i];
		if (v->Rot((int)i) & 1)
			std::swap(p.w, p.h);

		double scale = v->zoom * v->dpi / p.dpi;
		if (v->zoomMode == ZOOM_HEIGHT)
			scale = (double)std::max(tall - 2 * gap, 20) / p.h;
		else if (v->zoomMode != ZOOM_CUSTOM)
		{
			scale = (double)std::max(v->cw - 2 * gap, 20) / p.w;
			if (v->zoomMode == ZOOM_PAGE)
				scale = std::min(scale, (double)std::max(v->ch - 2 * gap, 20) / p.h);
		}
		int w = std::max(1, (int)(p.w * scale + 0.5));
		int h = std::max(1, (int)(p.h * scale + 0.5));
		SetRect(&v->rects[i], 0, y, w, y + h);
		y += h + gap;
		maxW = std::max(maxW, w);
	}
	LeaveCriticalSection(&v->doc->cs);

	v->totalW = maxW + 2 * gap;
	v->totalH = y;
	int width = std::max(v->totalW, v->cw);
	for (size_t i = 0; i < n; ++i)
	{
		int w = v->rects[i].right;
		v->rects[i].left = (width - w) / 2;
		v->rects[i].right = v->rects[i].left + w;
	}
}

static void ClampScroll(Viewer* v)
{
	v->x = std::max(0, std::min(v->x, v->totalW - v->cw));
	v->y = std::max(0, std::min(v->y, v->totalH - v->ch));
}

static void UpdateScrollbars(Viewer* v)
{
	SCROLLINFO si = { sizeof(si), SIF_PAGE | SIF_POS | SIF_RANGE | SIF_DISABLENOSCROLL };
	si.nMax = std::max(v->totalH - 1, 0);
	si.nPage = v->ch;
	si.nPos = v->y;
	SetScrollInfo(v->view, SB_VERT, &si, TRUE);

	// in the fit modes pages never exceed the width
	ShowScrollBar(v->view, SB_HORZ, v->totalW > v->cw);
	si.fMask = SIF_PAGE | SIF_POS | SIF_RANGE;
	si.nMax = std::max(v->totalW - 1, 0);
	si.nPage = v->cw;
	si.nPos = v->x;
	SetScrollInfo(v->view, SB_HORZ, &si, TRUE);
}

// Tell the worker which pages are needed: visible ones, then the neighbours.
static void UpdateWanted(Viewer* v)
{
	if (!v->doc)
		return;
	int n = PageCount(v);
	vector<int> list;
	if (n > 0)
	{
		int i = CurrentPage(v);
		while (i > 0 && v->rects[i - 1].bottom > v->y)
			--i;
		for (; i < n && v->rects[i].top < v->y + v->ch && list.size() < 32; ++i)
			if (v->rects[i].bottom > v->y)
				list.push_back(i);
		if (!list.empty())
		{
			int before = list.front() - 1, after = list.back() + 1;
			if (after < n)
				list.push_back(after);
			if (before >= 0)
				list.push_back(before);
		}
	}

	EnterCriticalSection(&v->doc->cs);
	v->doc->wanted.clear();
	v->doc->textWanted = list;
	for (size_t k = 0; k < list.size(); ++k)
	{
		int page = list[k];
		RenderKey key;
		key.page = page;
		key.w = v->rects[page].right - v->rects[page].left;
		key.h = v->rects[page].bottom - v->rects[page].top;
		key.rotate = v->Rot(page);
		key.invert = v->invert;
		// very large zoom: render less and stretch on screen
		double pixels = (double)key.w * key.h;
		if (pixels > 30e6)
		{
			double f = sqrt(30e6 / pixels);
			key.w = (int)(key.w * f);
			key.h = (int)(key.h * f);
		}
		v->doc->wanted.push_back(key);
	}
	LeaveCriticalSection(&v->doc->cs);
	SetEvent(v->doc->wake);
}

static void Refresh(Viewer* v)
{
	ClampScroll(v);
	UpdateScrollbars(v);
	UpdateWanted(v);
	InvalidateRect(v->view, NULL, FALSE);
	InvalidateRect(v->frame, NULL, FALSE);
}

// Recompute the layout keeping the same place of the document on screen.
// anchor is a point of the view that must not move.
static void Relayout(Viewer* v, POINT anchor)
{
	int page = -1;
	double fx = 0, fy = 0;
	for (int i = 0; i < PageCount(v); ++i)
	{
		if (v->rects[i].bottom + v->Gap() > v->y + anchor.y || i == PageCount(v) - 1)
		{
			const RECT& r = v->rects[i];
			page = i;
			fx = (double)(v->x + anchor.x - r.left) / (r.right - r.left);
			fy = (double)(v->y + anchor.y - r.top) / (r.bottom - r.top);
			break;
		}
	}

	ComputeLayout(v);

	if (page >= 0 && page < PageCount(v))
	{
		const RECT& r = v->rects[page];
		v->x = (int)(r.left + fx * (r.right - r.left)) - anchor.x;
		v->y = (int)(r.top + fy * (r.bottom - r.top)) - anchor.y;
	}
	Refresh(v);
}

static void Relayout(Viewer* v)
{
	POINT top = { v->cw / 2, 0 };
	Relayout(v, top);
}

static void ScrollTo(Viewer* v, int x, int y)
{
	v->x = x;
	v->y = y;
	Refresh(v);
}

static void GoToPage(Viewer* v, int page)
{
	int n = PageCount(v);
	if (n == 0)
		return;
	page = std::max(0, std::min(page, n - 1));
	ScrollTo(v, v->x, v->rects[page].top - v->Gap());
}

static double EffectiveZoom(Viewer* v)
{
	if (v->zoomMode == ZOOM_CUSTOM || !v->doc || PageCount(v) == 0)
		return v->zoom;
	int i = CurrentPage(v);
	double zoom = v->zoom;
	EnterCriticalSection(&v->doc->cs);
	if (i < (int)v->doc->pages.size())
	{
		const PageSize& p = v->doc->pages[i];
		int pw = (v->Rot(i) & 1) ? p.h : p.w;
		zoom = (double)(v->rects[i].right - v->rects[i].left) / pw * p.dpi / v->dpi;
	}
	LeaveCriticalSection(&v->doc->cs);
	return zoom;
}

static void SetZoom(Viewer* v, int mode, double zoom, POINT anchor)
{
	v->zoomMode = mode;
	v->zoom = std::max(0.05, std::min(zoom, 8.0));
	SaveInt(L"ZoomMode", mode);
	if (mode == ZOOM_CUSTOM)
		SaveInt(L"Zoom", (int)(v->zoom * 100 + 0.5));
	Relayout(v, anchor);
}

#include "dv_ui.h"
#include "dv_settings.h"
#include "dv_select.h"
#include "dv_toolbar.h"

static void ShowPageEdit(Viewer* v)
{
	if (PageCount(v) == 0)
		return;
	wchar_t text[16];
	swprintf(text, 16, L"%d", CurrentPage(v) + 1);
	const RECT& r = v->chips[CHIP_PAGE];
	SetWindowTextW(v->edit, text);
	MoveWindow(v->edit, r.left, r.top + 1, std::max((int)(r.right - r.left), v->S(60)), r.bottom - r.top - 2, TRUE);
	ShowWindow(v->edit, SW_SHOW);
	SetFocus(v->edit);
	SendMessageW(v->edit, EM_SETSEL, 0, -1);
}

static void Command(Viewer* v, int cmd)
{
	POINT centre = { v->cw / 2, v->ch / 2 };
	POINT top = { v->cw / 2, 0 };

	switch (cmd)
	{
	case CMD_PREV:      GoToPage(v, CurrentPage(v) - 1); break;
	case CMD_NEXT:      GoToPage(v, CurrentPage(v) + 1); break;
	case CMD_FIRST:     ScrollTo(v, v->x, 0); break;
	case CMD_LAST:      GoToPage(v, PageCount(v) - 1); break;
	case CMD_GOTO:      ShowPageEdit(v); break;
	case CMD_ZOOMIN:    SetZoom(v, ZOOM_CUSTOM, EffectiveZoom(v) * 1.2, centre); break;
	case CMD_ZOOMOUT:   SetZoom(v, ZOOM_CUSTOM, EffectiveZoom(v) / 1.2, centre); break;
	case CMD_FITWIDTH:  SetZoom(v, ZOOM_WIDTH, v->zoom, top); break;
	case CMD_FITHEIGHT:
	case CMD_FITPAGE:
		{
			int page = CurrentPage(v);
			SetZoom(v, cmd == CMD_FITPAGE ? ZOOM_PAGE : ZOOM_HEIGHT, v->zoom, top);
			GoToPage(v, page);
		}
		break;
	case CMD_ACTUAL:    SetZoom(v, ZOOM_CUSTOM, 1.0, centre); break;
	case CMD_ROTATERIGHT:
	case CMD_ROTATELEFT:
		{
			int page = CurrentPage(v);
			v->hasArea = false;
			// GPixmap::rotate turns counterclockwise
			v->rotate = (v->rotate + (cmd == CMD_ROTATERIGHT ? 3 : 1)) % 4;
			ComputeLayout(v);
			GoToPage(v, page);
		}
		break;
	case CMD_PAGERIGHT:
	case CMD_PAGELEFT:
	case CMD_ROTRESET:
		if (PageCount(v))
		{
			int page = CurrentPage(v);
			v->hasArea = false;
			if (cmd == CMD_ROTRESET)
			{
				v->rotate = 0;
				v->turns.clear();
			}
			else
				v->turns[page] = (v->turns[page] + (cmd == CMD_PAGERIGHT ? 3 : 1)) % 4;
			ComputeLayout(v);
			GoToPage(v, page);
		}
		break;
	case CMD_INVERT:
		v->invert = !v->invert;
		SaveInt(L"Invert", v->invert);
		Refresh(v);
		break;
	case CMD_SIDEBAR:
		if (!CanSidebar(v))
			break;		// keeps the wish of the user for other books
		v->sidebar = !SidebarShown(v);
		SaveInt(L"Sidebar", v->sidebar);
		v->treeFilled = v->treeFilled || v->sidebar;
		Arrange(v);
		break;
	case CMD_FIND:     ShowFind(v); break;
	case CMD_FINDNEXT: FindStep(v, false); break;
	case CMD_FINDPREV: FindStep(v, true); break;
	case CMD_ADDMARK:  AddMark(v); break;
	case CMD_DELMARK:  DeleteMark(v); break;
	case CMD_SETTINGS: Settings(v); break;
	case CMD_COPY:       CopySelection(v); break;
	case CMD_SAVE:
	case CMD_SAVEPAGE:
		{
			PartRect all = { 0, 0, 1, 1 };
			bool area = cmd == CMD_SAVE && v->hasArea;
			SaveAsPng(v, area ? v->areaPage : CurrentPage(v), area ? v->area : all);
		}
		break;
	case CMD_SELECTPAGE: SelectPageText(v); break;
	case CMD_BACK:       GoBack(v); break;
	case CMD_AREA:
		v->areaMode = !v->areaMode;
		InvalidateRect(v->frame, NULL, FALSE);
		break;
	case CMD_COPYPAGE:
		{
			PartRect all = { 0, 0, 1, 1 };
			RequestClip(v, CurrentPage(v), all);
		}
		break;
	}
}

// Dark popup menus (uxtheme ordinals 135 SetPreferredAppMode, 136 FlushMenuThemes,
// Windows 10 1903+). Switched on only while our menu is open: the mode is per
// process, so it must not stay changed for Total Commander.
static void DarkMenus(bool on)
{
	HMODULE theme = GetModuleHandleW(L"uxtheme.dll");
	if (!theme || !g_dark)
		return;
	typedef int (WINAPI* SetMode)(int);
	typedef void (WINAPI* Flush)();
	SetMode set = (SetMode)GetProcAddress(theme, MAKEINTRESOURCEA(135));
	Flush flush = (Flush)GetProcAddress(theme, MAKEINTRESOURCEA(136));
	if (!set || !flush)
		return;
	static int previous = 0;
	if (on)
		previous = set(2);	// ForceDark
	else
		set(previous);
	flush();
}

static void ShowMenu(Viewer* v, POINT screen)
{
	HMENU menu = CreatePopupMenu();
	UINT off = PageCount(v) ? MF_STRING : MF_STRING | MF_GRAYED;
	AppendMenuW(menu, v->hasText || v->hasArea ? MF_STRING : MF_STRING | MF_GRAYED, CMD_COPY,
		T(L"Копіювати\tCtrl+C", L"Копировать\tCtrl+C", L"Copy\tCtrl+C"));
	AppendMenuW(menu, off, CMD_SELECTPAGE, T(L"Виділити текст сторінки\tCtrl+A", L"Выделить текст страницы\tCtrl+A", L"Select page text\tCtrl+A"));
	AppendMenuW(menu, off | (v->areaMode ? MF_CHECKED : 0), CMD_AREA,
		T(L"Виділити картинку\tCtrl+миша", L"Выделить картинку\tCtrl+мышь", L"Select a picture\tCtrl+mouse"));
	AppendMenuW(menu, off, CMD_COPYPAGE, T(L"Копіювати сторінку як картинку", L"Копировать страницу как картинку", L"Copy page as a picture"));
	if (v->hasArea)
		AppendMenuW(menu, MF_STRING, CMD_SAVE, T(L"Зберегти виділене як PNG…\tCtrl+S", L"Сохранить выделенное как PNG…\tCtrl+S", L"Save selection as PNG…\tCtrl+S"));
	AppendMenuW(menu, off, CMD_SAVEPAGE, T(L"Зберегти сторінку як PNG…", L"Сохранить страницу как PNG…", L"Save page as PNG…"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, off, CMD_FIND, T(L"Знайти…\tCtrl+F", L"Найти…\tCtrl+F", L"Find…\tCtrl+F"));
	AppendMenuW(menu, off, CMD_FINDNEXT, T(L"Знайти далі\tF3", L"Найти далее\tF3", L"Find next\tF3"));
	AppendMenuW(menu, off, CMD_FINDPREV, T(L"Знайти назад\tShift+F3", L"Найти назад\tShift+F3", L"Find previous\tShift+F3"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, (CanSidebar(v) ? MF_STRING : MF_STRING | MF_GRAYED) | (SidebarShown(v) ? MF_CHECKED : 0), CMD_SIDEBAR,
		T(L"Зміст і закладки\tC", L"Содержание и закладки\tC", L"Contents and bookmarks\tC"));
	AppendMenuW(menu, off, CMD_ADDMARK, T(L"Додати закладку\tCtrl+D", L"Добавить закладку\tCtrl+D", L"Add bookmark\tCtrl+D"));
	AppendMenuW(menu, SelectedMark(v) >= 0 ? MF_STRING : MF_STRING | MF_GRAYED, CMD_DELMARK,
		T(L"Прибрати вибрану закладку\tDel", L"Убрать выбранную закладку\tDel", L"Remove selected bookmark\tDel"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, v->back.empty() ? MF_STRING | MF_GRAYED : MF_STRING, CMD_BACK,
		T(L"Назад (після переходу за посиланням)\tAlt+←", L"Назад (после перехода по ссылке)\tAlt+←", L"Back (after following a link)\tAlt+←"));
	AppendMenuW(menu, off, CMD_GOTO, T(L"Перейти на сторінку…\tCtrl+G", L"Перейти на страницу…\tCtrl+G", L"Go to page…\tCtrl+G"));
	AppendMenuW(menu, off, CMD_PREV, T(L"Попередня сторінка\tCtrl+PgUp", L"Предыдущая страница\tCtrl+PgUp", L"Previous page\tCtrl+PgUp"));
	AppendMenuW(menu, off, CMD_NEXT, T(L"Наступна сторінка\tCtrl+PgDn", L"Следующая страница\tCtrl+PgDn", L"Next page\tCtrl+PgDn"));
	AppendMenuW(menu, off, CMD_FIRST, T(L"Перша сторінка\tHome", L"Первая страница\tHome", L"First page\tHome"));
	AppendMenuW(menu, off, CMD_LAST, T(L"Остання сторінка\tEnd", L"Последняя страница\tEnd", L"Last page\tEnd"));
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, off, CMD_ZOOMIN, T(L"Збільшити\t+", L"Увеличить\t+", L"Zoom in\t+"));
	AppendMenuW(menu, off, CMD_ZOOMOUT, T(L"Зменшити\t-", L"Уменьшить\t-", L"Zoom out\t-"));
	AppendMenuW(menu, off | (v->zoomMode == ZOOM_WIDTH ? MF_CHECKED : 0), CMD_FITWIDTH,
		T(L"По ширині\t/", L"По ширине\t/", L"Fit width\t/"));
	AppendMenuW(menu, off | (v->zoomMode == ZOOM_HEIGHT ? MF_CHECKED : 0), CMD_FITHEIGHT,
		T(L"По висоті\tCtrl+2", L"По высоте\tCtrl+2", L"Fit height\tCtrl+2"));
	AppendMenuW(menu, off | (v->zoomMode == ZOOM_PAGE ? MF_CHECKED : 0), CMD_FITPAGE,
		T(L"Сторінка цілком\t*", L"Страница целиком\t*", L"Fit page\t*"));
	AppendMenuW(menu, off, CMD_ACTUAL, L"100%\tCtrl+1");
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_POPUP, (UINT_PTR)RotateMenu(v), T(L"Поворот", L"Поворот", L"Rotate"));
	AppendMenuW(menu, off | (v->invert ? MF_CHECKED : 0), CMD_INVERT,
		T(L"Інвертувати кольори\tI", L"Инвертировать цвета\tI", L"Invert colors\tI"));

	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING, CMD_SETTINGS, T(L"⚙ Налаштування…", L"⚙ Настройки…", L"⚙ Settings…"));

	DarkMenus(g_dark);
	int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, v->view, NULL);
	DarkMenus(false);
	DestroyMenu(menu);
	if (cmd)
		Command(v, cmd);
}

//////////////////////////////////////////////////////////////////////////////
// Painting

static void Fill(HDC dc, const RECT& r, COLORREF color)
{
	SetBkColor(dc, color);
	ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, NULL, 0, NULL);
}

static void PaintView(Viewer* v, HDC target)
{
	RECT client = { 0, 0, v->cw, v->ch };
	if (v->cw <= 0 || v->ch <= 0)
		return;
	HDC dc = CreateCompatibleDC(target);
	HBITMAP back = CreateCompatibleBitmap(target, v->cw, v->ch);
	HGDIOBJ oldBack = SelectObject(dc, back);
	HGDIOBJ oldFont = SelectObject(dc, v->font);
	Fill(dc, client, g_dark ? RGB(32, 32, 32) : RGB(160, 160, 164));
	SetBkMode(dc, TRANSPARENT);

	int state = STATE_FAILED;
	if (v->doc)
	{
		EnterCriticalSection(&v->doc->cs);
		state = v->doc->state;

		HDC src = CreateCompatibleDC(target);
		SetStretchBltMode(dc, HALFTONE);
		SetBrushOrgEx(dc, 0, 0, NULL);
		for (int i = 0; i < PageCount(v); ++i)
		{
			RECT r = v->rects[i];
			OffsetRect(&r, -v->x, -v->y);
			if (r.bottom <= 0)
				continue;
			if (r.top >= v->ch)
				break;

			// the bitmap of the current size, otherwise any one of this page
			const CacheItem* exact = NULL;
			const CacheItem* stale = NULL;
			for (size_t k = 0; k < v->doc->wanted.size() && !exact; ++k)
				if (v->doc->wanted[k].page == i)
					exact = v->doc->Find(v->doc->wanted[k]);
			for (size_t k = 0; k < v->doc->cache.size() && !exact; ++k)
			{
				const CacheItem& c = v->doc->cache[k];
				if (c.key.page == i && c.key.rotate == v->Rot(i) && c.bitmap
						&& (!stale || c.used > stale->used))
					stale = &c;
			}
			const CacheItem* item = exact ? exact : stale;

			if (item && item->bitmap)
			{
				HGDIOBJ old = SelectObject(src, item->bitmap);
				if (item->w == r.right - r.left && item->h == r.bottom - r.top)
					BitBlt(dc, r.left, r.top, item->w, item->h, src, 0, 0, SRCCOPY);
				else
					StretchBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top,
						src, 0, 0, item->w, item->h, SRCCOPY);
				SelectObject(src, old);
				PaintMatches(v, dc, i, r);
				PaintSelection(v, dc, i, r);
			}
			else
			{
				Fill(dc, r, v->invert ? RGB(0, 0, 0) : RGB(255, 255, 255));
				wchar_t text[96];
				swprintf(text, 96, L"%d%ls", i + 1, exact
					? T(L" — сторінку не вдалося прочитати", L" — страницу не удалось прочитать", L" — the page cannot be read")
					: L"…");
				RECT visible;
				IntersectRect(&visible, &r, &client);
				SetTextColor(dc, RGB(128, 128, 128));
				DrawTextW(dc, text, -1, &visible, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			}
		}
		DeleteDC(src);
		LeaveCriticalSection(&v->doc->cs);
	}

	if (state != STATE_READY)
	{
		SetTextColor(dc, g_dark ? RGB(220, 220, 220) : RGB(0, 0, 0));
		DrawTextW(dc, state == STATE_OPENING
			? T(L"Відкриваю…", L"Открываю…", L"Opening…")
			: T(L"Не вдалося відкрити документ", L"Не удалось открыть документ", L"Cannot open the document"),
			-1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
	}

	BitBlt(target, 0, 0, v->cw, v->ch, dc, 0, 0, SRCCOPY);
	SelectObject(dc, oldFont);
	SelectObject(dc, oldBack);
	DeleteObject(back);
	DeleteDC(dc);
}

//////////////////////////////////////////////////////////////////////////////
// Window procedures

static bool OnKey(Viewer* v, WPARAM key)
{
	bool ctrl = GetKeyState(VK_CONTROL) < 0;
	bool shift = GetKeyState(VK_SHIFT) < 0;
	bool alt = GetKeyState(VK_MENU) < 0;
	if (alt)
		return false;
	int line = v->S(60), page = std::max(v->ch - v->S(40), v->S(40));

	if (ctrl)
	{
		switch (key)
		{
		case VK_PRIOR: Command(v, CMD_PREV); return true;
		case VK_NEXT:  Command(v, CMD_NEXT); return true;
		case 'R':      Command(v, shift ? CMD_ROTATERIGHT : CMD_PAGERIGHT); return true;
		case 'L':      Command(v, shift ? CMD_ROTATELEFT : CMD_PAGELEFT); return true;
		case VK_HOME:  Command(v, CMD_FIRST); return true;
		case VK_END:   Command(v, CMD_LAST); return true;
		case 'G':      Command(v, CMD_GOTO); return true;
		case 'F':      Command(v, CMD_FIND); return true;
		case 'C':
		case VK_INSERT: Command(v, CMD_COPY); return true;
		case 'A':      Command(v, CMD_SELECTPAGE); return true;
		case 'S':      Command(v, CMD_SAVE); return true;
		case 'D':      Command(v, CMD_ADDMARK); return true;
		case '0':      Command(v, CMD_FITWIDTH); return true;
		case '1':      Command(v, CMD_ACTUAL); return true;
		case '2':      Command(v, CMD_FITHEIGHT); return true;
		case VK_ADD: case VK_OEM_PLUS:       Command(v, CMD_ZOOMIN); return true;
		case VK_SUBTRACT: case VK_OEM_MINUS: Command(v, CMD_ZOOMOUT); return true;
		}
		return false;
	}

	switch (key)
	{
	case VK_UP:    ScrollTo(v, v->x, v->y - line); return true;
	case VK_DOWN:  ScrollTo(v, v->x, v->y + line); return true;
	case VK_LEFT:
		if (v->totalW > v->cw) ScrollTo(v, v->x - line, v->y); else Command(v, CMD_PREV);
		return true;
	case VK_RIGHT:
		if (v->totalW > v->cw) ScrollTo(v, v->x + line, v->y); else Command(v, CMD_NEXT);
		return true;
	case VK_PRIOR:
	case VK_BACK:
		if (v->Paged()) Command(v, CMD_PREV); else ScrollTo(v, v->x, v->y - page);
		return true;
	case VK_NEXT:
	case VK_SPACE:
		if (v->Paged()) Command(v, CMD_NEXT); else ScrollTo(v, v->x, v->y + page);
		return true;
	case VK_HOME:  Command(v, CMD_FIRST); return true;
	case VK_END:   Command(v, CMD_LAST); return true;
	case VK_ADD: case VK_OEM_PLUS:       Command(v, CMD_ZOOMIN); return true;
	case VK_SUBTRACT: case VK_OEM_MINUS: Command(v, CMD_ZOOMOUT); return true;
	case VK_MULTIPLY:                    Command(v, CMD_FITPAGE); return true;
	case VK_DIVIDE: case VK_OEM_2:       Command(v, CMD_FITWIDTH); return true;
	case 'R': Command(v, shift ? CMD_ROTATELEFT : CMD_ROTATERIGHT); return true;
	case 'I': Command(v, CMD_INVERT); return true;
	case 'C': Command(v, CMD_SIDEBAR); return true;
	case VK_F3:
		if (v->doc && v->doc->search.needle.empty())
			return false;
		Command(v, shift ? CMD_FINDPREV : CMD_FINDNEXT);
		return true;
	case VK_ESCAPE:
		if (v->hasText || v->hasArea || v->areaMode)
		{
			ClearSelection(v);
			v->areaMode = false;
			InvalidateRect(v->frame, NULL, FALSE);
			return true;
		}
		if (!IsWindowVisible(v->find))
			return false;
		CloseFind(v);
		return true;
	}
	return false;
}

static void OnScrollBar(Viewer* v, int bar, WPARAM wp)
{
	SCROLLINFO si = { sizeof(si), SIF_ALL };
	GetScrollInfo(v->view, bar, &si);
	int pos = bar == SB_VERT ? v->y : v->x;
	switch (LOWORD(wp))
	{
	case SB_LINEUP:        pos -= v->S(60); break;
	case SB_LINEDOWN:      pos += v->S(60); break;
	case SB_PAGEUP:        pos -= si.nPage; break;
	case SB_PAGEDOWN:      pos += si.nPage; break;
	case SB_THUMBTRACK:
	case SB_THUMBPOSITION: pos = si.nTrackPos; break;
	case SB_TOP:           pos = 0; break;
	case SB_BOTTOM:        pos = si.nMax; break;
	default:               return;
	}
	if (bar == SB_VERT)
		ScrollTo(v, v->x, pos);
	else
		ScrollTo(v, pos, v->y);
}

static LRESULT CALLBACK ViewProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
	Viewer* v = (Viewer*)GetWindowLongPtrW(wnd, GWLP_USERDATA);
	if (!v)
		return DefWindowProcW(wnd, msg, wp, lp);

	switch (msg)
	{
	case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC dc = BeginPaint(wnd, &ps);
			PaintView(v, dc);
			EndPaint(wnd, &ps);
		}
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_SIZE:
		{
			RECT r;
			GetClientRect(wnd, &r);
			if (r.right != v->cw || r.bottom != v->ch)
			{
				int page = CurrentPage(v);
				v->cw = r.right;
				v->ch = r.bottom;
				if (v->Paged())
				{
					ComputeLayout(v);
					GoToPage(v, page);
				}
				else
					Relayout(v);
			}
		}
		return 0;
	case WM_VSCROLL:
		OnScrollBar(v, SB_VERT, wp);
		return 0;
	case WM_HSCROLL:
		OnScrollBar(v, SB_HORZ, wp);
		return 0;
	case WM_MOUSEWHEEL:
		{
			int delta = GET_WHEEL_DELTA_WPARAM(wp);
			if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)
			{
				POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
				ScreenToClient(wnd, &pt);
				SetZoom(v, ZOOM_CUSTOM, EffectiveZoom(v) * pow(1.15, (double)delta / WHEEL_DELTA), pt);
			}
			else if (v->Paged() && !(GET_KEYSTATE_WPARAM(wp) & MK_SHIFT))
			{
				v->wheel += delta;
				for (; v->wheel >= WHEEL_DELTA; v->wheel -= WHEEL_DELTA)
					Command(v, CMD_PREV);
				for (; v->wheel <= -WHEEL_DELTA; v->wheel += WHEEL_DELTA)
					Command(v, CMD_NEXT);
			}
			else
			{
				int move = MulDiv(delta, v->S(v->wheelStep), WHEEL_DELTA);
				if (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT)
					ScrollTo(v, v->x - move, v->y);
				else
					ScrollTo(v, v->x, v->y - move);
			}
		}
		return 0;
	case WM_MOUSEHWHEEL:
		ScrollTo(v, v->x + MulDiv(GET_WHEEL_DELTA_WPARAM(wp), v->S(100), WHEEL_DELTA), v->y);
		return 0;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	case WM_MBUTTONDOWN:
		SetFocus(wnd);
		MouseDown(v, msg, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), wp);
		return 0;
	case WM_MOUSEMOVE:
		{
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, wnd, 0 };
			TrackMouseEvent(&track);
		}
		MouseMove(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
		return 0;
	case WM_MOUSELEAVE:
		SetHover(v, -1, NULL);
		return 0;
	case WM_XBUTTONUP:
		if (GET_XBUTTON_WPARAM(wp) == XBUTTON1)
			Command(v, CMD_BACK);
		return TRUE;
	case WM_SYSKEYDOWN:
		if (wp == VK_LEFT && !v->back.empty())
		{
			Command(v, CMD_BACK);
			return 0;
		}
		break;
	case WM_LBUTTONUP:
	case WM_MBUTTONUP:
		MouseUp(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
		return 0;
	case WM_CAPTURECHANGED:
		v->drag = DRAG_NONE;
		KillTimer(wnd, TIMER_AUTOSCROLL);
		return 0;
	case WM_TIMER:
		if (wp == TIMER_AUTOSCROLL)
			AutoScroll(v);
		return 0;
	case WM_SETCURSOR:
		if (LOWORD(lp) == HTCLIENT)
		{
			SetViewCursor(v);
			return TRUE;
		}
		break;
	case WM_CONTEXTMENU:
		{
			POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
			if (pt.x == -1 && pt.y == -1)
			{
				pt.x = pt.y = 0;
				ClientToScreen(wnd, &pt);
			}
			ShowMenu(v, pt);
		}
		return 0;
	case WM_GETDLGCODE:
		return DLGC_WANTARROWS | DLGC_WANTCHARS;
	case WM_KEYDOWN:
		if (OnKey(v, wp))
			return 0;
		// Esc, F-keys, n/p and so on belong to Lister
		PostMessageW(GetParent(v->frame), msg, wp, lp);
		return 0;
	}
	return DefWindowProcW(wnd, msg, wp, lp);
}

static LRESULT CALLBACK EditProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data)
{
	Viewer* v = (Viewer*)data;
	switch (msg)
	{
	case WM_GETDLGCODE:
		return DLGC_WANTALLKEYS;
	case WM_KEYDOWN:
		if (wp == VK_RETURN)
		{
			wchar_t text[16];
			GetWindowTextW(wnd, text, 16);
			int page = _wtoi(text);
			SetFocus(v->view);	// hides the edit
			if (page > 0)
				GoToPage(v, page - 1);
			return 0;
		}
		if (wp == VK_ESCAPE)
		{
			SetFocus(v->view);
			return 0;
		}
		break;
	case WM_CHAR:
		if (wp == VK_RETURN || wp == VK_ESCAPE)
			return 0;	// no beep
		break;
	case WM_KILLFOCUS:
		ShowWindow(wnd, SW_HIDE);
		break;
	}
	return DefSubclassProc(wnd, msg, wp, lp);
}

static LRESULT CALLBACK FrameProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
	Viewer* v = (Viewer*)GetWindowLongPtrW(wnd, GWLP_USERDATA);
	if (!v)
		return DefWindowProcW(wnd, msg, wp, lp);

	switch (msg)
	{
	case WM_SIZE:
		ShowWindow(v->edit, SW_HIDE);
		Arrange(v);
		return 0;
	case WM_NOTIFY:
		if (((NMHDR*)lp)->code == TTN_GETDISPINFOW)
		{
			NMTTDISPINFOW* info = (NMTTDISPINFOW*)lp;
			info->lpszText = (wchar_t*)ChipTip(v, (int)info->hdr.idFrom);
			return 0;
		}
		return OnTreeNotify(v, (NMHDR*)lp);
	case WM_MOUSEMOVE:
		{
			int chip = ChipAt(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, wnd, 0 };
			TrackMouseEvent(&track);
			if (chip != v->barHover)
			{
				v->barHover = chip;
				InvalidateBar(v);
			}
		}
		break;
	case WM_MOUSELEAVE:
		v->barHover = -1;
		InvalidateBar(v);
		break;
	case WM_CTLCOLOREDIT:
		if (g_dark)
		{
			SetTextColor((HDC)wp, RGB(220, 220, 220));
			SetBkColor((HDC)wp, RGB(30, 30, 30));
			SetDCBrushColor((HDC)wp, RGB(30, 30, 30));
			return (LRESULT)GetStockObject(DC_BRUSH);
		}
		break;
	case WM_SETFOCUS:
		SetFocus(v->view);
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC dc = BeginPaint(wnd, &ps);
			PaintBar(v, dc);
			EndPaint(wnd, &ps);
		}
		return 0;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
		{
			int chip = ChipAt(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
			if (chip == CHIP_PAGE)
				ShowPageEdit(v);
			else if (chip == CHIP_FIND)
				ShowFind(v);
			else
			{
				SetFocus(v->view);
				switch (chip)
				{
				case CHIP_SIDE:     Command(v, CMD_SIDEBAR); break;
				case CHIP_BACK:     Command(v, CMD_BACK); break;
				case CHIP_PREV:     Command(v, CMD_PREV); break;
				case CHIP_NEXT:     Command(v, CMD_NEXT); break;
				case CHIP_ZOOMOUT:  Command(v, CMD_ZOOMOUT); break;
				case CHIP_ZOOM:     Command(v, CMD_ACTUAL); break;
				case CHIP_ZOOMIN:   Command(v, CMD_ZOOMIN); break;
				case CHIP_FITWIDTH:  Command(v, CMD_FITWIDTH); break;
				case CHIP_FITHEIGHT: Command(v, CMD_FITHEIGHT); break;
				case CHIP_FITPAGE:   Command(v, CMD_FITPAGE); break;
				case CHIP_AREA:     Command(v, CMD_AREA); break;
				case CHIP_ROTATE:   DropMenu(v, chip, RotateMenu(v)); break;
				case CHIP_INVERT:   Command(v, CMD_INVERT); break;
				case CHIP_INFO:     DropMenu(v, chip, InfoMenu(v)); break;
				case CHIP_SETTINGS: Command(v, CMD_SETTINGS); break;
				case CHIP_MENU:
					{
						POINT screen = { v->chips[chip].left, v->chips[chip].bottom };
						ClientToScreen(wnd, &screen);
						ShowMenu(v, screen);
					}
					break;
				}
			}
		}
		return 0;
	case WM_APP_UPDATE:
		if (v->doc && (Doc*)lp == v->doc)
		{
			EnterCriticalSection(&v->doc->cs);
			bool changed = v->doc->pages.size() != v->rects.size();
			for (size_t i = 0; i < v->rects.size() && !changed; ++i)
			{
				// sizes read after the layout was made change the height
				const PageSize& p = v->doc->pages[i];
				if (!p.known)
					continue;
				bool turned = (v->Rot((int)i) & 1) != 0;
				int pw = turned ? p.h : p.w, ph = turned ? p.w : p.h;
				int w = v->rects[i].right - v->rects[i].left, h = v->rects[i].bottom - v->rects[i].top;
				if (v->Paged())	// the height is given: check the proportions
					changed = fabs((double)h * pw / ph - w) > 2.5;
				else
				{
					double expected = v->zoomMode == ZOOM_WIDTH ? (double)w * ph / pw
						: v->zoom * v->dpi / p.dpi * ph;
					changed = fabs(expected - h) > 1.5;
				}
			}
			LeaveCriticalSection(&v->doc->cs);

			if (changed)
				Relayout(v);
			else
				InvalidateRect(v->view, NULL, FALSE);
			OnUpdate(v);
			RestoreLastPage(v);
			TakeClip(v);
		}
		return 0;
	case WM_TIMER:
		if (wp == TIMER_NOTICE)
		{
			KillTimer(wnd, TIMER_NOTICE);
			v->notice[0] = 0;
			InvalidateRect(wnd, NULL, FALSE);
		}
		return 0;
	case WM_DESTROY:
		SaveLastPage(v);
		break;
	case WM_NCDESTROY:
		CloseDoc(v->doc);
		IconsStop();
		DeleteObject(v->font);
		SetWindowLongPtrW(wnd, GWLP_USERDATA, 0);
		delete v;
		break;
	}
	return DefWindowProcW(wnd, msg, wp, lp);
}

static void RegisterClasses()
{
	static bool done = false;
	if (done)
		return;
	WNDCLASSW wc = {};
	wc.hInstance = g_inst;
	wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
	wc.lpfnWndProc = FrameProc;
	wc.lpszClassName = FRAME_CLASS;
	wc.style = 0;
	RegisterClassW(&wc);
	wc.lpfnWndProc = ViewProc;
	wc.lpszClassName = VIEW_CLASS;
	wc.style = CS_DBLCLKS;
	wc.hCursor = NULL;
	RegisterClassW(&wc);
	done = true;
}

//////////////////////////////////////////////////////////////////////////////
// Lister interface

extern "C" HWND __stdcall ListLoadW(HWND parent, wchar_t* file, int)
{
	if (!IsDjVu(file))
		return NULL;

	RegisterClasses();
	LoadEnvironment();

	Viewer* v = new Viewer();
	ReadViewSettings(v);

	RECT r;
	GetClientRect(parent, &r);
	v->frame = CreateWindowExW(0, FRAME_CLASS, L"", WS_CHILD | WS_CLIPCHILDREN,
		0, 0, r.right, r.bottom, parent, NULL, g_inst, NULL);
	if (!v->frame)
	{
		delete v;
		return NULL;
	}

	HDC dc = GetDC(v->frame);
	v->dpi = GetDeviceCaps(dc, LOGPIXELSX);
	ReleaseDC(v->frame, dc);
	v->font = CreateFontW(-MulDiv(9, v->dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
		0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

	v->barHover = -1;
	IconsStart();
	v->view = CreateWindowExW(0, VIEW_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL,
		0, BarHeight(v), r.right, std::max((int)r.bottom - BarHeight(v), 0), v->frame, NULL, g_inst, NULL);
	v->edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_NUMBER | ES_CENTER | WS_BORDER,
		0, 0, 10, 10, v->frame, NULL, g_inst, NULL);
	SendMessageW(v->edit, WM_SETFONT, (WPARAM)v->font, FALSE);
	SetWindowSubclass(v->edit, EditProc, 1, (DWORD_PTR)v);
	CreateSideAndFind(v);
	ApplyTheme(v);
	CreateTips(v);

	RECT view;
	GetClientRect(v->view, &view);
	v->cw = view.right;
	v->ch = view.bottom;

	SetWindowLongPtrW(v->view, GWLP_USERDATA, (LONG_PTR)v);
	SetWindowLongPtrW(v->frame, GWLP_USERDATA, (LONG_PTR)v);

	ResetFile(v, file);
	v->doc = OpenDoc(file, v->frame);
	UpdateScrollbars(v);
	ShowWindow(v->frame, SW_SHOW);
	return v->frame;
}

extern "C" HWND __stdcall ListLoad(HWND parent, char* file, int flags)
{
	wchar_t wide[MAX_PATH];
	if (!MultiByteToWideChar(CP_ACP, 0, file, -1, wide, MAX_PATH))
		return NULL;
	return ListLoadW(parent, wide, flags);
}

extern "C" int __stdcall ListLoadNextW(HWND, HWND win, wchar_t* file, int)
{
	Viewer* v = (Viewer*)GetWindowLongPtrW(win, GWLP_USERDATA);
	if (!v || !IsDjVu(file))
		return LISTPLUGIN_ERROR;

	SaveLastPage(v);
	CloseDoc(v->doc);
	v->doc = NULL;
	v->rects.clear();
	v->x = v->y = v->totalW = v->totalH = 0;
	v->rotate = 0;
	v->turns.clear();
	v->wheel = 0;
	ShowWindow(v->edit, SW_HIDE);
	ResetFile(v, file);
	v->hasText = v->hasArea = false;
	Arrange(v);

	v->doc = OpenDoc(file, v->frame);
	UpdateScrollbars(v);
	InvalidateRect(v->view, NULL, FALSE);
	InvalidateRect(v->frame, NULL, FALSE);
	return v->doc ? LISTPLUGIN_OK : LISTPLUGIN_ERROR;
}

extern "C" int __stdcall ListLoadNext(HWND parent, HWND win, char* file, int flags)
{
	wchar_t wide[MAX_PATH];
	if (!MultiByteToWideChar(CP_ACP, 0, file, -1, wide, MAX_PATH))
		return LISTPLUGIN_ERROR;
	return ListLoadNextW(parent, win, wide, flags);
}

// Lister's own search dialog (F7 / Ctrl+F in its menu)
extern "C" int __stdcall ListSearchTextW(HWND win, wchar_t* text, int params)
{
	Viewer* v = (Viewer*)GetWindowLongPtrW(win, GWLP_USERDATA);
	if (!v || !text || !text[0])
		return LISTPLUGIN_ERROR;
	ShowFind(v);
	SetWindowTextW(v->find, text);
	SetFocus(v->view);
	StartSearch(v, text, (params & 2) != 0, (params & 4) != 0, (params & 8) != 0, (params & 1) != 0);
	return LISTPLUGIN_OK;
}

extern "C" int __stdcall ListSearchText(HWND win, char* text, int params)
{
	wchar_t wide[512];
	if (!MultiByteToWideChar(CP_ACP, 0, text, -1, wide, 512))
		return LISTPLUGIN_ERROR;
	return ListSearchTextW(win, wide, params);
}

// Lister's own Copy and Select all
extern "C" int __stdcall ListSendCommand(HWND win, int command, int)
{
	Viewer* v = (Viewer*)GetWindowLongPtrW(win, GWLP_USERDATA);
	if (!v)
		return LISTPLUGIN_ERROR;
	if (command == 1)	// lc_copy
		CopySelection(v);
	else if (command == 3)	// lc_selectall
		SelectPageText(v);
	else
		return LISTPLUGIN_ERROR;
	return LISTPLUGIN_OK;
}

extern "C" void __stdcall ListCloseWindow(HWND win)
{
	DestroyWindow(win);
}

extern "C" void __stdcall ListGetDetectString(char* detect, int maxlen)
{
	lstrcpynA(detect, "EXT=\"DJVU\" | EXT=\"DJV\"", maxlen);
}

extern "C" void __stdcall ListSetDefaultParams(ListDefaultParamStruct*)
{
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		g_inst = inst;
		InitializeCriticalSection(&g_djvuLock);
		IniPath();
	}
	else if (reason == DLL_PROCESS_DETACH && !reserved)
	{
		UnregisterClassW(FRAME_CLASS, inst);
		UnregisterClassW(VIEW_CLASS, inst);
		UnregisterClassW(SETTINGS_CLASS, inst);
		DeleteCriticalSection(&g_djvuLock);
	}
	return TRUE;
}
