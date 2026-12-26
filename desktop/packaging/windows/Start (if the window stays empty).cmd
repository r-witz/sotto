@echo off
rem Starts Sotto with a simpler way of showing its window.
set GPUI_DISABLE_DIRECT_COMPOSITION=1
start "" "%~dp0sotto.exe"
