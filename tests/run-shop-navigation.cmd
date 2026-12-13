@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~1")
set CFG=/Ivendor\imgui /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" %CFG% /Fo"build\\" /Febuild\shop-navigation.exe tests\shop_navigation.cpp build\shop_catalog.obj build\station.obj build\session_log.obj build\imgui\*.obj || exit /b 1
build\shop-navigation.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" /Fo"build\\" /Febuild\ownership-check.exe tests\ownership.cpp build\session_log.obj || exit /b 1
build\ownership-check.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" /Fobuild\station_ownership_check.obj /Febuild\station-ownership-check.exe tests\station.cpp build\shop_catalog.obj build\session_log.obj || exit /b 1
build\station-ownership-check.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /Fo"build\\" /Febuild\price-overrides-check.exe tests\price_overrides.cpp build\catalog.obj build\shop_catalog.obj || exit /b 1
build\price-overrides-check.exe || exit /b 1
popd
