# build.ps1 — build + test on Windows without CMake.
#
# Picks a threads-capable g++. The classic MinGW.org compiler at C:\MinGW uses
# the win32 threading model and lacks std::thread, so we prefer a MinGW-w64
# (posix threads) g++ if one is present.
#
# Usage:
#   .\build.ps1            # build lob.exe + tests, then run tests
#   .\build.ps1 -Run       # also run a 100k benchmark afterwards

param([switch]$Run)

$ErrorActionPreference = "Stop"

$candidates = @(
    "C:\mingw64\bin\g++.exe",
    "C:\msys64\mingw64\bin\g++.exe"
)
$cxx = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $cxx) {
    # fall back to whatever g++ is on PATH
    $onPath = (Get-Command g++ -ErrorAction SilentlyContinue).Source
    if ($onPath) { $cxx = $onPath }
}
if (-not $cxx) { throw "No g++ found. Install MinGW-w64 (posix threads) or use CMake." }

Write-Host "Using compiler: $cxx"

$flags = @("-std=c++17","-O2","-Wall","-Wextra","-pthread","-Iinclude")
New-Item -ItemType Directory -Force -Path build | Out-Null

Write-Host "Building lob.exe ..."
& $cxx @flags src/main.cpp src/order_book.cpp -o build/lob.exe -pthread
if ($LASTEXITCODE -ne 0) { throw "lob build failed" }

Write-Host "Building tests ..."
& $cxx @flags -Itests tests/test_main.cpp tests/test_blocking_queue.cpp tests/test_order_book.cpp src/order_book.cpp -o build/lob_tests.exe -pthread
if ($LASTEXITCODE -ne 0) { throw "test build failed" }

Write-Host "`nRunning tests ..."
& build/lob_tests.exe
if ($LASTEXITCODE -ne 0) { throw "tests failed" }

if ($Run) {
    Write-Host "`nRunning 100k benchmark ..."
    & build/lob.exe --orders 100000 --producers 2
}
