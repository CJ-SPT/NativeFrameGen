
# GPUOpen FidelityFX SDK v2.0.0, FSR Frame Generation 3.1.5.
$root = 'https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/f4c1da8e92f3fe563b5c28c44e6267ce6b6b8eb2/Kits/FidelityFX'
$files = [ordered]@{
    'api/include/dx12/ffx_api_dx12.h' = '9725F0F7E2F2D040037A1815EE2F08E73B5C3322BF89B4C5353D0EBEB4F1E347'
    'api/include/ffx_api_types.h' = '1E1F23E21C6B63BF243CF4844F0A7EF22A546FE03F1CD34282B97C8D961BCE2A'
    'api/include/ffx_api.h' = '00FF81F5829E6DB4ED2FE0DE47D67B55DBE20F8991186CB13B825C2549FFEAB5'
    'framegeneration/include/ffx_framegeneration_api_types.h' = '274A1B5BAC2E9D0B5074CF7E63BB2FBF17EC2721D45E0315EA5F2C4C1C681562'
    'framegeneration/include/ffx_framegeneration.h' = 'FB9255FBE6C8739685A5ECDFAB4BED5FF2A44139E55BD8656BF7ABC3F25235F6'
    'signedbin/amd_fidelityfx_framegeneration_dx12.dll' = '1429C91128D59A20120DD09B189A7E7DDFECF7E7B700D825BCE4C4C6E9C0D451'
}

$sdk = Join-Path $PSScriptRoot 'artifacts\sdk'
# Windows SDK 22621 contains a preview device factory with a different IID
# and no feature-level argument. Pin the public interface for the bridge.
$directXHeader = Join-Path $sdk 'directx\d3d12.h'
if (-not (Test-Path -LiteralPath $directXHeader)) {
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $directXHeader))
    Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/microsoft/DirectX-Headers/v1.618.2/include/directx/d3d12.h' -OutFile $directXHeader -TimeoutSec 60
}
if ((Get-FileHash -LiteralPath $directXHeader -Algorithm SHA256).Hash -ne '9466F282C261408B14252E35950E1F2007F100C75E868E4D36C0630B9EFF8138') {
    throw "Unexpected hash for $directXHeader. Clear the SDK cache before rebuilding."
}

foreach ($file in $files.Keys) {
    $dest = Join-Path $sdk ($file -replace '^signedbin/', '')
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest))
    if (-not (Test-Path -LiteralPath $dest)) {
        Invoke-WebRequest -Uri "$root/$file" -OutFile $dest -TimeoutSec 60
    }
    if ((Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ne $files[$file]) {
        throw "Unexpected hash for $dest. Clear the SDK cache before rebuilding."
    }
}
$amd = Join-Path $sdk 'amd_fidelityfx_framegeneration_dx12.dll'
$sig = Get-AuthenticodeSignature -LiteralPath $amd
if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notlike 'CN=Advanced Micro Devices,*') {
    throw 'Could not verify AMD runtime signature.'
}

# NVIDIA DLSS 310.9.16, Windows x64 release runtime and direct NGX integration.
$root = 'https://raw.githubusercontent.com/NVIDIA/DLSS/9981c6350dc58c0ce21f024fd65e31e851c31689'
$files = [ordered]@{
    'include/nvsdk_ngx.h' = 'DC38E7467CF415379C9D12AE1B6E4A494C453ED92720FB53E92AECB523E7B848'
    'include/nvsdk_ngx_defs.h' = 'EA23F33497CD274860D1C25A97644FCE807DCB0037C594547203343103FAD03E'
    'include/nvsdk_ngx_params.h' = '943BC8CC5CDAE03B6303016FBAD3183636F2335AE27A2D18776798C3B4EFABBC'
    'include/nvsdk_ngx_defs_dlssg.h' = 'C29765AB9E0125F9D724AE9811CC2ABE03738D17486EC8EEE80D78A1504549E1'
    'include/nvsdk_ngx_params_dlssg.h' = 'C24FA5AA68FFA2808C828B75CFA32843F1606F80A145F84055AC450D7E6C74AD'
    'include/nvsdk_ngx_helpers_dlssg_d3d.h' = '6335EBCB95DE39A361E87FE0257D6CE0723E5D8DEAA15DB3B35AFACF2B3F4220'
    'lib/Windows_x86_64/x64/nvsdk_ngx_s.lib' = '7B9A5239C1145AF5F645AB472AA066F9EA79DB36AC819562312AAE69D65F3765'
    'LICENSE.txt' = 'D4216E39EBEF5F9B50A6712EBB37BEEB5379862A67733A9999C651F21592AAF0'
    'lib/Windows_x86_64/rel/nvngx_dlssg.dll' = '8D59D49B36410DD6B62FEF2503A5871D347415BD85D943FA0848563A95DD50C7'
}

$ngx = Join-Path $sdk 'ngx'
[void][IO.Directory]::CreateDirectory($ngx)
foreach ($file in $files.Keys) {
    $name = if ($file -eq 'LICENSE.txt') { 'NVIDIA-LICENSE.txt' } else { Split-Path -Leaf $file }
    $dest = Join-Path $ngx $name
    if (-not (Test-Path -LiteralPath $dest)) {
        Invoke-WebRequest -Uri "$root/$file" -OutFile $dest -TimeoutSec 60
    }
    if ((Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ne $files[$file]) {
        throw "Unexpected hash for $dest. Clear the SDK cache before rebuilding."
    }
}
$nvidia = Join-Path $ngx 'nvngx_dlssg.dll'
$sig = Get-AuthenticodeSignature -LiteralPath $nvidia
if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notlike 'CN=NVIDIA Corporation,*') {
    throw 'Could not verify the NVIDIA runtime signature.'
}

# Intel XeSS SDK 3.0.2. The bridge resolves XeSS-FG and XeLL dynamically.
$root = 'https://raw.githubusercontent.com/intel/xess/8fe81bdbbaf00b3c1b733fd0d830c333dc84e6f0'
$intelFiles = [ordered]@{
    'LICENSE.txt' = '784BE42C39A4A4D03CF85D88E15E59D75828FCA773CE45B8DBFFFBD7EAF208DF'
    'inc/xell/xell.h' = '0A65A677001EDF473156E6ED1D6CF97150FA12FF9930811BBAF4613B080C11B2'
    'inc/xell/xell_d3d12.h' = 'E3B07F2F3ADC317416A6AAA2343AE9B56C7707A34BB0E56FBEFEA14463A76BCE'
    'inc/xess_fg/xefg_swapchain.h' = '39F20FC1EEF0B5D3FD41E25A2C5C04734D1A2CBDCF3F3DA1C86CEFEF181CE976'
    'inc/xess_fg/xefg_swapchain_d3d12.h' = '1AA9A1C31214AAEFB2C4CA4FD3BCE29A166C8384148466D69F679EA554CF2DBC'
    'bin/libxell.dll' = 'D2030DCD694FDA8F2EC7E044B13E6DB8F0B56D4BA9113A5EFAD334E3F3DED8C7'
    'bin/libxess_fg.dll' = 'EC5E0C65E075570C6EDE72618BB666D0BE0C2E10B2EA9762C0FE8CB8E375AB27'
}
$intel = Join-Path $sdk 'intel'
foreach ($file in $intelFiles.Keys) {
    $dest = Join-Path $intel $file
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest))
    if (-not (Test-Path -LiteralPath $dest)) {
        Invoke-WebRequest -Uri "$root/$file" -OutFile $dest -TimeoutSec 90
    }
    if ((Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ne $intelFiles[$file]) {
        throw "Unexpected hash for $dest. Clear the SDK cache before rebuilding."
    }
    if ($file -like '*.dll') {
        $sig = Get-AuthenticodeSignature -LiteralPath $dest
        if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notlike 'CN=Intel Corporation,*') {
            throw "Could not verify Intel runtime signature for $file."
        }
    }
}
$xeRuntimes = @((Join-Path $intel 'bin\libxell.dll'), (Join-Path $intel 'bin\libxess_fg.dll'))
$xeLicense = Join-Path $intel 'INTEL-LICENSE.txt'
Copy-Item -LiteralPath (Join-Path $intel 'LICENSE.txt') -Destination $xeLicense -Force
