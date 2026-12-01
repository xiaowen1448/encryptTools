@echo off
setlocal enabledelayedexpansion

cd /d "%~dp0"

taskkill /F /IM encryptTools.exe >nul 2>nul

set "CONFIG=Release"
set "RID=win-x64"
set "OUT_DIR=%CD%\publish\windows"
set "GCM_DIR=%OUT_DIR%"
set "DESKTOP_PROJ=%CD%\EncryptTools.Desktop\EncryptTools.Desktop.csproj"
set "GCM_PROJ=%CD%\EncryptTools.GcmCli\EncryptTools.GcmCli.csproj"
set "ZIP_TMP=%TEMP%\encryptTools_%RANDOM%_%RANDOM%.zip"
set "INSTALLER_STAGE=%OUT_DIR%\.installer-stage"
set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"

if exist "%OUT_DIR%" rmdir /s /q "%OUT_DIR%"
if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"

echo.
echo [encryptTools] Publishing Avalonia desktop for %RID%...
dotnet publish "%DESKTOP_PROJ%" ^
  -c %CONFIG% ^
  -r %RID% ^
  -f net8.0 ^
  --self-contained true ^
  -o "%OUT_DIR%" ^
  /p:PublishReadyToRun=true ^
  /p:PublishSingleFile=true ^
  /p:IncludeNativeLibrariesForSelfExtract=true ^
  /p:WarningLevel=0 ^
  /p:NuGetAudit=false ^
  /p:DebugType=None ^
  /p:DebugSymbols=false
if errorlevel 1 goto :fail

echo.
echo [encryptTools] Publishing GCM CLI...
dotnet publish "%GCM_PROJ%" ^
  -c %CONFIG% ^
  -r %RID% ^
  -f net8.0 ^
  --self-contained true ^
  -o "%GCM_DIR%" ^
  /p:PublishSingleFile=true ^
  /p:IncludeNativeLibrariesForSelfExtract=true ^
  /p:WarningLevel=0 ^
  /p:NuGetAudit=false ^
  /p:DebugType=None ^
  /p:DebugSymbols=false
if errorlevel 1 goto :fail

powershell -NoProfile -ExecutionPolicy Bypass -Command "Get-ChildItem -LiteralPath '%CD%\EncryptTools.Desktop\bin\Release\net8.0' -File -Force -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue"

if exist "%OUT_DIR%\encryptTools.zip" del /q "%OUT_DIR%\encryptTools.zip"
powershell -NoProfile -ExecutionPolicy Bypass -Command "try { Add-Type -AssemblyName System.IO.Compression.FileSystem; [System.IO.Compression.ZipFile]::CreateFromDirectory('%OUT_DIR%', '%ZIP_TMP%', [System.IO.Compression.CompressionLevel]::Optimal, $false); Move-Item -LiteralPath '%ZIP_TMP%' -Destination '%OUT_DIR%\encryptTools.zip' -Force } catch { Write-Error $_; exit 1 }"
if errorlevel 1 goto :fail

if exist "%ISCC%" (
  echo.
  echo [encryptTools] Building Windows installer...
  if exist "%INSTALLER_STAGE%" rmdir /s /q "%INSTALLER_STAGE%"
  mkdir "%INSTALLER_STAGE%"
  copy /y "%OUT_DIR%\encryptTools.exe" "%INSTALLER_STAGE%\encryptTools.exe" >nul
  copy /y "%OUT_DIR%\EncryptTools.GcmCli.exe" "%INSTALLER_STAGE%\EncryptTools.GcmCli.exe" >nul
  "%ISCC%" "%CD%\installer\windows\encryptTools.iss"
  if errorlevel 1 goto :fail
  rmdir /s /q "%INSTALLER_STAGE%"
) else (
  echo [encryptTools] Inno Setup not found; Windows installer skipped.
)

echo.
echo [encryptTools] Done.
echo Desktop: "%OUT_DIR%\encryptTools.exe"
echo Package: "%OUT_DIR%\encryptTools.zip"
echo CLI:     "%GCM_DIR%\EncryptTools.GcmCli.exe"
if exist "%OUT_DIR%\encryptTools-setup.exe" echo Installer: "%OUT_DIR%\encryptTools-setup.exe"
exit /b 0

:fail
echo.
echo [encryptTools] Build failed.
exit /b 1
