@echo off
rem Double-click this file. It runs modelkaizo.exe from the same folder and downloads it first if it is missing.
rem UTF-8 without BOM, CRLF line ends. No labels and no blocks: cmd is unreliable with them in UTF-8 files.
rem What it downloads gets the mark "from the internet", as from a browser, so that Windows checks it as usual.
setlocal
chcp 65001 > nul
title modelkaizo
pushd "%~dp0"
set "sys=%SystemRoot%\System32"
set "exe=%~dp0modelkaizo.exe"
rem An update that was cut off, for example by a power failure, can leave the program under this name only.
if not exist "%exe%" if exist "%~dp0updates\old-modelkaizo.exe" move "%~dp0updates\old-modelkaizo.exe" "%exe%" > nul
if not exist "%exe%" if exist "%~dp0build\Release\modelkaizo.exe" set "exe=%~dp0build\Release\modelkaizo.exe"
if not exist "%exe%" echo "%~dp0" | "%sys%\findstr.exe" /i /l /c:"AppData\Local\Temp" > nul && echo ZIPファイルの中から開いています。ZIPファイルを右クリックして「すべて展開」を選び、できたフォルダの start.bat を開いてください。&& pause && exit /b 1
if not exist "%exe%" echo 本体の modelkaizo.exe がこのフォルダにありません。
if not exist "%exe%" echo 配布元の https://github.com/duozutianzhong-web/modelkaizo から数MBをダウンロードします。よろしいですか? はい=Y いいえ=N
if not exist "%exe%" "%sys%\choice.exe" /c yn /n
if errorlevel 2 exit /b 1
if not exist "%exe%" "%sys%\curl.exe" --proto "=https" -fL -o modelkaizo-windows.part https://github.com/duozutianzhong-web/modelkaizo/releases/latest/download/modelkaizo-windows.zip
if not exist "%exe%" "%sys%\tar.exe" -xf modelkaizo-windows.part --strip-components=1 modelkaizo/modelkaizo.exe && > "%exe%:Zone.Identifier" echo [ZoneTransfer]&& >> "%exe%:Zone.Identifier" echo ZoneId=3
if exist modelkaizo-windows.part del modelkaizo-windows.part
if not exist "%exe%" echo ダウンロードできませんでした。インターネットのつながりを確かめて、もう一度開いてください。
if exist "%exe%" "%exe%" start %*
pause
