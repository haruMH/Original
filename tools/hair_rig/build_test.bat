@echo off
rem Build and run the hair_sway unit test (VS2022 Enterprise)
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
set OUT=%TEMP%\hair_sway_test
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++17 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /utf-8 /I "%~dp0..\..\Source\Graphics" /I "%~dp0..\..\Source\Core" /Fo"%OUT%\\" /Fe"%OUT%\hair_sway_test.exe" "%~dp0hair_sway_test.cpp" || exit /b 1
"%OUT%\hair_sway_test.exe" %*
