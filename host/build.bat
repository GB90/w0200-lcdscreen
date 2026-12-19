@echo off
rem Build with Visual C++ 2015 (x86, static CRT). Output: bin\lcdtool.exe + bin\ctrl.res.bin
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio 14.0\VC\vcvarsall.bat" x86
cd /d "%~dp0"
if not exist bin mkdir bin
if not exist res\ctrl_p.res.bin python make_resources.py || exit /b 1
cl /nologo /utf-8 /EHsc /MT /O2 /W3 /DUNICODE /D_UNICODE /Fobin\ /Febin\lcdtool.exe main.cpp device.cpp /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED || exit /b 1
cl /nologo /utf-8 /EHsc /MT /O2 /W3 /DUNICODE /D_UNICODE /Fobin\ /Febin\flasher.exe flasher.cpp device.cpp /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED || exit /b 1
copy /y res\ctrl.res.bin bin\ >nul
copy /y "res\串口屏固件_app+boot.hex" bin\ >nul
copy /y "res\默认资源_GB90logo.res.bin" bin\ >nul
copy /y res\ctrl_p.res.bin bin\ >nul
del bin\*.obj
echo Build OK
