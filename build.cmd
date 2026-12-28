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
if /i "%1"=="edge-test" (
  cl %FLAGS% ..\test_edge_window.cpp ..\edge.cpp ..\ui.cpp /Fe:EdgeWindowTest.exe || exit /b 1
  exit /b 0
)
cl %FLAGS% ..\makeicon.cpp ..\ui.cpp /Fe:makeicon.exe || exit /b 1
makeicon.exe || exit /b 1
rc /nologo /fo lumi.res ..\lumi.rc || exit /b 1
if /i "%1"=="icon" exit /b 0
set "Q=..\third_party\quirc"
cl /nologo /utf-8 /std:c11 /O2 /MT /Gy /W2 /DNDEBUG /c %Q%\quirc.c %Q%\identify.c %Q%\decode.c %Q%\version_db.c || exit /b 1
set "QOBJ=quirc.obj identify.obj decode.obj version_db.obj"
set "TARGET=LumiSnap"
set "SUBSYS=windows"
set "WINDOW_TEST="
set "WIRELESS=..\wireless\windows\discovery.cpp ..\wireless\windows\link.cpp"
set "WIRELESS_LINK=/DELAYLOAD:d3d11.dll /DELAYLOAD:iphlpapi.dll /DELAYLOAD:ws2_32.dll /DELAYLOAD:gdiplus.dll"
set "APP_TEST="
set "CAMERA_LINK=/DELAYLOAD:mf.dll /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll"
if /i "%1"=="window-test" (
  set "TARGET=CaptureWindowTest"
  set "SUBSYS=console"
  set "WINDOW_TEST=..\test_capture_window.cpp"
)
if /i "%1"=="test" (
  set "TARGET=LumiTest"
  set "SUBSYS=console"
  rem The UI tests feed simulated frames without linking the camera worker.
  set "CAMERA_LINK="
  set "WIRELESS="
  set "WIRELESS_LINK="
  set "APP_TEST=/DLUMI_TEST"
)
cl %FLAGS% %APP_TEST% /MP %WIRELESS% %WINDOW_TEST% ..\main.cpp ..\window.cpp ..\edge.cpp ..\overlay.cpp ..\loupe.cpp ..\scroll.cpp ..\stitch.cpp ..\region.cpp ..\hdr.cpp ..\layout.cpp ..\portable.cpp ..\ink.cpp ..\imaging.cpp ..\camera.cpp ..\text_input.cpp ..\color_picker.cpp ..\qr_scan.cpp ..\qr_decode.cpp ..\qr_view.cpp %QOBJ% ui.obj lumi.res /Fe:%TARGET%.exe /link /INCREMENTAL:NO /OPT:REF /OPT:ICF /SUBSYSTEM:%SUBSYS% %CAMERA_LINK% %WIRELESS_LINK% /MANIFEST:EMBED /MANIFESTINPUT:..\app.manifest || exit /b 1
if /i not "%1"=="test" exit /b 0
LumiTest.exe || exit /b 1
cl %FLAGS% ..\test_qr_decode.cpp qr_decode.obj %QOBJ% /Fe:QrTest.exe || exit /b 1
QrTest.exe || exit /b 1
cl %FLAGS% ..\test_qr_scan.cpp qr_scan.obj /Fe:QrScanTest.exe || exit /b 1
QrScanTest.exe || exit /b 1
cl %FLAGS% ..\test_keyboard.cpp /Fe:KeyboardTest.exe || exit /b 1
KeyboardTest.exe || exit /b 1
cl %FLAGS% ..\test_region.cpp region.obj /Fe:RegionTest.exe || exit /b 1
RegionTest.exe || exit /b 1
cl %FLAGS% ..\test_stitch.cpp stitch.obj /Fe:StitchTest.exe || exit /b 1
StitchTest.exe || exit /b 1
cl %FLAGS% ..\test_hdr.cpp /Fe:HdrTest.exe || exit /b 1
HdrTest.exe || exit /b 1
cl %FLAGS% ..\test_images.cpp /Fe:ImageTest.exe || exit /b 1
ImageTest.exe || exit /b 1
cl %FLAGS% ..\test_camera.cpp /Fe:CameraTest.exe /link /DELAYLOAD:mf.dll /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /OPT:NOREF || exit /b 1
CameraTest.exe || exit /b 1
cl %FLAGS% ..\test_camera_zoom.cpp /Fe:CameraZoomTest.exe || exit /b 1
CameraZoomTest.exe || exit /b 1
cl %FLAGS% ..\test_ink.cpp ink.obj user32.lib gdi32.lib /Fe:InkTest.exe || exit /b 1
InkTest.exe || exit /b 1
exit /b %errorlevel%



