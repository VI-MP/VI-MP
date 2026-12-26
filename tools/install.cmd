@echo off
rem tools\install.cmd <larp root>: copies vimp.asi and vimp.ini into <larp root>\mods.
setlocal
set "ROOT=%~dp0.."
set "LARP=%~1"
if "%LARP%"=="" set "LARP=C:\larp"
if not exist "%LARP%\bin\larp.exe" (echo no larp.exe in "%LARP%\bin" & exit /b 1)
if not exist "%LARP%\mods" mkdir "%LARP%\mods"
rem The host is inside vimp.asi: with a ViceHook.dll there too, larp leaves vimp.asi to it.
if exist "%LARP%\mods\ViceHook.dll" (echo take "%LARP%\mods\ViceHook.dll" out first ^(VI:MP no longer uses it^) & exit /b 1)
copy /y "%ROOT%\build\client\Release\vimp.asi" "%LARP%\mods\" >nul || exit /b 1
if not exist "%LARP%\mods\vimp.ini" copy /y "%ROOT%\client\vimp.ini.example" "%LARP%\mods\vimp.ini" >nul
echo Installed in %LARP%\mods: vimp.asi, vimp.ini
