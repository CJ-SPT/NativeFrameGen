# Static checks for the Unity members that failed in SPT 5.0 build 48982.
param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client)
$ErrorActionPreference = 'Stop'
[void][Reflection.Assembly]::LoadFrom((Join-Path $GameRoot 'BepInEx\core\Mono.Cecil.dll'))
$unity = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\UnityEngine.CoreModule.dll'))
$plugin = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Resolve-Path -LiteralPath $Client).Path)
try {
    foreach ($type in $plugin.MainModule.GetTypeReferences()) {
        if ($type.FullName -in 'UnityEngine.HDROutputSettings','UnityEngine.ScreenCapture') {
            throw "Client references an unavailable Unity wrapper: $($type.FullName)"
        }
    }

    # Restored members can compile but call unregistered internal calls at runtime.
    # Require the precise overloads used in the capture path to be native IL2CPP members.
    $required = @('UnityEngine.Camera::get_nonJitteredProjectionMatrix','UnityEngine.Camera::get_worldToCameraMatrix',
                  'UnityEngine.GL::GetGPUProjectionMatrix','UnityEngine.SystemInfo::get_graphicsDeviceVendorID',
                  'UnityEngine.SystemInfo::get_graphicsDeviceID','UnityEngine.Graphics::SetRenderTarget','UnityEngine.Graphics::ExecuteCommandBuffer',
                  'UnityEngine.QualitySettings::get_activeColorSpace','UnityEngine.GL::IssuePluginEvent',
                  'UnityEngine.Rendering.CommandBuffer::Blit','UnityEngine.Rendering.CommandBuffer::IssuePluginEvent',
                  'UnityEngine.Rendering.CommandBuffer::SetRenderTarget')
    $seen = @{}
    $count = 0
    foreach ($ref in $plugin.MainModule.GetMemberReferences()) {
        $name = "$($ref.DeclaringType.FullName)::$($ref.Name)"
        if ($name -notin $required) { continue }
        $type = $unity.MainModule.GetType($ref.DeclaringType.FullName)
        $method = $type.Methods.Where({$_.FullName -eq $ref.FullName})[0]
        if (!$method -or !$method.HasBody -or
            !$method.Body.Instructions.Where({$_.Operand.Name -eq 'il2cpp_runtime_invoke'}).Count) {
            throw "No native IL2CPP binding for $($ref.FullName)"
        }
        $seen[$name] = $true
        ++$count
    }
    foreach ($name in $required) {
        if (!$seen[$name]) { throw "Capture method missing from client: $name" }
    }
    Write-Output "PASS: verified $count Unity capture overloads and no unsupported screenshot or HDR wrappers."
} finally {
    $plugin.Dispose()
    $unity.Dispose()
}
