@echo off
rem Double-click this file. It runs modelkaizo.exe from the same folder and downloads it first if it is missing.
rem Only ASCII in here, and CRLF line ends: where Windows starts with a Japanese code page, cmd loses its place in a file that holds
rem anything else and runs pieces of its lines. PowerShell writes the Japanese texts. No labels and no blocks.
rem What it downloads gets the mark "from the internet", as from a browser, so that Windows checks it as usual.
setlocal
chcp 65001 > nul
title modelkaizo
pushd "%~dp0"
set "sys=%SystemRoot%\System32"
set "ps=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
set "exe=%~dp0modelkaizo.exe"
rem An update that was cut off, for example by a power failure, can leave the program under this name only.
if not exist "%exe%" if exist "%~dp0updates\old-modelkaizo.exe" move "%~dp0updates\old-modelkaizo.exe" "%exe%" > nul
if not exist "%exe%" if exist "%~dp0build\Release\modelkaizo.exe" set "exe=%~dp0build\Release\modelkaizo.exe"
rem All of it in one line: nothing of this file is read any more after the program has run.
if exist "%exe%" "%exe%" start %* & pause & exit /b
echo "%~dp0" | "%sys%\findstr.exe" /i /l /c:"AppData\Local\Temp" > nul && set "inzip=1"
if defined inzip "%ps%" -NoProfile -Command "[regex]::Unescape('ZIP\u30d5\u30a1\u30a4\u30eb\u306e\u4e2d\u304b\u3089\u958b\u3044\u3066\u3044\u307e\u3059\u3002ZIP\u30d5\u30a1\u30a4\u30eb\u3092\u53f3\u30af\u30ea\u30c3\u30af\u3057\u3066\u300c\u3059\u3079\u3066\u5c55\u958b\u300d\u3092\u9078\u3073\u3001\u3067\u304d\u305f\u30d5\u30a9\u30eb\u30c0\u306e start.bat \u3092\u958b\u3044\u3066\u304f\u3060\u3055\u3044\u3002')" < nul || echo Unpack the ZIP file first, then open start.bat in the new folder.
if defined inzip pause & exit /b 1
rem When 1.1.0 changes itself for a newer version, cmd goes on in this file at byte 2113, where the last line of the old one was: spaces.
                                                                                                                                                                                                        if exist "%exe%" pause & exit /b
"%ps%" -NoProfile -Command "[regex]::Unescape('\u672c\u4f53\u306e modelkaizo.exe \u304c\u3053\u306e\u30d5\u30a9\u30eb\u30c0\u306b\u3042\u308a\u307e\u305b\u3093\u3002')" < nul || echo modelkaizo.exe is not in this folder.
"%ps%" -NoProfile -Command "[regex]::Unescape('\u914d\u5e03\u5143\u306e https://github.com/duozutianzhong-web/modelkaizo \u304b\u3089\u6570MB\u3092\u30c0\u30a6\u30f3\u30ed\u30fc\u30c9\u3057\u307e\u3059\u3002\u3088\u308d\u3057\u3044\u3067\u3059\u304b? \u306f\u3044=Y \u3044\u3044\u3048=N')" < nul || echo Download a few MB from https://github.com/duozutianzhong-web/modelkaizo? Yes=Y No=N
"%sys%\choice.exe" /c yn /n
if errorlevel 2 exit /b 1
"%sys%\curl.exe" --proto "=https" -fL -o modelkaizo-windows.part https://github.com/duozutianzhong-web/modelkaizo/releases/latest/download/modelkaizo-windows.zip
"%sys%\tar.exe" -xf modelkaizo-windows.part --strip-components=1 modelkaizo/modelkaizo.exe 2> nul
rem tar ends with an error, as it cannot read the Japanese name of the guide, so ask for the program itself.
if exist "%exe%" (echo [ZoneTransfer]& echo ZoneId=3) > "%exe%:Zone.Identifier"
if exist modelkaizo-windows.part del modelkaizo-windows.part
if exist "%exe%" "%exe%" start %* & pause & exit /b
"%ps%" -NoProfile -Command "[regex]::Unescape('\u30c0\u30a6\u30f3\u30ed\u30fc\u30c9\u3067\u304d\u307e\u305b\u3093\u3067\u3057\u305f\u3002\u30a4\u30f3\u30bf\u30fc\u30cd\u30c3\u30c8\u306e\u3064\u306a\u304c\u308a\u3092\u78ba\u304b\u3081\u3066\u3001\u3082\u3046\u4e00\u5ea6\u958b\u3044\u3066\u304f\u3060\u3055\u3044\u3002')" < nul || echo The download failed. Check the internet connection and open this file again.
pause
