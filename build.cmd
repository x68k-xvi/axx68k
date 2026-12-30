@echo off
rem axx68k.sph と確認用の sphtest.exe、書き込み用の imgtool.exe をビルドする (RAD Studio 37.0 の bcc64x)
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Embarcadero\Studio\37.0\bin\rsvars.bat"
if not exist build mkdir build
"%BDS%\bin64\bcc64x.exe" -shared -O2 -static -o build\axx68k.sph src\plugin.cpp src\dialog.cpp src\x68kimg.cpp src\x68kwrite.cpp src\x68kmake.cpp -lcomdlg32 -lole32 -lshell32 -luuid -lgdi32 -luser32
if errorlevel 1 exit /b 1
"%BDS%\bin64\bcc64x.exe" -O2 -static -municode -o build\sphtest.exe tools\sphtest.cpp
if errorlevel 1 exit /b 1
"%BDS%\bin64\bcc64x.exe" -O2 -static -municode -o build\imgtool.exe tools\imgtool.cpp src\x68kimg.cpp src\x68kwrite.cpp src\x68kmake.cpp
if errorlevel 1 exit /b 1
