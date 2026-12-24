#requires -Version 7.3
[CmdletBinding()]
param([switch]$Test, [switch]$Deploy)
$ErrorActionPreference = 'Stop'
if (-not $IsWindows) { throw 'The renderer needs the Windows SDK and MSVC x64.' }
$game = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Install Visual Studio C++ x64 tools.' }
& (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
Push-Location -LiteralPath $PSScriptRoot
try {
    . .\Sdk.ps1
    dotnet build .\NativeFrameGen.sln -c Release --nologo
    if ($LASTEXITCODE) { throw 'Managed plugin build failed.' }
    function Build-FrameBridge([string]$dir, [switch]$VerifyPixels) {
        [void][IO.Directory]::CreateDirectory($dir)
        $defines = @(if ($VerifyPixels) { '/DNFG_VERIFY_PIXELS' })
        & cl.exe /nologo /std:c++20 /EHsc /O2 /W3 /MT /LD /Iartifacts\sdk @defines Native\Bridge.cpp "/Fo$dir\Bridge.obj" /link artifacts\sdk\ngx\nvsdk_ngx_s.lib d3d12.lib d3d11.lib dxgi.lib dcomp.lib user32.lib advapi32.lib "/out:$dir\NativeFrameGen.Bridge.dll" "/implib:$dir\NativeFrameGen.Bridge.lib"
        if ($LASTEXITCODE) { throw 'Native bridge build failed.' }
    }
    Build-FrameBridge 'artifacts'
    if ($Test) {
        & .\Tests\VerifyInterop.ps1 -GameRoot $game -Client .\Client\bin\Release\net10.0\NativeFrameGen.dll
        & .\Tests\VerifySettings.ps1 -GameRoot $game -Client .\Client\bin\Release\net10.0\NativeFrameGen.dll
        & cl.exe /nologo /std:c++20 /EHsc /O2 /W3 /MT /DNFG_CLIENT /Iartifacts\sdk Tests\Presenter.cpp /Foartifacts\Presenter.obj /link d3d11.lib user32.lib artifacts\NativeFrameGen.Bridge.lib /out:artifacts\Presenter.exe
        if ($LASTEXITCODE) { throw 'Presenter test build failed.' }
        Build-FrameBridge 'artifacts\pixels' -VerifyPixels
        Copy-Item -LiteralPath .\artifacts\Presenter.exe -Destination .\artifacts\pixels -Force
        function Invoke-FrameTest([string]$dir, [string]$log, [string[]]$options) {
            Push-Location -LiteralPath $dir
            try {
                & .\Presenter.exe @options | Tee-Object -FilePath $log |
                    Select-String 'GPU:|Testing (FSR|DLSS|XeSS)|^(DLAA|DLSS Quality|DLSS Balanced) |PACING:|DXGI:|DYNAMIC:|SKIP:|FAIL|PASS: (D3D11|Dynamic|same session)'
                if ($LASTEXITCODE) { throw "Presentation test failed. See $dir\$log" }
            } finally { Pop-Location }
        }
        foreach ($dir in 'artifacts','artifacts\pixels') {
            [void][IO.Directory]::CreateDirectory("$dir\ngx")
            Copy-Item -LiteralPath $amd -Destination $dir -Force
            Copy-Item -LiteralPath $nvidia -Destination "$dir\ngx" -Force
        }
        Invoke-FrameTest 'artifacts' 'presenter-results.txt' @('--long-gap')
        Invoke-FrameTest 'artifacts' 'pacing.txt' @('--pace')
        Invoke-FrameTest 'artifacts\pixels' 'fsr.txt' @()
        Invoke-FrameTest 'artifacts\pixels' 'nvidia.txt' @('--nvidia')
        Invoke-FrameTest 'artifacts\pixels' 'dynamic.txt' @('--dynamic','--nvidia')
        $plugins = Join-Path $game 'EscapeFromTarkov_Data\Plugins\x86_64'
        Invoke-FrameTest 'artifacts\pixels' 'dlaa-fsr.txt' @('--dlaa',$plugins)
        Invoke-FrameTest 'artifacts\pixels' 'dlaa-nvidia.txt' @('--dlaa',$plugins,'--nvidia')
        Invoke-FrameTest 'artifacts\pixels' 'dlaa-dynamic.txt' @('--dlaa',$plugins,'--dynamic','--nvidia')
        Invoke-FrameTest 'artifacts' 'nvidia-pacing.txt' @('--pace','--nvidia')
        Invoke-FrameTest 'artifacts' 'dynamic-pacing.txt' @('--pace','--dynamic','--nvidia')
        Copy-Item -LiteralPath $xeRuntimes -Destination 'artifacts' -Force
        Invoke-FrameTest 'artifacts' 'intel.txt' @('--intel')
        Invoke-FrameTest 'artifacts' 'intel-dlaa.txt' @('--dlaa',$plugins,'--intel')
        Invoke-FrameTest 'artifacts' 'intel-balanced.txt' @('--balanced',$plugins,'--intel')
        Invoke-FrameTest 'artifacts' 'intel-pacing.txt' @('--pace','--intel')
    }

    $relative = 'BepInEx\plugins\NativeFrameGen'
    $stage = Join-Path $PSScriptRoot 'artifacts\release' $relative
    [void][IO.Directory]::CreateDirectory($stage)
    $outputs = @('.\Client\bin\Release\net10.0\NativeFrameGen.dll',
                 '.\artifacts\NativeFrameGen.Bridge.dll', $amd, '.\AMD-LICENSE.md',
                 $nvidia, (Join-Path $ngx 'NVIDIA-LICENSE.txt'), $xeLicense) + $xeRuntimes
    Copy-Item -LiteralPath $outputs -Destination $stage -Force
    Compress-Archive -LiteralPath .\artifacts\release\BepInEx -DestinationPath .\artifacts\NativeFrameGen.zip -Force
    $version = [Reflection.AssemblyName]::GetAssemblyName("$stage\NativeFrameGen.dll").Version.ToString(3)
    $package = "$PSScriptRoot\artifacts\NativeFrameGen-$version.zip"
    Copy-Item -LiteralPath .\artifacts\NativeFrameGen.zip -Destination $package -Force
    Write-Output "Built $package"
    # RTSS owns these per-application settings. Keep them out of the game and -Deploy.
    Compress-Archive -LiteralPath .\Compatibility\RTSS\EscapeFromTarkov.exe.cfg, .\Compatibility\RTSS\README.txt -DestinationPath .\artifacts\NativeFrameGen-RTSS.zip -Force
    Write-Output "Built $PSScriptRoot\artifacts\NativeFrameGen-RTSS.zip"
    if ($Deploy) {
        if (-not (Test-Path -LiteralPath (Join-Path $game 'BepInEx\plugins\sptushonka\SPTushonka.Core.dll'))) {
            throw 'Deploy only to the SPT 5 installation containing this project.'
        }
        if (Get-Process EscapeFromTarkov -ErrorAction SilentlyContinue) { throw 'Close the game before deploying.' }
        $dest = Join-Path $game $relative
        [void][IO.Directory]::CreateDirectory($dest)
        Copy-Item -LiteralPath $outputs -Destination $dest -Force
        Write-Output "Deployed to $dest"
    }
}
finally {
    Pop-Location
}
