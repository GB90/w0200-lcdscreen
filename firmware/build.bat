@echo off
rem Build with Keil ARM Compiler 5. Output: out\screen.hex
setlocal
set CC=C:\Keil_v5\ARM\ARMCC\bin
cd /d "%~dp0"
if not exist out mkdir out
if not exist font8x16.h python ..\tools\gen_builtin_font.py || exit /b 1
for %%f in (main hw gfx res ui proto startup third_party\tjpgd third_party\qrcodegen) do (
  "%CC%\armcc.exe" --c99 --cpu=Cortex-M4 --fpu=softvfp -O2 --split_sections -c %%f.c -o out\%%~nf.o || exit /b 1
)
"%CC%\armlink.exe" --cpu=Cortex-M4 --fpu=softvfp --scatter=screen.sct --entry=__main --map --list=out\screen.map --symbols out\startup.o out\main.o out\hw.o out\gfx.o out\res.o out\ui.o out\proto.o out\tjpgd.o out\qrcodegen.o -o out\screen.axf || exit /b 1
"%CC%\fromelf.exe" --bin --output=out\screen.bin out\screen.axf || exit /b 1
python ..\tools\app_header.py out\screen.bin || exit /b 1
for %%f in (out\screen.bin) do echo Build OK, code size %%~zf bytes
