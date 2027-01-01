@echo off
rem SPDX-License-Identifier: GPL-2.0-or-later
setlocal
cd /d "%~dp0"
if not defined OBS_HOME set "OBS_HOME=C:\Program Files\obs-studio"
if not defined OBS_SOURCE set "OBS_SOURCE=%CD%\.build\obs"
if not exist "%OBS_SOURCE%\libobs\obs.h" exit /b 2
if not exist "%OBS_HOME%\bin\64bit\obs.dll" exit /b 2
if not defined VCToolsInstallDir (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not defined VCToolsInstallDir exit /b 2
if not exist .build\obj mkdir .build\obj
if not exist dist\face-tracker\bin\64bit mkdir dist\face-tracker\bin\64bit
echo #pragma once> .build\obj\obsconfig.h
echo LIBRARY obs.dll> .build\obj\obs.def
echo EXPORTS>> .build\obj\obs.def
powershell -NoProfile -Command "dumpbin /nologo /exports (Join-Path $env:OBS_HOME 'bin/64bit/obs.dll') | ForEach-Object { if ($_ -cmatch '^\s+\d+\s+[A-F0-9]+\s+[A-F0-9]{8}\s+(\w+)') { $Matches[1] } } | Add-Content .build/obj/obs.def"
lib /nologo /def:.build\obj\obs.def /machine:x64 /out:.build\obj\obs.lib || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /MT /LD /I"%OBS_SOURCE%\libobs" /I.build\obj /Fo.build\obj\ face-tracker.cpp /link /out:dist\face-tracker\bin\64bit\face-tracker.dll /implib:.build\obj\face-tracker.lib .build\obj\obs.lib windowsapp.lib || exit /b 1
if not exist dist\face-tracker\data mkdir dist\face-tracker\data
if /i "%~1"=="benchmark" cl /nologo /std:c++20 /EHsc /O2 /MT /I"%OBS_SOURCE%\libobs" /I.build\obj /Fo.build\obj\ benchmark.cpp /link /out:.build\benchmark.exe .build\obj\obs.lib
