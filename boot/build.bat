@echo off
rem Build the bootloader with Keil ARM Compiler 5. Output: out\boot.bin (flash at 0x08000000)
setlocal
set CC=C:\Keil_v5\ARM\ARMCC\bin
cd /d "%~dp0"
if not exist out mkdir out
if not exist ..\firmware\font8x16.h (pushd ..\firmware && python ..\tools\gen_builtin_font.py && popd || exit /b 1)
for %%f in (boot.c startup_boot.c ..\firmware\hw.c) do (
  "%CC%\armcc.exe" --c99 --gnu --cpu=Cortex-M4 --fpu=softvfp -O2 --split_sections -c %%f -o out\%%~nf.o || exit /b 1
)
"%CC%\armlink.exe" --cpu=Cortex-M4 --fpu=softvfp --scatter=boot.sct --entry=__main --map --list=out\boot.map --symbols out\startup_boot.o out\boot.o out\hw.o -o out\boot.axf || exit /b 1
"%CC%\fromelf.exe" --bin --output=out\boot.bin out\boot.axf || exit /b 1
for %%f in (out\boot.bin) do echo Build OK, boot size %%~zf bytes
