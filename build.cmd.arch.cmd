@echo off
rem Helper of build.cmd: one architecture. %1 = vcvars, %2 = x86|x64, %3 = all|rebuild
setlocal
call %1 || exit /b 1
set "ARCH="
set "SUF="
set "OUT=DjVuView.wlx"
set "RCDEF="
if /i "%2"=="x64" set "ARCH=X64=1" & set "SUF=64" & set "OUT=DjVuView.wlx64" & set "RCDEF=/dBIT64"

rem __FILE__ in the error checks of libdjvu would put the full path of this folder into the plugin
set "CL="/d1trimfile:%~dp0\" %CL%"

pushd "%~dp0libdjvu"
nmake /nologo %3 %ARCH% || exit /b 1
popd

cd /d "%~dp0"
if not exist obj%SUF% mkdir obj%SUF%
rem /EHa: a crash inside the decoder on a broken file is caught, not passed to TC
cl /nologo /c /MT /W3 /EHa /O1 /GL /GR- /utf-8 /DWIN32 /DNDEBUG /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS ^
   /DLIBDJVU_STATIC /DTHREADMODEL=0 /DWIN32_MONITOR /DNEED_JPEG_DECODER /DWIN32_JPEG /I. /Foobj%SUF%\ ^
   djvuview.cpp Scaling.cpp || exit /b 1
rc /nologo %RCDEF% /foobj%SUF%\DjVuView.res DjVuView.rc || exit /b 1
link /nologo /dll /LTCG /OPT:REF /OPT:ICF /DEF:DjVuView.def /OUT:%OUT% /IMPLIB:obj%SUF%\DjVuView.lib ^
   obj%SUF%\djvuview.obj obj%SUF%\Scaling.obj obj%SUF%\DjVuView.res libdjvu\libdjvu%SUF%.lib ^
   user32.lib gdi32.lib comctl32.lib uxtheme.lib msimg32.lib gdiplus.lib comdlg32.lib ole32.lib oleaut32.lib advapi32.lib shell32.lib || exit /b 1
