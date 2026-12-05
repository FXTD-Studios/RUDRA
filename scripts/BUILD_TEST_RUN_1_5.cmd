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

echo.
if "%APP_RC%%CORE_RC%"=="00" (
  echo ALL TESTS PASSED.
) else (
  echo SOME TESTS FAILED: app tests exit %APP_RC%, core tests exit %CORE_RC%. See the logs above.
)
if /i "%MODE%"=="tests" (
  pause
  exit /b 0
)

:start_app
echo Starting RUDRA...
start "" "%B%\app\Release\RUDRA.exe"
endlocal
