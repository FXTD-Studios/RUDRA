@echo off
rem RUDRA 1.5 (5 Dec 2026): build the app and its tests in build\native_gate_b (Release), run the tests, start the app.
rem   BUILD_TEST_RUN_1_5.cmd          build, run every test, then start RUDRA
rem   BUILD_TEST_RUN_1_5.cmd app      build RUDRA only and start it (no tests)
rem   BUILD_TEST_RUN_1_5.cmd tests    build and run the tests, do not start the app
rem Logs go to "Claude outputs": build_1_5.log, app_tests_1_5.log, core_tests_1_5.log.
setlocal
cd /d "%~dp0\.."
set "CMAKE=C:\Program Files\CMake\bin\cmake.exe"
if not exist "%CMAKE%" set "CMAKE=cmake"
set "B=build\native_gate_b"
set "LOGS=Claude outputs"
if not exist "%LOGS%" mkdir "%LOGS%"
set "MODE=%~1"

set "TARGETS=--target RUDRA rudra_app_tests rudra_tests"
if /i "%MODE%"=="app" set "TARGETS=--target RUDRA"

rem 9 Dec 2026: scripts\NATIVE_GATE_B.ps1 configures this folder with the tests and the CLI off, and then the
rem build below stopped with MSB1009 (rudra_app_tests.vcxproj not in the build). Turn them back on first; the
rem rest of the cache (generator, Qt, the probe) stays as it is.
findstr /b /c:"RUDRA_BUILD_TESTS:BOOL=ON" "%B%\CMakeCache.txt" >nul 2>&1 && findstr /b /c:"RUDRA_BUILD_CLI:BOOL=ON" "%B%\CMakeCache.txt" >nul 2>&1
if errorlevel 1 (
  echo [0/3] Turning the tests and the CLI back on in %B% ^(NATIVE_GATE_B.ps1 turns them off^)...
  "%CMAKE%" -S native -B %B% -DRUDRA_BUILD_TESTS=ON -DRUDRA_BUILD_CLI=ON > "%LOGS%\configure_1_5.log" 2>&1
  if errorlevel 1 (
    echo CONFIGURE FAILED. See %LOGS%\configure_1_5.log
    pause
    exit /b 1
  )
)
echo [1/3] Building (%B%, Release)...  log: %LOGS%\build_1_5.log
"%CMAKE%" --build %B% --config Release %TARGETS% -- /m /v:m > "%LOGS%\build_1_5.log" 2>&1
if errorlevel 1 (
  echo BUILD FAILED. The errors:
  findstr /i /c:" error " /c:"error C" /c:"error LNK" /c:"CMake Error" "%LOGS%\build_1_5.log"
  pause
  exit /b 1
)
echo       Built.

if /i "%MODE%"=="app" goto start_app

rem 7 Dec 2026: the tests load DLLs that are not all beside them: OpenCV sits beside the app only, so the core tests
rem stopped with 0xC0000135 (-1073741515, a DLL missing). A conda environment's folders on PATH (the "(base)" prompt)
rem can hand them an older copy of a DLL they share, which stops them with 0xC0000139 (-1073741511, an entry point
rem missing). So the tests run with the build's own DLL folders first and conda's folders taken off PATH. The app is
rem started afterwards with the PATH as it was.
set "PATH_BEFORE=%PATH%"
set "TESTPATH=%CD%\%B%\app\Release;%CD%\%B%\tests\Release"
rem 12 Dec 2026: the ffmpeg RUDRA ships (beside the app) comes first, so the tests read movies as the app does. The
rem app puts it first itself (use_bundled_tools); without this the tests took the first ffmpeg on PATH, a 2025 git
rem build that writes an 8-bit file when asked for 10 bits.
if exist "%B%\app\Release\ffmpeg\ffmpeg.exe" set "TESTPATH=%CD%\%B%\app\Release\ffmpeg;%TESTPATH%"
if exist "tmp\native_deps\opencv-4.10.0\opencv\build\x64\vc16\bin\opencv_world4100.dll" set "TESTPATH=%TESTPATH%;%CD%\tmp\native_deps\opencv-4.10.0\opencv\build\x64\vc16\bin"
if exist "tmp\native_deps\ocio-2.5.2\bin" set "TESTPATH=%TESTPATH%;%CD%\tmp\native_deps\ocio-2.5.2\bin"
if exist "tmp\native_deps\Qt\6.8.3\msvc2022_64\bin\Qt6Core.dll" set "TESTPATH=%TESTPATH%;%CD%\tmp\native_deps\Qt\6.8.3\msvc2022_64\bin"
set "CLEANPATH="
for /f "usebackq delims=" %%P in (`powershell -NoProfile -Command "($env:PATH -split ';' | Where-Object { $_ -and ($_ -notmatch '(?i)\\(ana|mini)conda|\\miniforge|\\mambaforge|\\conda\\envs') }) -join ';'"`) do set "CLEANPATH=%%P"
if not defined CLEANPATH set "CLEANPATH=%PATH%"
set "PATH=%TESTPATH%;%CLEANPATH%"
set "CONDA_PREFIX="

echo [2/3] App tests (about 4 minutes)...  log: %LOGS%\app_tests_1_5.log
rem Off screen when Qt's offscreen plugin is there, so the test windows do not flash up.
if exist "%B%\app\Release\platforms\qoffscreen.dll" set "QT_QPA_PLATFORM=offscreen"
"%B%\app\Release\rudra_app_tests.exe" --gtest_brief=1 > "%LOGS%\app_tests_1_5.log" 2>&1
set "APP_RC=%errorlevel%"
set "QT_QPA_PLATFORM="
findstr /c:"[  PASSED  ]" /c:"[  FAILED  ]" /c:"[  SKIPPED ]" "%LOGS%\app_tests_1_5.log"

echo [3/3] Core tests...  log: %LOGS%\core_tests_1_5.log
"%B%\tests\Release\rudra_tests.exe" --gtest_brief=1 > "%LOGS%\core_tests_1_5.log" 2>&1
set "CORE_RC=%errorlevel%"
findstr /c:"[  PASSED  ]" /c:"[  FAILED  ]" "%LOGS%\core_tests_1_5.log"

rem A test program that did not start: which DLL (Claude outputs\dll_check_1_5.txt), with the PATH the tests had.
set "DLLCHECK="
if "%APP_RC%"=="-1073741515" set "DLLCHECK=1"
if "%APP_RC%"=="-1073741511" set "DLLCHECK=1"
if "%CORE_RC%"=="-1073741515" set "DLLCHECK=1"
if "%CORE_RC%"=="-1073741511" set "DLLCHECK=1"
if defined DLLCHECK if exist "tmp\DLL_CHECK_1_5.ps1" powershell -NoProfile -ExecutionPolicy Bypass -File tmp\DLL_CHECK_1_5.ps1 "%B%\app\Release\rudra_app_tests.exe" "%B%\tests\Release\rudra_tests.exe"
set "PATH=%PATH_BEFORE%"

echo.
if "%APP_RC%%CORE_RC%"=="00" (
  echo ALL TESTS PASSED.
) else (
  echo SOME TESTS FAILED: app tests exit %APP_RC%, core tests exit %CORE_RC%. See the logs above.
  if "%APP_RC%"=="-1073741515" echo   app tests: did not start, a DLL is missing ^(0xC0000135^)
  if "%APP_RC%"=="-1073741511" echo   app tests: did not start, a DLL on PATH is the wrong version ^(0xC0000139^)
  if "%CORE_RC%"=="-1073741515" echo   core tests: did not start, a DLL is missing ^(0xC0000135^)
  if "%CORE_RC%"=="-1073741511" echo   core tests: did not start, a DLL on PATH is the wrong version ^(0xC0000139^)
)
if /i "%MODE%"=="tests" (
  pause
  exit /b 0
)

:start_app
echo Starting RUDRA...
start "" "%B%\app\Release\RUDRA.exe"
endlocal
