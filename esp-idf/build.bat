@echo off
echo ========================================
echo  ESP32-C3 BME280 Sensor - Build
echo ========================================
echo.

:: ---- ESP-IDF Environment (manual paths) ----
set IDF_PATH=C:\Espressif\frameworks\esp-idf-v5.4
set IDF_TOOLS_PATH=C:\Espressif

:: Python (ESP-IDF virtualenv)
set IDF_PYTHON_ENV=C:\Espressif\python_env\idf5.4_py3.11_env\Scripts
set IDF_PYTHON=%IDF_PYTHON_ENV%\python.exe

:: Tools paths
set IDF_PYTHON_BASE=C:\Espressif\tools\idf-python\3.11.2
set IDF_CMAKE=C:\Espressif\tools\cmake\3.30.2\bin
set IDF_NINJA=C:\Espressif\tools\ninja\1.12.1
set IDF_GIT=C:\Espressif\tools\idf-git\2.44.0\cmd
set IDF_RISCV=C:\Espressif\tools\riscv32-esp-elf\esp-14.2.0_20250730\riscv32-esp-elf\bin
set IDF_CCACHE=C:\Espressif\tools\ccache\4.12.1
set IDF_EXE=C:\Espressif\tools\idf-exe\1.0.3

:: Build PATH
set PATH=%IDF_PYTHON_ENV%;%IDF_PYTHON_BASE%;%IDF_CMAKE%;%IDF_NINJA%;%IDF_GIT%;%IDF_RISCV%;%IDF_CCACHE%;%IDF_EXE%;%IDF_PATH%\tools;%PATH%

:: Clear Python conflicts
set PYTHONPATH=
set PYTHONHOME=
set PYTHONNOUSERSITE=True

:: Verify Python
echo Checking Python...
%IDF_PYTHON% --version
if errorlevel 1 (
    echo ERROR: Python not found!
    pause
    exit /b 1
)

echo.
cd /d %~dp0

:: Clean old build (new config needs fresh build)
if exist sdkconfig del sdkconfig
if exist build rmdir /s /q build

echo [1/3] Setting target to ESP32-C3...
%IDF_PYTHON% %IDF_PATH%\tools\idf.py set-target esp32c3
if errorlevel 1 (
    echo ERROR: set-target failed!
    pause
    exit /b 1
)

echo.
echo [2/3] Building...
%IDF_PYTHON% %IDF_PATH%\tools\idf.py build
if errorlevel 1 (
    echo ERROR: Build failed!
    pause
    exit /b 1
)

echo.
echo ========================================
echo  Build OK! Ready to flash.
echo ========================================
echo.
echo [3/3] Flashing to COM6 and starting monitor...
echo (Press Ctrl+] to exit monitor)
echo.
%IDF_PYTHON% %IDF_PATH%\tools\idf.py -p COM6 flash monitor

pause
