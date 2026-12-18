@echo off
setlocal
pushd "%~dp0"
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~1")
if not exist "build\imgui" mkdir build\imgui
set CFG=/Ivendor\imgui /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 %CFG% /c /Fo"build\imgui\\" vendor\imgui\imgui.cpp vendor\imgui\imgui_draw.cpp vendor\imgui\imgui_tables.cpp vendor\imgui\imgui_widgets.cpp || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /I"%SDK%" %CFG% /Fo"build\\" /LD catalog.cpp mod.cpp new_save.cpp pricing_editor.cpp station.cpp shop.cpp shop_catalog.cpp ownership.cpp ownership_api.cpp vehicle_entry.cpp vehicle_cleanup.cpp framework\session_log.cpp build\imgui\*.obj /link /OUT:package\paid_vehicles\paid_vehicles.dll /IMPLIB:build\paid_vehicles.lib || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /Fo"build\\" preview.cpp build\catalog.obj /link /OUT:build\price-preview.exe || exit /b 1
popd
