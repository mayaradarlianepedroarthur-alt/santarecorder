@echo off
rem Uso: build.bat C:\Qt\6.7.3\msvc2019_64
rem Requer Visual Studio 2022 (C++), CMake e Qt 6.5+.
if "%~1"=="" (echo Informe a pasta do Qt. Exemplo: build.bat C:\Qt\6.7.3\msvc2019_64 & exit /b 1)
cmake -S . -B build -A x64 -DCMAKE_PREFIX_PATH="%~1" || exit /b 1
cmake --build build --config Release || exit /b 1
if not exist dist mkdir dist
copy /y build\Release\SantaRecorder.exe dist\ >nul
"%~1\bin\windeployqt.exe" --release --compiler-runtime dist\SantaRecorder.exe || exit /b 1
echo.
echo Pronto. Copie ffmpeg.exe e ffprobe.exe (FFmpeg 8.1 ou mais novo) para a pasta dist.
