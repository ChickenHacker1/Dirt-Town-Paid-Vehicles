@echo off
setlocal
pushd "%~dp0.."
cl /nologo /std:c++17 /EHsc /MT /utf-8 /Fo"build\\" /Febuild\workshop-sync.exe tests\workshop_sync.cpp build\workshop.obj build\session_log.obj || exit /b 1
popd
