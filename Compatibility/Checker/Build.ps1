#requires -Version 7.3
[CmdletBinding()]
param([string]$FrameWarpRuntime, [switch]$Test)

$ErrorActionPreference = 'Stop'
if (-not $IsWindows) { throw 'The checker needs the Windows SDK and MSVC x64.' }
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
if (-not $FrameWarpRuntime) {
    $FrameWarpRuntime = Join-Path $project '..\..\BepInEx\plugins\NativeFrameGen\FrameWarp\nvngx_latewarp.dll'
}
$FrameWarpRuntime = (Resolve-Path -LiteralPath $FrameWarpRuntime).Path
$signature = Get-AuthenticodeSignature -LiteralPath $FrameWarpRuntime
if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notlike 'CN=NVIDIA Corporation,*' -or
    (Get-FileHash -LiteralPath $FrameWarpRuntime -Algorithm SHA256).Hash -ne '4CD075C1602458F731480DB39C8C84965FB15C36E77C5ECC3304A6C199A893D2') {
    throw 'Expected NVIDIA-signed nvngx_latewarp.dll 310.7.0.'
}

$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Install Visual Studio C++ x64 tools.' }
& (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
Push-Location -LiteralPath $project
try {
    . .\Sdk.ps1
    $name = 'NativeFrameGen-Checker'
    $version = ([xml](Get-Content -LiteralPath '.\Client\NativeFrameGen.csproj' -Raw)).Project.PropertyGroup.Version
    $stage = Join-Path $project 'artifacts\checker'
    $exe = Join-Path $stage "$name.exe"
    if (Get-Process -Name $name -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) {
        throw "Close $exe before rebuilding."
    }
    [void][IO.Directory]::CreateDirectory("$stage\obj")
    [void][IO.Directory]::CreateDirectory("$stage\runtimes")
    & rc.exe /nologo /fo artifacts\checker\obj\Checker.res Compatibility\Checker\Checker.rc
    if ($LASTEXITCODE) { throw 'Checker resource compilation failed.' }
    $sources = 'Compatibility\Checker\Main.cpp', 'Compatibility\Checker\Probe.cpp', 'Compatibility\Checker\Scan.cpp'
    $libs = 'user32.lib', 'gdi32.lib', 'shell32.lib', 'comctl32.lib', 'dwmapi.lib', 'ole32.lib', 'advapi32.lib',
            'd3d11.lib', 'd3d12.lib', 'dxgi.lib', 'bcrypt.lib', 'artifacts\sdk\ngx\nvsdk_ngx_s.lib'
    & cl.exe /nologo /std:c++20 /MT /EHsc /utf-8 /O2 /W3 /DNFG_CLIENT /DUNICODE /D_UNICODE /Iartifacts /Iartifacts\sdk '/Foartifacts\checker\obj\' @sources /link /subsystem:windows /machine:x64 artifacts\checker\obj\Checker.res @libs "/out:$exe"
    if ($LASTEXITCODE) { throw 'Checker build failed.' }
    if ($Test) {
        & cl.exe /nologo /std:c++20 /MT /EHsc /utf-8 /O2 /W3 /DUNICODE /D_UNICODE Compatibility\Checker\Cases.cpp '/Foartifacts\checker\obj\' /link artifacts\checker\obj\Scan.obj bcrypt.lib /out:artifacts\checker\obj\Cases.exe
        if ($LASTEXITCODE) { throw 'Checker scenario build failed.' }
        & .\artifacts\checker\obj\Cases.exe
        if ($LASTEXITCODE) { throw 'Compatibility scenarios failed.' }
    }

    # Stage the runnable EXE and only its known dependencies. A custom path
    # for the verified Frame Warp binary must still use the expected DLL name.
    $manifest = [ordered]@{
        'README.txt' = Join-Path $PSScriptRoot 'README.txt'
        'AMD-LICENSE.md' = Join-Path $project 'AMD-LICENSE.md'
        'NVIDIA-LICENSE.txt' = Join-Path $ngx 'NVIDIA-LICENSE.txt'
        'INTEL-LICENSE.txt' = $xeLicense
        'runtimes/nvngx_latewarp.dll' = $FrameWarpRuntime
    }
    foreach ($dll in @($amd, $nvidia) + $xeRuntimes) {
        $manifest["runtimes/$(Split-Path -Leaf $dll)"] = $dll
    }
    foreach ($entry in $manifest.GetEnumerator()) {
        $target = Join-Path $stage $entry.Key
        if ($entry.Value -ne $target) { Copy-Item -LiteralPath $entry.Value -Destination $target -Force }
    }

    # Use an explicit file list so stale output and build intermediates stay out.
    $package = Join-Path $project "artifacts\$name-$version.zip"
    $temporary = Join-Path $stage "obj\$([IO.Path]::GetRandomFileName()).zip"
    try {
        $zip = [IO.Compression.ZipFile]::Open($temporary, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($file in @("$name.exe") + @($manifest.Keys)) {
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $stage $file), "$name/$file")
            }
        } finally { $zip.Dispose() }
        [IO.File]::Move($temporary, $package, $true)
    } finally {
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
    }
    Write-Output "Built $exe"
    Write-Output "Built $package"
}
finally {
    Pop-Location
}
