@echo off
setlocal
cd /d "%~dp0"

set "VCVARS="
if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
) else if exist "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvars64.bat"
) else (
    echo [ERROR] Could not find vcvars64.bat. Install Visual Studio Build Tools with C++ x64.
    exit /b 1
)

call "%VCVARS%" >nul
if not exist build mkdir build

echo [Vicefart] Compiling Vicefart.asi (x64 Release)...
cl /nologo /std:c++17 /O2 /W3 /EHsc /utf-8 /MT /LD ^
   /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ^
   /Isrc /Isdk\inc ^
   src\config.cpp src\data_catalog.cpp src\features.cpp src\game_helpers.cpp src\jobs.cpp src\visuals.cpp src\vehicle_extras.cpp src\world_life.cpp src\sandbox_and_builds.cpp src\story_stats.cpp src\world_hooks.cpp src\restricted_port.cpp src\wardrobe_and_body.cpp src\drivetrain_lite.cpp src\ttpf.cpp src\preview_cache.cpp src\menu_builder.cpp src\ui_renderer.cpp src\dllmain.cpp ^
   /Fo:build\ /Fe:build\Vicefart.asi ^
   /link /MACHINE:X64 sdk\lib\ViceHook.lib user32.lib

if errorlevel 1 (
    echo [ERROR] Build failed.
    exit /b 1
)

echo [OK] Built build\Vicefart.asi
