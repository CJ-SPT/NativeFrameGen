#requires -Version 7.3
[CmdletBinding()]
param([switch]$Test, [switch]$Deploy, [string]$FrameWarpRuntime)
$ErrorActionPreference = 'Stop'
if (-not $IsWindows) { throw 'The renderer needs the Windows SDK and MSVC x64.' }
$game = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$relative = 'BepInEx\plugins\NativeFrameGen'
if (-not $FrameWarpRuntime) {
    $installed = Join-Path $game $relative 'FrameWarp\nvngx_latewarp.dll'
    if (Test-Path -LiteralPath $installed -PathType Leaf) { $FrameWarpRuntime = $installed }
}
if ($FrameWarpRuntime) { $FrameWarpRuntime = (Resolve-Path -LiteralPath $FrameWarpRuntime).Path }
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Install Visual Studio C++ x64 tools.' }
& (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
Push-Location -LiteralPath $PSScriptRoot
try {
    $core = Join-Path $game 'BepInEx\plugins\spt\spt-core.dll'
    if (!(Test-Path -LiteralPath $core) -or (Get-Item -LiteralPath $core).VersionInfo.FileVersion -notlike '4.1.*') {
        throw 'Build and deploy from the Development folder of an SPT 4.1.x installation.'
    }
    $assembly = Join-Path $game 'EscapeFromTarkov_Data\Managed\Assembly-CSharp.dll'
    if ((Get-FileHash -LiteralPath $assembly).Hash -eq '43A539F5AD00FCCD87EE54A084D8DBE1C5F63D12F8D855C8A392D68B3A1DEAF9') {
        Write-Output 'Preparing a private SPT reference from the launcher patch for build 40743.'
        dotnet run --file .\PrepareReference.cs -- $game
        if ($LASTEXITCODE) { throw 'Could not prepare the SPT reference. Run the SPT launcher once and rebuild.' }
        $assembly = (Resolve-Path .\artifacts\refs\Assembly-CSharp.dll).Path
    }
    . .\Sdk.ps1
    # The same signed runtime is used for tests, packaging and local deployment.
    $warpHash = '4CD075C1602458F731480DB39C8C84965FB15C36E77C5ECC3304A6C199A893D2'
    if ($FrameWarpRuntime) {
        $signature = Get-AuthenticodeSignature -LiteralPath $FrameWarpRuntime
        if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notlike 'CN=NVIDIA Corporation,*' -or
            (Get-FileHash -LiteralPath $FrameWarpRuntime).Hash -ne $warpHash) {
            throw 'Expected NVIDIA-signed nvngx_latewarp.dll 310.7.0.'
        }
    }
    dotnet build .\NativeFrameGen.sln -c Release --nologo "-p:GameAssembly=$assembly"
    if ($LASTEXITCODE) { throw 'Managed plugin build failed.' }
    & fxc.exe /nologo /T cs_5_1 /E main /O3 /Vn compositeShader /Fh artifacts\Composite.h Native\Composite.hlsl
    if ($LASTEXITCODE) { throw 'Frame Warp composite shader build failed.' }
    function Build-FrameBridge([string]$dir, [switch]$VerifyPixels, [switch]$Output11) {
        [void][IO.Directory]::CreateDirectory($dir)
        $defines = @(if ($VerifyPixels) { '/DNFG_VERIFY_PIXELS' })
        if ($Output11) { $defines += '/DNFG_TEST_D3D11_OUTPUT' }
        & cl.exe /nologo /std:c++20 /EHsc /O2 /W3 /MT /LD /Iartifacts /Iartifacts\sdk @defines Native\Bridge.cpp "/Fo$dir\Bridge.obj" /link artifacts\sdk\ngx\nvsdk_ngx_s.lib d3d12.lib d3d11.lib dxgi.lib dcomp.lib user32.lib advapi32.lib "/out:$dir\NativeFrameGen.Bridge.dll" "/implib:$dir\NativeFrameGen.Bridge.lib"
        if ($LASTEXITCODE) { throw 'Native bridge build failed.' }
    }
    Build-FrameBridge 'artifacts'
    if ($Test) {
        $client = '.\Client\bin\Release\netstandard2.1\NativeFrameGen.dll'
        & .\Tests\VerifyInterop.ps1 -GameRoot $game -Client $client -GameAssembly $assembly
        & .\Tests\VerifySettings.ps1 -GameRoot $game -Client $client -GameAssembly $assembly
        & .\Tests\VerifyBridge.ps1 -GameRoot $game -Client $client -GameAssembly $assembly -FrameWarpRuntime $FrameWarpRuntime
        & cl.exe /nologo /std:c++20 /EHsc /O2 /W3 /MT /DNFG_CLIENT /Iartifacts\sdk Tests\Presenter.cpp /Foartifacts\Presenter.obj /link d3d11.lib user32.lib artifacts\NativeFrameGen.Bridge.lib /out:artifacts\Presenter.exe
        if ($LASTEXITCODE) { throw 'Presenter test build failed.' }
        Build-FrameBridge 'artifacts\pixels' -VerifyPixels
        Build-FrameBridge 'artifacts\compat11' -Output11
        function Invoke-FrameTest([string]$dir, [string]$log, [string[]]$options) {
            Push-Location -LiteralPath $dir
            try {
                & .\Presenter.exe @options | Tee-Object -FilePath $log |
                    Select-String 'GPU:|Testing (FSR|DLSS|XeSS)|^(DLAA|DLSS Quality|DLSS Balanced) |PACING:|TIMING:|DXGI:|DYNAMIC:|SKIP:|FAIL|^PASS:'
                if ($LASTEXITCODE) { throw "Presentation test failed. See $dir\$log" }
            } finally { Pop-Location }
        }
        foreach ($dir in 'artifacts','artifacts\pixels','artifacts\compat11') {
            if ($dir -ne 'artifacts') { Copy-Item -LiteralPath .\artifacts\Presenter.exe -Destination $dir -Force }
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
        if ($FrameWarpRuntime) {
            $warpTest = 'artifacts\framewarp-tests'
            [void][IO.Directory]::CreateDirectory("$warpTest\ngx")
            [void][IO.Directory]::CreateDirectory("$warpTest\FrameWarp")
            Copy-Item -LiteralPath 'artifacts\Presenter.exe','artifacts\pixels\NativeFrameGen.Bridge.dll' -Destination $warpTest -Force
            Copy-Item -LiteralPath $nvidia -Destination "$warpTest\ngx" -Force
            Copy-Item -LiteralPath $FrameWarpRuntime -Destination "$warpTest\FrameWarp\nvngx_latewarp.dll" -Force
            Invoke-FrameTest $warpTest 'warp.txt' @('--warp','--nvidia')
            Invoke-FrameTest $warpTest 'warp-dlaa.txt' @('--dlaa',$plugins,'--warp','--nvidia')
            Copy-Item -LiteralPath 'artifacts\NativeFrameGen.Bridge.dll' -Destination $warpTest -Force
            Invoke-FrameTest $warpTest 'warp-pacing.txt' @('--pace','--warp','--nvidia')
            Invoke-FrameTest $warpTest 'warp-pan-dlaa.txt' @('--pace-dlaa',$plugins,'--warp','--nvidia')
            Copy-Item -LiteralPath 'artifacts\compat11\NativeFrameGen.Bridge.dll' -Destination $warpTest -Force
            Invoke-FrameTest $warpTest 'warp-compat11.txt' @('--warp','--nvidia')
        }
        Invoke-FrameTest 'artifacts\pixels' 'dlaa-fsr.txt' @('--dlaa',$plugins)
        Invoke-FrameTest 'artifacts\pixels' 'dlaa-nvidia.txt' @('--dlaa',$plugins,'--nvidia')
        Invoke-FrameTest 'artifacts\pixels' 'dlaa-dynamic.txt' @('--dlaa',$plugins,'--dynamic','--nvidia')
        Invoke-FrameTest 'artifacts' 'nvidia-pacing.txt' @('--pace','--nvidia')
        Invoke-FrameTest 'artifacts' 'dynamic-pacing.txt' @('--pace','--dynamic','--nvidia')
        # Exercise both D3D11 presenters concurrently even on machines without RTSS.
        Invoke-FrameTest 'artifacts\compat11' 'fsr-concurrent.txt' @('--concurrent')
        Invoke-FrameTest 'artifacts\compat11' 'dlss-concurrent.txt' @('--concurrent','--nvidia')
        Invoke-FrameTest 'artifacts\compat11' 'dynamic-concurrent.txt' @('--concurrent','--dynamic','--nvidia')
        Copy-Item -LiteralPath $xeRuntimes -Destination 'artifacts' -Force
        Invoke-FrameTest 'artifacts' 'intel.txt' @('--intel')
        Invoke-FrameTest 'artifacts' 'intel-dlaa.txt' @('--dlaa',$plugins,'--intel')
        Invoke-FrameTest 'artifacts' 'intel-balanced.txt' @('--balanced',$plugins,'--intel')
        Invoke-FrameTest 'artifacts' 'intel-pacing.txt' @('--pace','--intel')
    }

    $stageDir = if ($FrameWarpRuntime) { 'artifacts\release' } else { 'artifacts\dev' }
    $stage = Join-Path $PSScriptRoot $stageDir $relative
    [void][IO.Directory]::CreateDirectory($stage)
    $outputs = @('.\Client\bin\Release\netstandard2.1\NativeFrameGen.dll',
                 '.\artifacts\NativeFrameGen.Bridge.dll', $amd, '.\AMD-LICENSE.md',
                 $nvidia, (Join-Path $ngx 'NVIDIA-LICENSE.txt'), $xeLicense) + $xeRuntimes
    Copy-Item -LiteralPath $outputs -Destination $stage -Force
    # Package only this build's files. Stale DLLs in staging must never enter the ZIP.
    $names = @($outputs | ForEach-Object { Split-Path -Leaf $_ })
    if ($FrameWarpRuntime) {
        $warpName = 'FrameWarp/nvngx_latewarp.dll'
        $stagedWarp = Join-Path $stage $warpName
        [void][IO.Directory]::CreateDirectory("$stage\FrameWarp")
        if ($FrameWarpRuntime -ne $stagedWarp) { Copy-Item -LiteralPath $FrameWarpRuntime -Destination $stagedWarp -Force }
        if ((Get-FileHash -LiteralPath $stagedWarp).Hash -ne $warpHash) { throw 'Frame Warp runtime changed during the build.' }
        $names += $warpName
    }
    $temporary = Join-Path $stage "$([IO.Path]::GetRandomFileName()).zip"
    try {
        $zip = [IO.Compression.ZipFile]::Open($temporary, [IO.Compression.ZipArchiveMode]::Create)
        try {
            $prefix = 'BepInEx/plugins/NativeFrameGen'
            foreach ($name in $names) {
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $stage $name), "$prefix/$name")
            }
        } finally { $zip.Dispose() }
        if ($FrameWarpRuntime) {
            $version = [Reflection.AssemblyName]::GetAssemblyName("$stage\NativeFrameGen.dll").Version.ToString(3)
            $package = "$PSScriptRoot\artifacts\NativeFrameGen-$version-SPT-4.1.x.zip"
            Copy-Item -LiteralPath $temporary -Destination "$PSScriptRoot\artifacts\NativeFrameGen-SPT-4.1.x.zip" -Force
            # Keep RTSS settings separate from the game and -Deploy.
            Compress-Archive -LiteralPath .\Compatibility\RTSS\EscapeFromTarkov.exe.cfg, .\Compatibility\RTSS\README.txt -DestinationPath .\artifacts\NativeFrameGen-RTSS.zip -Force
            Write-Output "Built $PSScriptRoot\artifacts\NativeFrameGen-RTSS.zip"
        } else {
            $package = "$PSScriptRoot\artifacts\NativeFrameGen-dev-SPT-4.1.x.zip"
            Write-Warning 'Development build without Frame Warp. Release ZIPs are unchanged. Supply -FrameWarpRuntime to build a release.'
        }
        [IO.File]::Move($temporary, $package, $true)
        Write-Output "Built $package"
    } finally {
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
    }
    if ($Deploy) {
        $exe = Join-Path $game 'EscapeFromTarkov.exe'
        if (Get-Process EscapeFromTarkov -ErrorAction SilentlyContinue | Where-Object { !$_.Path -or $_.Path -eq $exe }) {
            throw 'Close the 4.1.x game before deploying.'
        }
        $dest = Join-Path $game $relative
        [void][IO.Directory]::CreateDirectory($dest)
        Copy-Item -LiteralPath $outputs -Destination $dest -Force
        if ($FrameWarpRuntime) {
            [void][IO.Directory]::CreateDirectory("$dest\FrameWarp")
            $warpTarget = "$dest\FrameWarp\nvngx_latewarp.dll"
            if ($FrameWarpRuntime -ne $warpTarget) { Copy-Item -LiteralPath $stagedWarp -Destination $warpTarget -Force }
        }
        Write-Output "Deployed to $dest"
    }
}
finally {
    Pop-Location
}
