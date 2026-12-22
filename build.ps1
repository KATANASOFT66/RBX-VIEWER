param([switch]$Test)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
if ($cmakeCommand) {
    $cmake = $cmakeCommand.Source
} else {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (!(Test-Path $vswhere)) { throw 'Install Visual Studio C++ Desktop Development and CMake tools.' }
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    if (!(Test-Path $cmake)) { throw 'CMake was not found. Add the CMake component in Visual Studio Installer.' }
}
& $cmake -S $root -B "$root\build" -A x64
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }
& $cmake --build "$root\build" --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw 'MSVC build failed.' }
if ($Test) {
    $ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
    & $ctest --test-dir "$root\build" -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
}
Copy-Item "$root\build\Release\RblmViewer.exe" "$root\RblmViewer.exe" -Force
Copy-Item "$root\build\Release\RblmInspect.exe" "$root\RblmInspect.exe" -Force
Write-Host "Built: $root\RblmViewer.exe"
