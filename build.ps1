param(
    [switch]$AmpOnly,
    [switch]$Test,
    [string]$BuildDir = "build"
)
$ErrorActionPreference = 'Stop'
$buildPath = Join-Path $PSScriptRoot $BuildDir
$releasePath = Join-Path $PSScriptRoot "Release"
$withLink = if ($AmpOnly) { "OFF" } else { "ON" }
$withTests = if ($Test) { "ON" } else { "OFF" }

cmake -S $PSScriptRoot -B $buildPath -G "Visual Studio 17 2022" -A x64 "-DFJORD_BUILD_LINK=$withLink" "-DFJORD_TESTS=$withTests"
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed" }
cmake --build $buildPath --config Release --parallel 5
if ($LASTEXITCODE -ne 0) { throw "C++ build failed" }
if ($Test) {
    ctest --test-dir $buildPath -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Processor tests failed" }
}
$products = @{ FjordAmp = "Blessed" }
if (-not $AmpOnly) { $products.FjordLink = "Fjord Link" }
New-Item -ItemType Directory -Force -Path $releasePath | Out-Null
foreach ($target in $products.Keys) {
    $name = $products[$target]
    $artifacts = Join-Path $buildPath "${target}_artefacts/Release"
    $vst = Join-Path $artifacts "VST3/$name.vst3/Contents/x86_64-win/$name.vst3"
    $standalone = Join-Path $artifacts "Standalone/$name.exe"
    Copy-Item -LiteralPath $vst -Destination $releasePath
    Copy-Item -LiteralPath $standalone -Destination $releasePath
}
Get-ChildItem -LiteralPath $releasePath -File | Select-Object Name, Length
