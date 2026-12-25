# Run from an x64 Visual Studio developer PowerShell after a Release build.
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $dll = '.\x64\Release\Plugins\ExpeditionPlanner\ExpeditionPlanner.dll'
    if (!(Test-Path -LiteralPath $dll)) { throw 'Build ExpeditionPlanner.sln in Release x64 first.' }
    $options = '/nologo', '/std:c++20', '/utf-8', '/EHsc', '/O2', '/MD'
    & cl.exe @options tests\ExpeditionRouterTests.cpp /Fe:x64\RouterTests.exe /Fo:x64\RouterTests.obj
    if ($LASTEXITCODE) { throw 'Router test compilation failed.' }
    & .\x64\RouterTests.exe
    if ($LASTEXITCODE) { throw 'Router tests failed.' }
    $objects = (Get-ChildItem Plugins\ExpeditionPlanner\Release\imgui*.obj).FullName
    & cl.exe @options /DNDEBUG tests\OverlaySmoke.cpp $objects /Fe:x64\OverlaySmoke.exe /Fo:x64\OverlaySmoke.obj /link /LTCG user32.lib imm32.lib
    if ($LASTEXITCODE) { throw 'Overlay test compilation failed.' }
    & .\x64\OverlaySmoke.exe $dll
    if ($LASTEXITCODE) { throw 'Overlay test failed.' }
} finally {
    Pop-Location
}
