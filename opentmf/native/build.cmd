@echo off
rem Builds the native part of tmvs-look for OpenTMF (CMakeLists.txt here) into G:\Coding\_build\tmvs-menu.
rem   build.cmd          Windows x64 (MSVC, with tests) and Android arm64 (NDK, compile and link only)
rem   build.cmd x64      only Windows x64
rem   build.cmd android  only Android arm64
rem HORIZON_HOST (optional): the horizon-host export; default G:\Coding\_build\tmvs-menu\hh.
setlocal
if not defined BUILD_ROOT set "BUILD_ROOT=G:\Coding\_build\tmvs-menu"
if not defined HORIZON_HOST set "HORIZON_HOST=%BUILD_ROOT%\hh"
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (echo MSVC vcvars64.bat not found & exit /b 1)
call "%VCVARS%" >nul 2>nul || exit /b 1
cd /d "%~dp0"
if /i "%~1"=="android" goto android
cmake -S . -B "%BUILD_ROOT%\x64" -G Ninja -DCMAKE_BUILD_TYPE=Release -DHORIZON_HOST="%HORIZON_HOST%" || exit /b 1
cmake --build "%BUILD_ROOT%\x64" || exit /b 1
ctest --test-dir "%BUILD_ROOT%\x64" --output-on-failure || exit /b 1
if /i "%~1"=="x64" exit /b 0
:android
if not defined ANDROID_NDK if exist "%LOCALAPPDATA%\Android\Sdk\ndk\28.2.13676358" set "ANDROID_NDK=%LOCALAPPDATA%\Android\Sdk\ndk\28.2.13676358"
if not defined ANDROID_NDK (echo no Android NDK: set ANDROID_NDK & exit /b 1)
cmake -S . -B "%BUILD_ROOT%\android" -G Ninja -DCMAKE_BUILD_TYPE=Release -DHORIZON_HOST="%HORIZON_HOST%" -DCMAKE_TOOLCHAIN_FILE="%ANDROID_NDK%\build\cmake\android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static || exit /b 1
cmake --build "%BUILD_ROOT%\android" || exit /b 1
echo tmvs-look native ok
exit /b 0
