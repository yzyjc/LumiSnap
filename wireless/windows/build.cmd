@echo off
setlocal
cd /d "%~dp0"
if not exist build mkdir build
set "TEMP=%cd%\build"
set "TMP=%TEMP%"
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto ready
set "VSROOT="
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT (
  echo Install Visual Studio with Desktop development with C++ and a Windows SDK.
  exit /b 1
)
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -no_logo || exit /b 1
:ready
cd /d "%~dp0build"
set "FLAGS=/nologo /utf-8 /std:c++20 /EHsc /W4 /O2 /MT /Gy /DUNICODE /D_UNICODE /DNOMINMAX /D_WIN32_WINNT=0x0A00"
if /i "%1"=="video-test" (
  ffmpeg -loglevel error -y -f lavfi -i color=red:s=1920x1080:r=30 -vf "drawbox=x=0:y=0:w=240:h=200:color=blue:t=fill" -frames:v 60 -c:v libx264 -x264-params aud=1:keyint=30 -tune zerolatency -f h264 video.test || exit /b 1
  cl %FLAGS% ..\video_test.cpp /Fe:VideoTest.exe || exit /b 1
  VideoTest.exe || exit /b 1
  exit /b 0
)
if /i "%1"=="photo-test" (
  javac -encoding UTF-8 -d . ..\..\android\Beacon.java ..\..\android\PhotoTest.java || exit /b 1
  java -cp . io.github.yzyjc.lumisnap.PhotoTest photo.test || exit /b 1
  cl %FLAGS% ..\photo_test.cpp ..\..\..\ui.cpp user32.lib /Fe:PhotoTest.exe || exit /b 1
  PhotoTest.exe || exit /b 1
  exit /b 0
)
if /i "%1"=="group-test" (
  cl %FLAGS% ..\group_test.cpp /Fe:GroupTest.exe || exit /b 1
  exit /b 0
)
if /i "%1"=="test" (
  cl %FLAGS% ..\test.cpp user32.lib /Fe:DiscoveryTest.exe || exit /b 1
  DiscoveryTest.exe %2 || exit /b 1
  exit /b 0
)
cl %FLAGS% ..\link.cpp ..\..\..\ui.cpp user32.lib /Fe:LumiLink.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:..\..\..\app.manifest || exit /b 1
cl %FLAGS% ..\discovery.cpp ..\..\..\ui.cpp user32.lib gdi32.lib /Fe:LumiDiscovery.exe delayimp.lib /link /DELAYLOAD:gdiplus.dll /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:..\..\..\app.manifest || exit /b 1
