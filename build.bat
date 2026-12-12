@echo off
rem RuoRuoIME build: build.bat [x64|x86|all]  (default all)
rem Output in out/x64 and out/x86; static CRT (/MT), no VC++ redist needed.
setlocal
set ROOT=%~dp0
set VCDIR=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build
set ARCHES=%1
if "%ARCHES%"=="" set ARCHES=all
if "%ARCHES%"=="all" set ARCHES=x64 x86

for %%A in (%ARCHES%) do call :build %%A || exit /b 1
exit /b 0

:build
setlocal
set ARCH=%1
if "%ARCH%"=="x64" (call "%VCDIR%\vcvars64.bat" >nul) else (call "%VCDIR%\vcvars32.bat" >nul)
set OUT=%ROOT%out\%ARCH%
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
set CFLAGS=/nologo /std:c++17 /O2 /MT /EHsc /W3 /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /Zi
set ENGINE=%ROOT%src\engine\Dictionary.cpp %ROOT%src\engine\Bopomofo.cpp %ROOT%src\engine\UserModel.cpp %ROOT%src\engine\UserFiles.cpp %ROOT%src\engine\Engine.cpp %ROOT%src\engine\Settings.cpp %ROOT%src\engine\Converter.cpp %ROOT%src\engine\NumberFormat.cpp

echo [%ARCH%] engine_cli
cl %CFLAGS% /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\cli.pdb" /Fe"%OUT%\engine_cli.exe" %ROOT%tests\engine_cli.cpp %ENGINE% /link /DEBUG /OPT:REF || exit /b 1

if exist "%ROOT%src\tsf\TextService.cpp" (
  echo [%ARCH%] RuoRuoIME.dll
  rc /nologo /fo "%OUT%\obj\RuoRuoIME.res" "%ROOT%src\tsf\RuoRuoIME.rc" || exit /b 1
  cl %CFLAGS% /LD /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\dll.pdb" /Fe"%OUT%\RuoRuoIME.dll" %ROOT%src\tsf\*.cpp %ENGINE% "%OUT%\obj\RuoRuoIME.res" ^
    /link /DEBUG /OPT:REF /DEF:"%ROOT%src\tsf\RuoRuoIME.def" user32.lib gdi32.lib ole32.lib oleaut32.lib advapi32.lib uuid.lib shell32.lib imm32.lib dwmapi.lib || exit /b 1
)
if "%ARCH%"=="x64" (
  echo [%ARCH%] RuoRuoSettings.exe
  cl %CFLAGS% /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\settings.pdb" /Fe"%OUT%\RuoRuoSettings.exe" %ROOT%src\settings\main.cpp %ROOT%src\settings\Update.cpp %ROOT%src\engine\Settings.cpp %ROOT%src\engine\UserModel.cpp %ROOT%src\engine\UserFiles.cpp "%OUT%\obj\RuoRuoIME.res" ^
    /link /DEBUG /OPT:REF /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib comctl32.lib ole32.lib uxtheme.lib gdiplus.lib winhttp.lib bcrypt.lib || exit /b 1
)
copy /y "%ROOT%data\ruoruo.dict" "%OUT%\" >nul
copy /y "%ROOT%data\ts.txt" "%OUT%\" >nul
exit /b 0
