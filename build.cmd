@echo off
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul
  )
)
where cl >nul 2>&1 || goto missing_tools
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" goto wrong_arch
if not exist build mkdir build
rc /nologo /fo build\app.res src\app.rc || exit /b 1
set "flags=/nologo /std:c++17 /permissive- /utf-8 /W4 /O2 /GL /MT /EHsc /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /Fobuild\"
if /i "%~1"=="visibility" goto visibility
if /i "%~1"=="test" goto tests
cl %flags% src\*.cpp build\app.res /Febuild\StatBar.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /LTCG /OPT:REF /OPT:ICF user32.lib gdi32.lib gdiplus.lib shell32.lib advapi32.lib ole32.lib || exit /b 1
copy /y build\StatBar.exe StatBar.exe >nul || exit /b 1
echo Built "%CD%\StatBar.exe"
exit /b 0

:tests
cl %flags% tests\test.cpp tests\render.cpp src\config.cpp src\metrics.cpp src\cpu_temperature.cpp src\gpu_temperature.cpp src\placement.cpp src\visibility.cpp /Febuild\test.exe /link /LTCG /OPT:REF /OPT:ICF user32.lib gdi32.lib gdiplus.lib advapi32.lib shell32.lib ole32.lib || exit /b 1
build\test.exe
exit /b %ERRORLEVEL%

:visibility
cl %flags% tests\visibility.cpp /Febuild\visibility.exe /link /LTCG /OPT:REF /OPT:ICF user32.lib
exit /b %ERRORLEVEL%

:missing_tools
echo Install Visual Studio with Desktop development with C++.
exit /b 1

:wrong_arch
echo StatBar requires an x64 target. Use a fresh terminal or an x64 Native Tools Command Prompt.
exit /b 1
