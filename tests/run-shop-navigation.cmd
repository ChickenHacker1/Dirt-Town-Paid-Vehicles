@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~1")
set CFG=/Ivendor\imgui /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" %CFG% /Fo"build\\" /Febuild\shop-navigation.exe tests\shop_navigation.cpp build\shop_catalog.obj build\session_log.obj build\imgui\*.obj || exit /b 1
build\shop-navigation.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" /Fobuild\ownership_check.obj /Febuild\ownership-check.exe tests\ownership.cpp build\catalog.obj build\shop_catalog.obj build\new_save.obj build\session_log.obj build\imgui\*.obj || exit /b 1
build\ownership-check.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" %CFG% /Fobuild\vehicle_cleanup_check.obj /Febuild\vehicle-cleanup-check.exe tests\vehicle_cleanup.cpp build\session_log.obj build\imgui\*.obj || exit /b 1
build\vehicle-cleanup-check.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" /Fobuild\station_ownership_check.obj /Febuild\station-ownership-check.exe tests\station.cpp build\shop_catalog.obj build\session_log.obj || exit /b 1
build\station-ownership-check.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /Fo"build\\" /Febuild\price-overrides-check.exe tests\price_overrides.cpp build\catalog.obj build\shop_catalog.obj || exit /b 1
build\price-overrides-check.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" /Fobuild\new_save_preview.obj /Febuild\new-save-preview.exe tests\new_save_preview.cpp build\catalog.obj build\shop_catalog.obj build\session_log.obj || exit /b 1
build\new-save-preview.exe || exit /b 1
if not exist "build\pricing-fixture" mkdir build\pricing-fixture
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" %CFG% /Fobuild\pricing_sites.obj /Febuild\pricing-fixture\pricing-sites.exe tests\pricing_sites.cpp build\catalog.obj build\station.obj build\shop.obj build\shop_catalog.obj build\ownership.obj build\ownership_api.obj build\vehicle_entry.obj build\vehicle_cleanup.obj build\new_save.obj build\session_log.obj build\imgui\*.obj || exit /b 1
build\pricing-fixture\pricing-sites.exe || exit /b 1
popd
