@echo off
set IDF_PATH=C:\Espressif\frameworks\esp-idf-v5.4
set PYTHON=C:\Espressif\python_env\idf5.4_py3.11_env\Scripts\python.exe

%PYTHON% -m esp_idf_monitor -p COM6 -b 115200 --toolchain-prefix riscv32-esp-elf- --target esp32c3 build\temp_sensor.elf
pause
