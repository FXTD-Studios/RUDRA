@echo off
rem RUDRA: build the app and start it (15 Dec 2026).
rem   scripts\BUILD_AND_RUN.cmd           build RUDRA (Release, build\native_gate_b) and start it
rem   scripts\BUILD_AND_RUN.cmd tests     build, run the app and core tests, then start it (BUILD_TEST_RUN_1_5.cmd)
rem   scripts\BUILD_AND_RUN.cmd run       start the last build, do not build
rem   scripts\BUILD_AND_RUN.cmd fresh     configure build\native_gate_b again from scratch, then build and start
rem Logs go to "Claude outputs": configure.log, build.log.
setlocal
cd /d "%~dp0\.."
set "MODE=%~1"
set "B=build\native_gate_b"
set "EXE=%B%\app\Release\RUDRA.exe"
set "LOGS=Claude outputs"
set "DEPS=%CD%\tmp\native_deps"
set "QT=%DEPS%\Qt\6.8.3\msvc2022_64"
set "CMAKE=C:\Program Files\CMake\bin\cmake.exe"
if not exist "%CMAKE%" set "CMAKE=cmake"
if not exist "%LOGS%" mkdir "%LOGS%"

if /i "%MODE%"=="run" goto start_app
if /i "%MODE%"=="tests" (
  call "%~dp0BUILD_TEST_RUN_1_5.cmd"
  exit /b %errorlevel%
)

rem A running RUDRA.exe locks the file and the link fails (LNK1104). Offer to close it first.
tasklist /fi "imagename eq RUDRA.exe" 2>nul | find /i "RUDRA.exe" >nul
if not errorlevel 1 (
  echo RUDRA is running. It has to be closed before the build can replace RUDRA.exe.
  choice /c YN /m "Close it now (unsaved work in it is lost)"
  if errorlevel 2 (
    echo Close RUDRA yourself, then run this again.
    pause
    exit /b 1
  )
  taskkill /im RUDRA.exe /f >nul
  timeout /t 2 /nobreak >nul
)

rem Configure when the build folder is missing, or when asked to start fresh.
if /i "%MODE%"=="fresh" if exist "%B%\CMakeCache.txt" del /q "%B%\CMakeCache.txt"
if exist "%B%\CMakeCache.txt" goto build
if not exist "%QT%\bin\qsb.exe" (
  echo The native dependencies are not in tmp\native_deps. Fetch them once with:
  echo   powershell -ExecutionPolicy Bypass -File scripts\NATIVE_GATE_B.ps1
  pause
  exit /b 1
)
echo [1/3] Configuring %B% ...  log: %LOGS%\configure.log
"%CMAKE%" -S native -B %B% -G "Visual Studio 18 2026" -A x64 ^
  -DRUDRA_BUILD_APP=ON -DRUDRA_BUILD_CLI=ON -DRUDRA_BUILD_TESTS=ON -DRUDRA_BUILD_HDR_PROBE=ON ^
  -DRUDRA_WITH_OPENCV=ON -DRUDRA_WITH_OCIO=ON -DRUDRA_WITH_OPENEXR=ON ^
  "-DCMAKE_PREFIX_PATH=%QT%" ^
  "-DOpenCV_DIR=%DEPS%\opencv-4.10.0\opencv\build\x64\vc16\lib" ^
  "-DOpenColorIO_DIR=%DEPS%\ocio-2.5.2\lib\cmake\OpenColorIO" > "%LOGS%\configure.log" 2>&1
if errorlevel 1 (
  echo CONFIGURE FAILED:
  findstr /i /c:"CMake Error" /c:"error" "%LOGS%\configure.log"
  pause
  exit /b 1
)

:build
echo [2/3] Building RUDRA (Release) ...  log: %LOGS%\build.log
"%CMAKE%" --build %B% --config Release --target RUDRA -- /m /v:m > "%LOGS%\build.log" 2>&1
if errorlevel 1 (
  echo BUILD FAILED. The errors:
  findstr /i /c:" error " /c:"error C" /c:"error LNK" /c:"CMake Error" "%LOGS%\build.log"
  pause
  exit /b 1
)
echo       Built.

rem A new build folder has no Qt DLLs beside the app yet: copy them in.
if not exist "%B%\app\Release\Qt6Core.dll" (
  echo       Copying the Qt DLLs beside RUDRA.exe ...
  "%QT%\bin\windeployqt.exe" --release --no-translations --no-compiler-runtime "%EXE%" >nul
)

:start_app
if not exist "%EXE%" (
  echo No build at %EXE%. Run this script without "run" to build it first.
  pause
  exit /b 1
)
echo [3/3] Starting RUDRA ...
start "" /d "%CD%\%B%\app\Release" "%CD%\%EXE%"
endlocal
