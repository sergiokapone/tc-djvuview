// Contents (outline) and text layer of a document. Everything here runs in the
// worker thread, under g_djvuLock.
#pragma once

#include <string>
#include "libdjvu/DjVmNav.h"
#include "libdjvu/DjVuText.h"

struct OutlineItem
{
	std::wstring title;
	int depth;
	int page;	// -1: no page behind the item
};

// Part of a page, 0..1 of the stored (not rotated) image, y from the top
struct PartRect
{
	float l, t, r, b;
};

struct Match
{
	std::vector<PartRect> rects;
};

static std::wstring FromUtf8(const char* s, int len)
{
	std::wstring w;
	int n = len > 0 ? MultiByteToWideChar(CP_UTF8, 0, s, len, NULL, 0) : 0;
	if (n > 0)
	{
		w.resize(n);
		MultiByteToWideChar(CP_UTF8, 0, s, len, &w[0], n);
	}
	return w;
}

static void ReadOutline(DjVuDocument* djvu, std::vector<OutlineItem>& out)
{
	try
	{
		djvu->wait_for_complete_init();
		GP<DjVmNav> nav = djvu->get_djvm_nav();
		if (nav == NULL)
			return;

		int count = std::min(nav->getBookMarkCount(), 20000);
		std::vector<int> left;	// children still expected on each level
		for (int i = 0; i < count; ++i)
		{
			GP<DjVmNav::DjVuBookMark> bm;
			if (!nav->getBookMark(bm, i) || bm == NULL)
				break;

			while (!left.empty() && left.back() <= 0)
				left.pop_back();

			OutlineItem item;
			item.depth = (int)left.size();
			item.title = FromUtf8((const char*)bm->displayname, bm->displayname.length());
			for (size_t k = 0; k < item.title.size(); ++k)
				if (item.title[k] < L' ')
					item.title[k] = L' ';
			item.page = -1;

			const char* url = (const char*)bm->url;
			if (url && url[0] == '#' && url[1])
			{
				try
				{
					item.page = djvu->id_to_page(GUTF8String(url + 1));
				}
				catch (...)
				{
				}
				if (item.page < 0 && url[1] >= '0' && url[1] <= '9')
					item.page = atoi(url + 1) - 1;
				if (item.page >= djvu->get_pages_num())
					item.page = -1;
			}
			out.push_back(item);

			if (!left.empty())
				--left.back();
			if (bm->count > 0 && left.size() < 32)
				left.push_back(bm->count);
		}
	}
	catch (...)
	{
	}
}

static void CollectRects(const DjVuTXT::Zone& zone, int from, int to,
	int width, int height, std::vector<PartRect>& out, int depth)
{
	if (zone.text_start >= to || zone.text_start + zone.text_length <= from)
		return;

	if (zone.children.size() == 0 || depth > 16)
	{
		PartRect r;
		r.l = (float)zone.rect.xmin / width;
		r.r = (float)zone.rect.xmax / width;
		r.t = 1.0f - (float)zone.rect.ymax / height;
		r.b = 1.0f - (float)zone.rect.ymin / height;
		out.push_back(r);
		return;
	}
	for (GPosition pos = zone.children; pos; ++pos)
		CollectRects(zone.children[pos], from, to, width, height, out, depth + 1);
}

// The text layer of a page; NULL if there is none. width, height and
// orientation are those of the stored image, text coordinates refer to it.
static GP<DjVuTXT> ReadTextLayer(DjVuDocument* djvu, int page, int* width, int* height, int* orientation)
{
	GP<ByteStream> text = ByteStream::create();
	*width = *height = *orientation = 0;
	bool hasText = false;

	GURL url = djvu->page_to_url(page);
	GP<DataPool> pool = djvu->request_data(NULL, url);
	GP<IFFByteStream> iff = IFFByteStream::create(pool->get_stream());

	GUTF8String id;
	if (!iff->get_chunk(id))
		return NULL;
	while (iff->get_chunk(id) != 0)
	{
		GP<ByteStream> chunk = iff->get_bytestream();
		if (id == "INFO")
		{
			GP<DjVuInfo> info = DjVuInfo::create();
			info->decode(*chunk);
			*width = info->width;
			*height = info->height;
			*orientation = info->orientation;
		}
		else if (id == "TXTa" || id == "TXTz")
		{
			GP<IFFByteStream> copy = IFFByteStream::create(text);
			copy->put_chunk(id);
			copy->copy(*chunk);
			copy->close_chunk();
			hasText = true;
		}
		iff->seek_close_chunk();
	}
	if (!hasText || *width <= 0 || *height <= 0)
		return NULL;

	text->seek(0);
	GP<DjVuText> djvuText = DjVuText::create();
	djvuText->decode(text);
	return djvuText->txt;
}

// A word. A word split between two lines is stored by DjVu as an empty part on
// the first line followed by the whole text on the second one.
struct Word
{
	PartRect rect;
	PartRect line;		// of the line the word is in
	std::wstring text;
	int after;	// what follows: 0 nothing, 1 space, 2 new line
};

struct PageText
{
	int orientation;
	std::vector<Word> words;	// in reading order
};

static PartRect ZoneRect(const DjVuTXT::Zone& zone, int width, int height)
{
	PartRect r;
	r.l = (float)zone.rect.xmin / width;
	r.r = (float)zone.rect.xmax / width;
	r.t = 1.0f - (float)zone.rect.ymax / height;
	r.b = 1.0f - (float)zone.rect.ymin / height;
	return r;
}

static void CollectWords(const DjVuTXT::Zone& zone, const char* utf8, int len,
	int width, int height, std::vector<Word>& out, int depth, const PartRect* line)
{
	PartRect own;
	if (zone.ztype == DjVuTXT::LINE)
	{
		own = ZoneRect(zone, width, height);
		line = &own;
	}
	if (zone.ztype != DjVuTXT::WORD && zone.children.size() > 0 && depth < 16)
	{
		for (GPosition pos = zone.children; pos; ++pos)
			CollectWords(zone.children[pos], utf8, len, width, height, out, depth + 1, line);
		if (zone.ztype <= DjVuTXT::LINE && !out.empty())
			out.back().after = 2;
		return;
	}

	int from = zone.text_start, to = from + zone.text_length;
	if (from < 0 || to > len || from > to || out.size() >= 100000)
		return;
	bool spaced = zone.ztype != DjVuTXT::CHARACTER;
	while (to > from && (unsigned char)utf8[to - 1] <= ' ')
	{
		--to;
		spaced = true;
	}
	while (from < to && (unsigned char)utf8[from] <= ' ')
		++from;
	if (from >= to)
	{
		// the first part of a split word has a place on the page but no text
		if (zone.ztype != DjVuTXT::WORD || zone.rect.width() <= 0 || zone.rect.height() <= 0)
		{
			if (!out.empty() && !out.back().after)
				out.back().after = 1;
			return;
		}
		spaced = false;
	}

	Word w;
	w.rect = ZoneRect(zone, width, height);
	w.line = line ? *line : w.rect;
	if (from < to)
		w.text = FromUtf8(utf8 + from, to - from);
	w.after = spaced ? 1 : 0;
	out.push_back(w);
}

static void ReadPageText(DjVuDocument* djvu, int page, PageText& out)
{
	int width, height;
	GP<DjVuTXT> txt = ReadTextLayer(djvu, page, &width, &height, &out.orientation);
	if (txt != NULL)
		CollectWords(txt->page_zone, (const char*)txt->textUTF8, txt->textUTF8.length(),
			width, height, out.words, 0, NULL);
}

// Searches one page. needle is already lower case unless matchCase.
// Returns false if the page has no text layer.
static bool SearchPage(DjVuDocument* djvu, int page, const std::wstring& needle,
	bool matchCase, bool wholeWords, std::vector<Match>& matches, int* orientation)
{
	int width, height;
	GP<DjVuTXT> txt = ReadTextLayer(djvu, page, &width, &height, orientation);
	if (txt == NULL)
		return false;

	const char* utf8 = (const char*)txt->textUTF8;
	int len = txt->textUTF8.length();

	// Wide text where every run of spaces and zone separators is one space;
	// from[i]..to[i] are the bytes behind the character i
	std::wstring hay;
	std::vector<int> from, to;
	for (int i = 0; i < len; )
	{
		unsigned char c = (unsigned char)utf8[i];
		int n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 1;
		if (i + n > len)
			break;
		if (c <= ' ')
		{
			if (!hay.empty() && hay[hay.size() - 1] != L' ')
			{
				hay += L' ';
				from.push_back(i);
				to.push_back(i + n);
			}
		}
		else
		{
			wchar_t w[2];
			int k = MultiByteToWideChar(CP_UTF8, 0, utf8 + i, n, w, 2);
			for (int j = 0; j < k; ++j)
			{
				hay += w[j];
				from.push_back(i);
				to.push_back(i + n);
			}
		}
		i += n;
	}
	if (hay.empty())
		return true;
	if (!matchCase)
		CharLowerBuffW(&hay[0], (DWORD)hay.size());

	for (size_t at = hay.find(needle); at != std::wstring::npos && matches.size() < 1000;
		at = hay.find(needle, at + needle.size()))
	{
		size_t end = at + needle.size();
		if (wholeWords && ((at > 0 && IsCharAlphaNumericW(hay[at - 1]))
				|| (end < hay.size() && IsCharAlphaNumericW(hay[end]))))
			continue;
		Match m;
		CollectRects(txt->page_zone, from[at], to[end - 1], width, height, m.rects, 0);
		matches.push_back(m);
	}
	return true;
}
