# Builds the release files into dist/: the installer and the zip. Needs Inno Setup 6.7+ (winget install JRSoftware.InnoSetup).
# The version comes from project(Tini VERSION ...) in CMakeLists.txt. Upload both files to a GitHub release with the tag
# v<version>: the app finds its updates there (Source/Updates.h) and looks for exactly these file names.
param ([switch] $SkipBuild)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$version = [regex]::Match((Get-Content "$root\CMakeLists.txt" -Raw), 'project\(Tini VERSION ([\d.]+)\)').Groups[1].Value
if (-not $version) { throw 'No version in CMakeLists.txt' }

if (-not $SkipBuild) {
    cmake -S $root -B "$root\build"
    if ($LASTEXITCODE) { throw 'CMake failed' }
    cmake --build "$root\build" --config Release --target Tini_Standalone Tini_VST3 --parallel 6
    if ($LASTEXITCODE) { throw 'The build failed' }
}

$artefacts = "$root\build\Tini_artefacts\Release"
$built = (Get-Item "$artefacts\Standalone\Tini.exe").VersionInfo.ProductVersion
if (-not $built.StartsWith($version)) { throw "Tini.exe is $built, CMakeLists.txt says $version" }

$dist = "$root\dist"
New-Item -ItemType Directory -Force $dist | Out-Null

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup is missing: winget install JRSoftware.InnoSetup' }
& $iscc /Qp "/DAppVersion=$version" "/DBuildDir=$artefacts" "/DOutputDir=$dist" "$PSScriptRoot\tini.iss"
if ($LASTEXITCODE) { throw 'Inno Setup failed' }

$name = "Tini-$version-win64"
$stage = Join-Path ([IO.Path]::GetTempPath()) "$name-$PID"
New-Item -ItemType Directory -Force "$stage\$name\Standalone", "$stage\$name\VST3" | Out-Null
Copy-Item "$artefacts\Standalone\Tini.exe" "$stage\$name\Standalone"
Copy-Item "$artefacts\VST3\Tini.vst3" "$stage\$name\VST3" -Recurse
Copy-Item "$root\LICENSE" "$stage\$name\LICENSE.txt"
Copy-Item "$PSScriptRoot\zip-readme.txt" "$stage\$name\README.txt"
Compress-Archive "$stage\$name" "$dist\$name.zip" -Force
Remove-Item $stage -Recurse -Force

Get-FileHash "$dist\Tini-$version-Setup.exe", "$dist\$name.zip" | ForEach-Object { '{0}  {1}' -f $_.Hash.ToLower(), (Split-Path $_.Path -Leaf) }
