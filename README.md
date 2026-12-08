# DjVuView

Lightweight DjVu viewer for Total Commander Lister (F3, Ctrl+Q), 32 and 64 bit. Version 1.0.

* continuous scrolling, fit width / whole page / any zoom, rotation, inverted colours
* document contents and own bookmarks in a side panel
* hyperlinks inside the pages (a table of contents, references) with a way back
* a book opens at the place where it was closed (can be switched off)
* copying of selected text, of a selected area as a picture and of a whole page;
  saving an area or a page as PNG in the resolution of the scan
* text search with highlighting (books with a text layer), also through Lister's search dialog
* Ukrainian, Russian, English interface; dark theme as in Total Commander
* no dependencies except Windows system DLLs; settings next to the plugin

## Install

Download `DjVuView-1.0.zip` from the
[releases](https://github.com/sergiokapone/tc-djvuview/releases), open it in Total Commander
and confirm the installation. If another viewer already takes DjVu files, move DjVuView above
it: Configuration - Options - Plugins - Lister plugins.

## Keys

| Key | Action |
|---|---|
| arrows, PgUp / PgDn, Space, Home / End | scroll |
| Ctrl+PgUp / Ctrl+PgDn, Ctrl+G | previous / next page, go to page |
| + / -, Ctrl+wheel, `/`, `*`, Ctrl+1 | zoom, fit width, whole page, 100 % |
| R / Shift+R, I | rotate, invert colours |
| Ctrl+F, Enter, F3 / Shift+F3, Esc | search, next / previous match, close |
| C, Ctrl+D, Del | side panel, add bookmark, remove the selected one |
| drag over text, double click, Shift+click | select words (books with a text layer) |
| Ctrl+drag, or the ▭ button and drag | select a picture |
| Ctrl+C, Ctrl+A, Esc | copy, select the text of the page, drop the selection |
| Ctrl+S | save the selected area (or the page) as PNG |
| click on a link; Alt+Left, the Back button | follow a link; return |
| drag on an empty place, middle button | move the page |

Everything is also in the right-click menu and the bottom bar.

Settings: the ⚙ button in the bottom bar or the right-click menu; changes apply at once.

## Files

* `DjVuView.ini` - written by the settings window: `ZoomMode`, `Zoom`, `Invert`, `Sidebar`,
  `SideWidth`, `WheelStep`, `RememberPage`, `Language=auto|uk|ru|en`, `Theme=auto|dark|light`.
* `DjVuView.bookmarks.ini` - own bookmarks, per file (name + size).
* `DjVuView.history.ini` - the last read place of each book.

## Build

`build.cmd` makes `DjVuView.wlx` and `DjVuView.wlx64` with the Microsoft C++ compiler.
Set the `MSVC` variable to the folder with `vcvars32` / `vcvars64`, for example
`set MSVC=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build`.

## Source and licence

Copyright (C) 2026 sergiokapone. GPL v2 or later (`COPYING`), without any warranty. `libdjvu\` and `Scaling.cpp` come from WinDjView by Andrew
Zhezherun (libdjvu: AT&T, LizardTech and the DjVuLibre authors). Changed here:
`DataPool::OpenFiles::close_all()` really closes the files (2026-12-08).
