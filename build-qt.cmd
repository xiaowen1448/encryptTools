@echo off
setlocal enabledelayedexpansion

cd /d "%~dp0"

set "CONFIG=Release"
set /p "VERSION="<VERSION
if "%VERSION%"=="" (
  echo [encryptTools] ERROR: VERSION file is empty.
  exit /b 1
)

set "BUILD_DIR=%CD%\build-qt-win"
set "OUT_DIR=%CD%\publish\windows"
set "STAGE_DIR=%BUILD_DIR%\.windows-stage"
set "PORTABLE_STAGE=%BUILD_DIR%\.portable-stage"
set "INSTALLER_STAGE=%STAGE_DIR%\.installer-stage"
set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"

where cmake >nul 2>nul
if errorlevel 1 (
  echo [encryptTools] ERROR: CMake not found.
  exit /b 1
)

set "WINDEPLOYQT=windeployqt"
where windeployqt >nul 2>nul
if errorlevel 1 (
  if defined QT_ROOT_DIR if exist "%QT_ROOT_DIR%\bin\windeployqt.exe" set "WINDEPLOYQT=%QT_ROOT_DIR%\bin\windeployqt.exe"
)
if "%WINDEPLOYQT%"=="windeployqt" (
  where windeployqt >nul 2>nul
  if errorlevel 1 (
    echo [encryptTools] ERROR: windeployqt not found. Set QT_ROOT_DIR.
    exit /b 1
  )
)

if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%"
if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
mkdir "%STAGE_DIR%"

echo [encryptTools] Configuring Qt6...
if defined QT_ROOT_DIR set "CMAKE_PREFIX_PATH=%QT_ROOT_DIR%"
cmake -S EncryptTools.Qt -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=%CONFIG% -DBUILD_TESTING=OFF
if errorlevel 1 goto :fail

echo [encryptTools] Building...
cmake --build "%BUILD_DIR%" --config %CONFIG% --parallel
if errorlevel 1 goto :fail

copy /y "%BUILD_DIR%\%CONFIG%\encryptTools.exe" "%STAGE_DIR%\encryptTools.exe" >nul
if errorlevel 1 goto :fail
echo [encryptTools] Deploying Qt runtime...
"%WINDEPLOYQT%" --release --no-translations --compiler-runtime "%STAGE_DIR%\encryptTools.exe"
if errorlevel 1 goto :fail
if not exist "%STAGE_DIR%\Qt6Core.dll" (
  echo [encryptTools] ERROR: Qt6Core.dll was not deployed.
  goto :fail
)

set "OPENSSL_DLL="
if defined OPENSSL_ROOT_DIR if exist "%OPENSSL_ROOT_DIR%\bin\libcrypto-3-x64.dll" set "OPENSSL_DLL=%OPENSSL_ROOT_DIR%\bin\libcrypto-3-x64.dll"
if not defined OPENSSL_DLL for /f "delims=" %%F in ('where libcrypto-3-x64.dll 2^>nul') do set "OPENSSL_DLL=%%~fF"
if defined OPENSSL_DLL (
  copy /y "%OPENSSL_DLL%" "%STAGE_DIR%\libcrypto-3-x64.dll" >nul
) else (
  echo [encryptTools] WARNING: libcrypto-3-x64.dll not found. Set OPENSSL_ROOT_DIR.
)

if defined VCPKG_ROOT if exist "%VCPKG_ROOT%\installed\x64-windows\bin\*.dll" (
  echo [encryptTools] Deploying dependency runtimes...
  copy /y "%VCPKG_ROOT%\installed\x64-windows\bin\*.dll" "%STAGE_DIR%\" >nul
  if errorlevel 1 goto :fail
)

if defined MSVC_REDIST_DIR if exist "%MSVC_REDIST_DIR%\*.dll" (
  echo [encryptTools] Deploying MSVC runtime...
  copy /y "%MSVC_REDIST_DIR%\*.dll" "%STAGE_DIR%\" >nul
  if errorlevel 1 goto :fail
)

xcopy /y /e /i "%STAGE_DIR%\*" "%BUILD_DIR%\%CONFIG%\" >nul
if errorlevel 1 goto :fail

if exist "%PORTABLE_STAGE%" rmdir /s /q "%PORTABLE_STAGE%"
mkdir "%PORTABLE_STAGE%"
xcopy /y /e /i "%STAGE_DIR%\*" "%PORTABLE_STAGE%\" >nul

if exist "%ISCC%" (
  echo [encryptTools] Building Windows installer...
  if exist "%INSTALLER_STAGE%" rmdir /s /q "%INSTALLER_STAGE%"
  mkdir "%INSTALLER_STAGE%"
  xcopy /y /e /i "%PORTABLE_STAGE%\*" "%INSTALLER_STAGE%\" >nul
  "%ISCC%" /DMyAppVersion=%VERSION% "%CD%\installer\windows\encryptTools.iss"
  if errorlevel 1 goto :fail
  rmdir /s /q "%INSTALLER_STAGE%"
) else (
  echo [encryptTools] Inno Setup not found; Windows installer skipped.
)

echo [encryptTools] Creating portable ZIP...
powershell -NoProfile -ExecutionPolicy Bypass -Command "try { Compress-Archive -Path '%PORTABLE_STAGE%\*' -DestinationPath '%STAGE_DIR%\encryptTools.zip' -Force -ErrorAction Stop } catch { Write-Error $_; exit 1 }"
if errorlevel 1 goto :fail
rmdir /s /q "%PORTABLE_STAGE%"

powershell -NoProfile -ExecutionPolicy Bypass -Command "$files=@('encryptTools.exe','encryptTools.zip','encryptTools-setup.exe') | ForEach-Object { Join-Path '%STAGE_DIR%' $_ } | Where-Object { Test-Path $_ }; $files | ForEach-Object { Get-FileHash -LiteralPath $_ -Algorithm SHA256 } | ForEach-Object { '{0}  {1}' -f $_.Hash.ToLower(), (Split-Path $_.Path -Leaf) } | Set-Content -Encoding ASCII '%STAGE_DIR%\SHA256SUMS'"
if errorlevel 1 goto :fail

echo [encryptTools] Publishing to "%OUT_DIR%"...
xcopy /y /e /i "%STAGE_DIR%\*" "%OUT_DIR%\" >nul
if errorlevel 1 (
  echo.
  echo [encryptTools] ERROR: Could not publish files. Close encryptTools.exe and encryptTools-setup.exe, then retry.
  echo [encryptTools] Completed build files are still available in "%STAGE_DIR%".
  goto :fail
)

echo [encryptTools] Done.
echo Desktop: "%OUT_DIR%\encryptTools.exe"
echo Package: "%OUT_DIR%\encryptTools.zip"
if exist "%OUT_DIR%\encryptTools-setup.exe" echo Installer: "%OUT_DIR%\encryptTools-setup.exe"
exit /b 0

:fail
echo.
echo [encryptTools] Build failed.
exit /b 1
