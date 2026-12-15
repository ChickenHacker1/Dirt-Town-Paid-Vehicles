@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "GAME=E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe") else (set "GAME=%~f1")
if "%~2"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~f2")
set "PROBE=build\shipping"
if not exist "%PROBE%" mkdir "%PROBE%"
python tests\native_preflight.py "%GAME%" || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /I"%SDK%" /LD /Fo"%PROBE%\\" tests\shipping_loader.cpp /link /OUT:"%PROBE%\version.dll" /IMPLIB:"%PROBE%\version.lib" || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /I"%SDK%" /Fo"%PROBE%\\" /Fe"%PROBE%\shipping-probe.exe" tests\shipping_probe.cpp catalog.cpp || exit /b 1
rem The probe's process image determines its game root. Keep each launch in its own clean directory.
python -c "import shutil, subprocess, sys, tempfile; from pathlib import Path; source = Path(sys.argv[1]); fixture = tempfile.TemporaryDirectory(prefix='paid-vehicles-shipping-', dir=source.resolve()); root = Path(fixture.name); probe = shutil.copy2(source / 'shipping-probe.exe', root); shutil.copy2(source / 'version.dll', root); result = subprocess.call([probe, *filter(None, sys.argv[2:])]); fixture.cleanup(); sys.exit(result)" "%PROBE%" "%GAME%" package\paid_vehicles\paid_vehicles.dll "%~3" "%~4" "%~5"
exit /b %errorlevel%
