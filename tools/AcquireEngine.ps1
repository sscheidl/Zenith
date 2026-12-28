<#
.SYNOPSIS
Builds the pinned TAUREON MIDI Engine revision and installs it into a private prefix.

.DESCRIPTION
Fetches exactly the revision named in cmake/engine-revision.txt, verifies it, builds
the requested configurations, optionally runs the engine's own hardware-free tests and
writes the revision stamp that cmake/ZenithEngine.cmake checks. Nothing outside
-WorkRoot and -Prefix is changed and no MIDI device is opened.

The Windows MIDI Services transport is left out: milestone 1 links the Core component
only. The same pattern is used by the D-50 librarian.
#>
[CmdletBinding()]
param(
    [string]$Prefix,
    [string]$WorkRoot,
    [string[]]$Configuration = @('Debug', 'Release'),
    [string]$Generator = 'Visual Studio 17 2022',
    [switch]$RunEngineTests
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
if (-not $Prefix) { $Prefix = Join-Path $projectRoot 'build/engine' }
if (-not $WorkRoot) { $WorkRoot = Join-Path $projectRoot 'build/engine-work' }
$repository = 'https://github.com/sscheidl/TAUREON-Synth-Tool-V4.git'
$revision = (Get-Content (Join-Path $projectRoot 'cmake/engine-revision.txt') -TotalCount 1).Trim()

function Invoke-Checked {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}

$source = Join-Path $WorkRoot 'source'
$build = Join-Path $WorkRoot 'build'
if (-not (Test-Path (Join-Path $source '.git'))) {
    Invoke-Checked git @('init', '--quiet', $source)
}
Invoke-Checked git @('-C', $source, 'fetch', '--quiet', '--depth', '1', $repository, $revision)
Invoke-Checked git @('-C', $source, 'checkout', '--quiet', '--force', '--detach', $revision)
$actual = (& git -C $source rev-parse HEAD).Trim()
if ($actual -ne $revision) { throw "Engine checkout is $actual, expected $revision" }

$configure = @(
    '-S', $source, '-B', $build, '-G', $Generator, '-A', 'x64',
    '-DTAUREON_BUILD_PRODUCT_APP=OFF',
    '-DTAUREON_ENABLE_WMS_TRANSPORT=OFF',
    "-DBUILD_TESTING=$(if ($RunEngineTests) { 'ON' } else { 'OFF' })",
    "-DCMAKE_INSTALL_PREFIX=$Prefix"
)
Invoke-Checked cmake $configure
foreach ($item in $Configuration) {
    Invoke-Checked cmake @('--build', $build, '--config', $item, '--parallel')
    if ($RunEngineTests) {
        Invoke-Checked ctest @('--test-dir', $build, '-C', $item, '--output-on-failure', '--no-tests=error')
    }
    Invoke-Checked cmake @('--install', $build, '--config', $item)
}

$stamp = Join-Path $Prefix 'lib/cmake/TaureonMidiEngine/ENGINE_REVISION'
Set-Content -Path $stamp -Value $revision -Encoding ascii
Write-Host "Engine $revision installed in $Prefix"
