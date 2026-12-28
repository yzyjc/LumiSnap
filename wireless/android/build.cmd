@echo off
setlocal
cd /d "%~dp0"
set "JAR=%~1\android.jar"
set "BT=%~2"
if not exist "%JAR%" exit /b 2
if not exist "%BT%\aapt2.exe" exit /b 2
if not exist build mkdir build
pushd build
if not exist core.jar curl.exe -fsSL https://repo.maven.apache.org/maven2/com/google/zxing/core/3.5.3/core-3.5.3.jar -o core.jar || exit /b 1
powershell.exe -NoProfile -Command "if([BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes('core.jar'))).Replace('-','') -ne '8D8064C1636FDAEF7189DD9055C7D59950A8940A12F2293956446EC3C109FD82'){exit 1}" || exit /b 1
set "TEMP=%CD%"
set "TMP=%CD%"
javac -encoding UTF-8 -cp core.jar -d tests ..\Beacon.java ..\CameraMath.java ..\BeaconTest.java ..\PairCode.java ..\PairTest.java || exit /b 1
java -cp tests io.github.yzyjc.lumisnap.BeaconTest || exit /b 1
java -cp "tests;core.jar" io.github.yzyjc.lumisnap.PairTest ..\sample.y || exit /b 1
javac -encoding UTF-8 -cp core.jar -source 8 -target 8 -bootclasspath "%BT%\core-lambda-stubs.jar;%JAR%" -d classes ..\Beacon.java ..\CameraMath.java ..\Companion.java ..\LinkService.java ..\Scanner.java ..\PairCode.java ..\Direct.java ..\RearLenses.java ..\Photo.java ..\CameraModes.java ..\Enhanced.java ..\Video.java ..\Style.java ..\OneShot.java || exit /b 1
jar cf app.jar -C classes . || exit /b 1
java -cp "%BT%\lib\d8.jar" com.android.tools.r8.R8 --pg-conf ..\rules.pro --min-api 26 --lib "%JAR%" --output . app.jar core.jar || exit /b 1
"%BT%\aapt2.exe" compile --dir ..\res -o resources.zip || exit /b 1
"%BT%\aapt2.exe" link resources.zip -I "%JAR%" --manifest ..\AndroidManifest.xml -o base.apk || exit /b 1
copy /Y ..\ZXing-LICENSE.txt ZXing-LICENSE.txt >nul
if not exist assets mkdir assets
copy /Y ..\sample.y assets\sample.y >nul || exit /b 1
"%BT%\aapt.exe" add base.apk classes.dex ZXing-LICENSE.txt assets/sample.y || exit /b 1
"%BT%\zipalign.exe" -f 4 base.apk aligned.apk || exit /b 1
if not exist debug.p12 keytool -genkeypair -alias test -keystore debug.p12 -storepass android -keypass android -dname "CN=LumiSnap Debug" -keyalg RSA -keysize 2048 -validity 3650 || exit /b 1
java -jar "%BT%\lib\apksigner.jar" sign --ks debug.p12 --ks-pass pass:android --out LumiCompanion.apk aligned.apk || exit /b 1
java -jar "%BT%\lib\apksigner.jar" verify --verbose LumiCompanion.apk || exit /b 1
popd
