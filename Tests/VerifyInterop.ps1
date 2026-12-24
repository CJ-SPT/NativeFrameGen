# Static checks for the Unity members that failed in SPT 5.0 build 48982.
param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client)
$ErrorActionPreference = 'Stop'
[void][Reflection.Assembly]::LoadFrom((Join-Path $GameRoot 'BepInEx\core\Mono.Cecil.dll'))
$unity = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\UnityEngine.CoreModule.dll'))
$stack = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\RenderStack.dll'))
$plugin = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Resolve-Path -LiteralPath $Client).Path)
try {
    $version = $plugin.Name.Version.ToString(3)
    $attribute = $plugin.MainModule.GetType('NativeFrameGen.Plugin').CustomAttributes.Where({
        $_.AttributeType.FullName -eq 'BepInEx.BepInPlugin'
    })[0]
    if ($attribute.ConstructorArguments[2].Value -ne $version) {
        throw "BepInEx version does not match assembly version $version."
    }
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
                  'UnityEngine.Rendering.CommandBuffer::SetRenderTarget',
                  'UnityEngine.Object::Instantiate','UnityEngine.Object::Destroy','UnityEngine.Object::set_hideFlags',
                  'UnityEngine.Cursor::get_lockState','UnityEngine.Material::get_shader','UnityEngine.Material::get_passCount',
                  'RenderStackStructure.Core.CameraRenderer::SetUpscaler','RenderStackStructure.Core.DynamicRenderTarget::get_Size',
                  'RenderStackStructure.Core.FeatureContext::GetInputSize',
                  'RenderStackStructure.DLSS.DlssUpscaler::.ctor',
                  'RenderStackStructure.DLSS.Dlss::GetRenderSize','RenderStackStructure.DLSS.Dlss::get_IsInitialized',
                  'RenderStackStructure.DLSS.DlssUpscaler::get_HighResTarget','RenderStackStructure.DLSS.DlssUpscaler::get_LowResTarget',
                  'RenderStackStructure.DLSS.DlssRenderer::get_IsValid','RenderStackStructure.DLSS.DlssLib::HasFeatureFailed')
    $native = $plugin.MainModule.GetType('NativeFrameGen.Dlaa').Fields.Where({$_.Name -eq 'Native'})[0]
    if ($native.Constant -ne 5) { throw 'Expected the NGX DLAA quality value.' }
    $factory = $stack.MainModule.GetType('RenderStackStructure.DLSS.DlssProfile').Methods.Where({$_.Name -eq 'Create'})[0]
    if (!$factory.IsVirtual -or $factory.ReturnType.FullName -ne 'RenderStackStructure.IUpscaler' -or
        $factory.Parameters.Count -ne 1 -or $factory.Parameters[0].ParameterType.FullName -ne 'RenderStackStructure.Core.FeatureContext' -or
        !$factory.Body.Instructions.Where({$_.Operand.Name -eq 'il2cpp_runtime_invoke'}).Count) {
        throw 'Missing the expected DLSS profile factory.'
    }
    $data = $stack.MainModule.GetType('RenderStackStructure.DLSS.DlssEvaluateData')
    foreach ($pair in @{ Handle = 32; RenderWidth = 36; RenderHeight = 40 }.GetEnumerator()) {
        if ($data.Fields.Where({$_.Name -eq $pair.Key})[0].Offset -ne $pair.Value) {
            throw "Unexpected DLSS evaluation layout for $($pair.Key)"
        }
    }
    $seen = @{}
    $count = 0
    foreach ($ref in $plugin.MainModule.GetMemberReferences()) {
        $name = "$($ref.DeclaringType.FullName)::$($ref.Name)"
        if ($name -match '^EFT\.CameraControl\..*CameraManager.*::get_IsActive$') {
            throw 'The manager may not have a camera yet. Check the Unity camera directly.'
        }
        if ($name -notin $required) { continue }
        $assembly = if ($ref.DeclaringType.Scope.Name -eq 'RenderStack') { $stack } else { $unity }
        $type = $assembly.MainModule.GetType($ref.DeclaringType.FullName)
        $method = $type.Methods.Where({$_.FullName -eq $ref.FullName})[0]
        if (!$method -or !$method.HasBody -or
            !$method.Body.Instructions.Where({$_.Operand.Name -eq 'il2cpp_runtime_invoke'}).Count) {
            throw "No native IL2CPP binding for $($ref.FullName)"
        }
        $seen[$name] = $true
        ++$count
    }
    foreach ($name in $required) {
        if (!$seen[$name]) { throw "Graphics method missing from client: $name" }
    }
    Write-Output "PASS: verified $count Unity and RenderStack overloads for capture and DLAA."
} finally {
    $plugin.Dispose()
    $stack.Dispose()
    $unity.Dispose()
}
