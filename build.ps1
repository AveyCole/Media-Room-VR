$ErrorActionPreference = "Stop"

$ROOT = $PSScriptRoot
$JDK = $env:JAVA_HOME
$SDK = $env:ANDROID_HOME
$NDK = (Get-ChildItem "$SDK\ndk" -Directory | Sort-Object Name -Descending | Select-Object -First 1).FullName
$BT     = "$SDK\build-tools\35.0.0"
$PLAT   = "$SDK\platforms\android-35\android.jar"

$env:JAVA_HOME = $JDK
$env:PATH = "$JDK\bin;$BT;$env:PATH"

$BUILD = "$ROOT\build"
$OBJ   = "$BUILD\classes"
$DEX   = "$BUILD\dex"
$STAGE = "$BUILD\stage"
New-Item -ItemType Directory -Force -Path $OBJ, $DEX, "$STAGE\lib\arm64-v8a" | Out-Null

Write-Host "== 1. Compiling Java (MediaRoomActivity.java) =="
& "$JDK\bin\javac.exe" --release 11 -classpath $PLAT -d $OBJ "$ROOT\java\com\mediaroom\vr\MediaRoomActivity.java" "$ROOT\java\com\mediaroom\vr\RoomSettings.java"
if ($LASTEXITCODE -ne 0) { throw "javac failed" }

Write-Host "== 2. Converting .class -> classes.dex via d8 =="
$classFiles = Get-ChildItem -Recurse -Filter "*.class" $OBJ | ForEach-Object { $_.FullName }
& "$BT\d8.bat" --min-api 29 --lib $PLAT --output $DEX @classFiles
if ($LASTEXITCODE -ne 0) { throw "d8 failed" }

$glue="$NDK\sources\android\native_app_glue"
New-Item -ItemType Directory -Force "$BUILD\lib\arm64-v8a"|Out-Null
$srcFiles = @(Get-ChildItem "$ROOT\src" -Filter *.c | ForEach-Object FullName)
& "$NDK\toolchains\llvm\prebuilt\windows-x86_64\bin\aarch64-linux-android29-clang.cmd" -shared -fPIC -O2 -Wall "-I$ROOT\src" "-I$ROOT\third_party\openxr\include" "-I$glue" @srcFiles "$glue\android_native_app_glue.c" "-L$ROOT\third_party\openxr\lib\arm64-v8a" -lopenxr_loader -lEGL -lGLESv3 -landroid -llog -laaudio -lm "-Wl,-u,ANativeActivity_onCreate" -o "$BUILD\lib\arm64-v8a\libmediaroom.so"
if ($LASTEXITCODE) {throw 'native build failed'}
Write-Host "== 4. Packaging APK =="
$unaligned = "$BUILD\MediaRoom-unaligned.apk"
$aligned   = "$BUILD\MediaRoom-aligned.apk"
$finalApk  = "$ROOT\MediaRoom.apk"
Remove-Item -Force -ErrorAction SilentlyContinue $unaligned, $aligned, $finalApk

& "$BT\aapt2.exe" compile --dir "$ROOT\res" -o "$BUILD\art.zip"
if ($LASTEXITCODE) {throw 'art compile failed'}
& "$BT\aapt2.exe" link "$BUILD\art.zip" -I $PLAT --manifest "$ROOT\AndroidManifest.xml" -o $unaligned
if ($LASTEXITCODE -ne 0) { throw "aapt2 link failed" }

Copy-Item -Force "$DEX\classes.dex" "$STAGE\classes.dex"
Copy-Item -Force "$BUILD\lib\arm64-v8a\libmediaroom.so" "$STAGE\lib\arm64-v8a\libmediaroom.so"
Copy-Item -Force "$ROOT\third_party\openxr\lib\arm64-v8a\libopenxr_loader.so" "$STAGE\lib\arm64-v8a\libopenxr_loader.so"

Push-Location $STAGE
try {
    & "$BT\aapt.exe" add $unaligned "classes.dex" "lib/arm64-v8a/libmediaroom.so" "lib/arm64-v8a/libopenxr_loader.so"
    if ($LASTEXITCODE -ne 0) { throw "aapt add failed" }
} finally {
    Pop-Location
}

& "$BT\zipalign.exe" -f 4 $unaligned $aligned
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }

Write-Host "== 5. Signing & Verifying APK =="
$ks = if ($env:MEDIAROOM_KEYSTORE) { $env:MEDIAROOM_KEYSTORE } else { "$BUILD\debug.keystore" }
if (-not (Test-Path $ks)) {
    & "$JDK\bin\keytool.exe" -genkeypair -v -keystore $ks -storepass android -alias androiddebugkey -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=MediaRoom,O=VR,C=US"
}
& "$BT\apksigner.bat" sign --ks $ks --ks-pass pass:android --key-pass pass:android --out $finalApk $aligned
if ($LASTEXITCODE -ne 0) { throw "apksigner sign failed" }

& "$BT\apksigner.bat" verify $finalApk
if ($LASTEXITCODE -ne 0) { throw "apksigner verify failed" }

Write-Host "== SUCCESS: $finalApk =="
Get-Item $finalApk | Select-Object Name, Length, LastWriteTime
