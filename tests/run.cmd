@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
set "locator=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "tokens=*" %%i in ('"%locator%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set "vs=%%i"
if not defined vs exit /b 1
call "%vs%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64 -host_arch=x64 || exit /b 1
if not exist build\tests mkdir build\tests
cl /nologo /std:c++latest /permissive- /EHsc /utf-8 /W4 /Isrc /Itests /FIstandin.h /Fobuild\tests\ /Febuild\tests\regression.exe tests\regression.cpp src\HookAirProbe.cpp src\HookTrajectory.cpp src\Settings.cpp || exit /b 1
build\tests\regression.exe || exit /b 1
python -B -X utf8 tests\fixtures.py || exit /b 1
for %%t in (test_scene test_contact test_timing test_switch test_velocity test_surface test_power) do (
    cl /nologo /std:c++latest /permissive- /EHsc /utf-8 /W3 /DNOMINMAX /UNDEBUG /Isrc /Ibuild\tests /Fobuild\tests\ /Febuild\tests\%%t.exe tests\%%t.cpp || exit /b 1
    build\tests\%%t.exe || exit /b 1
)
build\tests\test_scene.exe build\tests\sample.nwr || exit /b 1
