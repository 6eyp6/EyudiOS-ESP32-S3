@echo off
setlocal EnableDelayedExpansion
chcp 65001 >nul
cd /d "%~dp0"
title EyudiOS - EyuMirror Desktop App

echo ========================================================
echo   EyudiOS EyuMirror Masaustu Uygulamasi
echo ========================================================
echo.

:: 1. Python 3.7+ kurulumunu algila
set "PY_CMD="
python -c "import sys; sys.exit(0 if sys.version_info >= (3, 7) else 1)" >nul 2>&1
if "%errorlevel%"=="0" (
    set "PY_CMD=python"
    goto :python_found
)

py -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 7) else 1)" >nul 2>&1
if "%errorlevel%"=="0" (
    set "PY_CMD=py -3"
    goto :python_found
)

echo [HATA] Python 3.7+ bulunamadi!
echo Lutfen https://www.python.org/downloads/ adresinden Python 3 kurun
echo ve kurulum sirasinda "Add Python to PATH" secenegini isaretleyin.
echo.
pause
exit /b 1

:python_found
for /f "delims=" %%v in ('%PY_CMD% --version 2^>^&1') do set "PY_VER=%%v"
echo [OK] %PY_VER% bulundu - komut: %PY_CMD%

:: 2. Eksik kutuphaneleri kontrol et (PyQt5 ve pyserial)
set "MISSING_PKGS="

%PY_CMD% -c "import PyQt5" >nul 2>&1
if not "%errorlevel%"=="0" set "MISSING_PKGS=!MISSING_PKGS! PyQt5"

%PY_CMD% -c "import serial, serial.tools.list_ports" >nul 2>&1
if not "%errorlevel%"=="0" set "MISSING_PKGS=!MISSING_PKGS! pyserial"

if "!MISSING_PKGS!"=="" (
    echo [OK] Gerekli kutuphaneler hazir: PyQt5, pyserial
    goto :deps_ready
)

echo [KURULUM] Eksik Python kutuphaneleri yukleniyor:!MISSING_PKGS!
echo.

%PY_CMD% -m pip --version >nul 2>&1
if not "%errorlevel%"=="0" (
    echo [KURULUM] pip etkinlestiriliyor...
    %PY_CMD% -m ensurepip --upgrade
)

%PY_CMD% -m pip install --upgrade!MISSING_PKGS!
if not "%errorlevel%"=="0" (
    echo.
    echo [HATA] Kutuphane kurulumu basarisiz oldu!
    echo Internet baglantinizi kontrol edin veya manuel kurun:
    echo   %PY_CMD% -m pip install PyQt5 pyserial
    echo.
    pause
    exit /b 1
)

echo.
echo [OK] Tum gerekli kutuphaneler basariyla kuruldu.

:deps_ready
if "%~1"=="--check" exit /b 0

:: 3. EyuMirror istemcisini baslat
if not exist "eyu_mirror.py" (
    echo [HATA] eyu_mirror.py dosyasi bulunamadi!
    pause
    exit /b 1
)

echo.
echo [BASLATILIYOR] eyu_mirror.py aciliyor...
%PY_CMD% "eyu_mirror.py"
set "APP_ERR=%errorlevel%"

if not "%APP_ERR%"=="0" (
    echo.
    echo [HATA] Uygulama hata kodu ile kapandi: %APP_ERR%
    pause
    exit /b %APP_ERR%
)

endlocal
