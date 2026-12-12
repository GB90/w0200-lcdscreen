@echo off
rem Build with Keil ARM Compiler 5. Output: out\screen.hex
setlocal
set CC=C:\Keil_v5\ARM\ARMCC\bin
cd /d "%~dp0"
if not exist out mkdir out
if not exist font8x16.h python ..\tools\gen_builtin_font.py || exit /b 1
set OBJS=
for %%f in (main hw gfx res ui proto startup) do (
  "%CC%\armcc.exe" --c99 --cpu=Cortex-M4 --fpu=softvfp -O2 -c %%f.c -o out\%%f.o || exit /b 1
)
"%CC%\armlink.exe" --cpu=Cortex-M4 --fpu=softvfp --scatter=screen.sct --entry=__main --map --list=out\screen.map --symbols out\startup.o out\main.o out\hw.o out\gfx.o out\res.o out\ui.o out\proto.o -o out\screen.axf || exit /b 1
"%CC%\fromelf.exe" --i32 --output=out\screen.hex out\screen.axf || exit /b 1
"%CC%\fromelf.exe" --bin --output=out\screen.bin out\screen.axf || exit /b 1
for %%f in (out\screen.bin) do echo Build OK, code size %%~zf bytes
