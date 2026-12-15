@echo off
rem ===========================================================================================
rem  Passkeep - Windows build, deployment, portable archive and Inno Setup installer.
rem
rem  Run from the "x64 Native Tools Command Prompt for VS 2022" (or a later Visual Studio).
rem  Usage:  packaging\windows\build_windows.bat [QtDir] [--tests]
rem    QtDir    Qt kit, e.g. C:\Qt\6.8.3\msvc2022_64 (default: QTDIR variable, else the most
rem             recent C:\Qt\6.*\msvc20*_64)
rem    --tests  also build and run the unit tests
rem
rem  Produces:
rem    dist\Passkeep\                               ready-to-run folder
rem    build-win\Passkeep-<version>-portable.zip    portable version (data next to the program)
rem    build-win\Passkeep-<version>-setup.exe       installer (needs Inno Setup 6)
rem ===========================================================================================
setlocal EnableExtensions EnableDelayedExpansion

set "ROOT=%~dp0..\.."
pushd "%ROOT%" || exit /b 1
set "ROOT=%CD%"
set "BUILD=%ROOT%\build-win"
set "DIST=%ROOT%\dist\Passkeep"
set "QT="
set "TESTS=OFF"

:args
if "%~1"=="" goto args_done
if /i "%~1"=="--tests" (
    set "TESTS=ON"
) else (
    set "QT=%~1"
)
shift
goto args
:args_done

rem --- Visual Studio ------------------------------------------------------------------------
where cl.exe >nul 2>&1
if errorlevel 1 (
    echo [ERREUR] Compilateur Visual C++ introuvable.
    echo          Lancez ce script depuis "x64 Native Tools Command Prompt for VS 2022".
    goto fail
)

rem --- Qt -----------------------------------------------------------------------------------
if "%QT%"=="" if defined QTDIR set "QT=%QTDIR%"
if "%QT%"=="" (
    rem Highest version number, not the last name in alphabetical order (6.10 after 6.9).
    for /f "delims=" %%K in ('powershell -NoProfile -Command "Get-ChildItem C:\Qt -Directory -Filter '6.*' -ErrorAction SilentlyContinue | Sort-Object { try { [version]$_.Name } catch { [version]'0.0' } } | ForEach-Object { Get-ChildItem $_.FullName -Directory -Filter 'msvc20*_64' } | Select-Object -Last 1 -ExpandProperty FullName"') do set "QT=%%K"
)
if "%QT%"=="" (
    echo [ERREUR] Qt introuvable : indiquez son dossier, par exemple
    echo          packaging\windows\build_windows.bat C:\Qt\6.8.3\msvc2022_64
    goto fail
)
if not exist "%QT%\bin\windeployqt.exe" (
    echo [ERREUR] %QT% n'est pas un kit Qt pour MSVC ^(pas de bin\windeployqt.exe^).
    goto fail
)

rem --- CMake and Ninja (those of the Qt installer if they are not in the PATH) -------------
for %%T in ("C:\Qt\Tools\CMake_64\bin" "C:\Qt\Tools\Ninja") do (
    if exist "%%~T" set "PATH=!PATH!;%%~T"
)
where cmake.exe >nul 2>&1 || (
    echo [ERREUR] CMake introuvable : installez-le avec Qt ^(Qt Maintenance Tool, Developer and Designer Tools^).
    goto fail
)
set "GENERATOR=Ninja"
where ninja.exe >nul 2>&1 || set "GENERATOR=NMake Makefiles"

rem --- Version ------------------------------------------------------------------------------
set "VERSION="
for /f "tokens=2" %%V in ('findstr /r /c:"^ *VERSION [0-9]" "%ROOT%\CMakeLists.txt"') do (
    if not defined VERSION set "VERSION=%%V"
)
if not defined VERSION (
    echo [ERREUR] Version introuvable dans CMakeLists.txt.
    goto fail
)

echo.
echo === Passkeep %VERSION% ===
echo Qt        : %QT%
echo Generateur: %GENERATOR%
echo.

rem --- Build --------------------------------------------------------------------------------
cmake -S "%ROOT%" -B "%BUILD%" -G "%GENERATOR%" -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH="%QT%" -DPASSKEEP_BUILD_TESTS=%TESTS% || goto fail
cmake --build "%BUILD%" --config Release || goto fail

if /i "%TESTS%"=="ON" (
    echo.
    echo --- Tests ---
    set "PATH=%QT%\bin;!PATH!"
    pushd "%BUILD%"
    set "QT_QPA_PLATFORM=offscreen"
    ctest --output-on-failure -C Release || (popd & goto fail)
    set "QT_QPA_PLATFORM="
    popd
)

rem --- Deployment ---------------------------------------------------------------------------
if exist "%DIST%" rmdir /s /q "%DIST%"
mkdir "%DIST%" || goto fail
copy /y "%BUILD%\passkeep.exe" "%DIST%\" >nul || goto fail

rem The QML of the built module only: the camera page of Android (Qt Multimedia) is not part of it.
"%QT%\bin\windeployqt.exe" --release --qmldir "%BUILD%\Passkeep" --no-compiler-runtime ^
    --translations fr --no-system-d3d-compiler --no-opengl-sw "%DIST%\passkeep.exe" || goto fail

rem Visual C++ runtime next to the program: no separate installation needed.
set "CRT="
if defined VCToolsRedistDir (
    for /d %%D in ("%VCToolsRedistDir%x64\Microsoft.VC*.CRT") do set "CRT=%%~D"
)
if defined CRT (
    copy /y "%CRT%\*.dll" "%DIST%\" >nul
) else (
    echo [ATTENTION] Runtime Visual C++ introuvable ^(VCToolsRedistDir^) : il devra etre installe sur les PC cibles.
)

copy /y "%ROOT%\LICENSE" "%DIST%\LICENSE.txt" >nul
copy /y "%ROOT%\third_party\monocypher\LICENCE.md" "%DIST%\LICENCE-Monocypher.txt" >nul

rem --- Portable archive ---------------------------------------------------------------------
rem portable.txt next to passkeep.exe: the vault and the settings go to the "data" folder beside
rem the program (USB key) instead of %APPDATA%.
set "PORTABLE=%BUILD%\portable\Passkeep"
if exist "%BUILD%\portable" rmdir /s /q "%BUILD%\portable"
xcopy /e /i /q /y "%DIST%" "%PORTABLE%" >nul || goto fail
> "%PORTABLE%\portable.txt" echo Passkeep portable : le coffre est enregistre dans le dossier data, a cote de passkeep.exe.
set "ZIP=%BUILD%\Passkeep-%VERSION%-portable.zip"
if exist "%ZIP%" del /q "%ZIP%"
powershell -NoProfile -Command "Compress-Archive -Path '%BUILD%\portable\Passkeep' -DestinationPath '%ZIP%'" || goto fail
echo Version portable : %ZIP%

rem --- Installer ----------------------------------------------------------------------------
set "ISCC="
for %%I in (ISCC.exe) do set "ISCC=%%~$PATH:I"
if "%ISCC%"=="" if exist "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if "%ISCC%"=="" if exist "%ProgramFiles%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if "%ISCC%"=="" if exist "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if "%ISCC%"=="" (
    echo [ATTENTION] Inno Setup 6 introuvable : pas d'installateur, seulement le dossier et la version portable.
    goto done
)
"%ISCC%" /Q /DAppVersion=%VERSION% /DSourceDir="%DIST%" /DOutputDir="%BUILD%" "%ROOT%\packaging\windows\passkeep.iss" || goto fail
echo Installateur : %BUILD%\Passkeep-%VERSION%-setup.exe

:done
echo Dossier pret a l'emploi : %DIST%
popd
endlocal
exit /b 0

:fail
echo.
echo *** Echec de la construction ***
popd
endlocal
exit /b 1
