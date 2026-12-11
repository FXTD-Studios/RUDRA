@echo off
rem 1.5 UI pass (4 Dec 2026): rebuild the RUDRA app in build\native_gate_b and start it.
cd /d "%~dp0\.."
echo Building RUDRA (build\native_gate_b, Release)...
"C:\Program Files\CMake\bin\cmake.exe" --build build\native_gate_b --config Release --target RUDRA -- /m /v:m > "Claude outputs\ui15_build.log" 2>&1
if errorlevel 1 (
  echo BUILD FAILED - see "Claude outputs\ui15_build.log"
  type "Claude outputs\ui15_build.log" | findstr /i "error"
  pause
  exit /b 1
)
echo Built. Starting RUDRA 1.5...
start "" "build\native_gate_b\app\Release\RUDRA.exe"
