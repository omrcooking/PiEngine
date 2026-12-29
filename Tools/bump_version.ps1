param(
    [ValidateSet("build", "patch", "minor")]
    [string]$Part = "build"
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$versionFile = Join-Path $repoRoot "VERSION.txt"
$headerFile = Join-Path $repoRoot "Source\Core\EngineVersion.hpp"
$cmakeFile = Join-Path $repoRoot "CMakeLists.txt"

if (-not (Test-Path $versionFile)) {
    throw "VERSION.txt not found at $versionFile"
}

$raw = (Get-Content $versionFile -Raw).Trim()
if ($raw -notmatch '^(\d{4})\.(\d+)\.(\d+)f(\d+)$') {
    throw "Invalid VERSION.txt format '$raw'. Expected YEAR.MINOR.PATCHfBUILD (e.g. 2026.1.0f1)."
}

[int]$year  = $Matches[1]
[int]$minor = $Matches[2]
[int]$patch = $Matches[3]
[int]$build = $Matches[4]

$nowYear = (Get-Date).Year
if ($nowYear -gt $year) {
    $year = $nowYear
    $minor = 1
    $patch = 0
    $build = 1
} else {
    switch ($Part) {
        "build" { $build += 1 }
        "patch" { $patch += 1; $build = 1 }
        "minor" { $minor += 1; $patch = 0; $build = 1 }
    }
}

$newVersion = "${year}.${minor}.${patch}f${build}"
$newCmakeVersion = "$year.$minor.$patch.$build"
$newTag = "v$newVersion"

Set-Content -Path $versionFile -Value "$newVersion`n" -NoNewline -Encoding UTF8

$headerContent = @"
#pragma once

#define PI_ENGINE_VERSION_YEAR  $year
#define PI_ENGINE_VERSION_MINOR $minor
#define PI_ENGINE_VERSION_PATCH $patch
#define PI_ENGINE_VERSION_BUILD $build
#define PI_ENGINE_VERSION_STRING "$newVersion"
"@
Set-Content -Path $headerFile -Value "$headerContent`n" -NoNewline -Encoding UTF8

$cmakeContent = Get-Content $cmakeFile -Raw
$updatedCmake = [regex]::Replace($cmakeContent, 'project\(PiEngine VERSION [^\s]+ LANGUAGES C CXX\)', "project(PiEngine VERSION $newCmakeVersion LANGUAGES C CXX)")
if ($updatedCmake -eq $cmakeContent) {
    throw "Failed to update project(PiEngine VERSION ...) in CMakeLists.txt"
}
Set-Content -Path $cmakeFile -Value $updatedCmake -NoNewline -Encoding UTF8

Write-Output "VERSION=$newVersion"
Write-Output "CMAKE_VERSION=$newCmakeVersion"
Write-Output "TAG=$newTag"
