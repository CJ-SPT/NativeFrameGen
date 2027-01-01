# Static checks for the Unity members that failed in SPT 5.0 build 48982.
param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client)
$ErrorActionPreference = 'Stop'
[void][Reflection.Assembly]::LoadFrom((Join-Path $GameRoot 'BepInEx\core\Mono.Cecil.dll'))
$unity = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\UnityEngine.CoreModule.dll'))
$stack = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\RenderStack.dll'))
$eft = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\Assembly-CSharp.dll'))
$ui = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\UnityEngine.UI.dll'))
$canvas = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\UnityEngine.UIModule.dll'))
$tmp = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Join-Path $GameRoot 'BepInEx\interop\Unity.TextMeshPro.dll'))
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

    $counter = $eft.MainModule.GetType('EFT.UI.TMP_FPSCounter')
    $update = $eft.MainModule.GetType('EFT.InputSystem.InputManager').Methods.Where({
        $_.Name -eq 'Update' -and !$_.Parameters.Count
    })[0]
    if (!$update -or !$update.Body.Instructions.Where({$_.Operand.Name -eq 'il2cpp_runtime_invoke'}).Count) {
        throw 'The EFT input update is unavailable.'
    }
    $label = $counter.Properties.Where({$_.Name -eq '_fpsCounterLabel'})[0]
    if ($label.PropertyType.FullName -ne 'TMPro.TextMeshProUGUI' -or !$label.GetMethod.IsPublic -or
        !$label.SetMethod.IsPublic -or !$label.SetMethod.Body.Instructions.Where({$_.Operand.Name -eq 'WriteReference'}).Count -or
        !$label.GetMethod.Body.Instructions.Where({$_.Operand.Name -eq 'Il2CppObjectBaseToPtrNotNull'}).Count) {
        throw 'The EFT fps 1 label is unavailable.'
    }
    foreach ($field in '_layoutElement','_fpsMaxCounterLabel') {
        $property = $counter.Properties.Where({$_.Name -eq $field})[0]
        if (!$property.GetMethod.IsPublic -or !$property.GetMethod.Body.Instructions.Where({$_.Operand.Name -eq 'Il2CppObjectBaseToPtrNotNull'}).Count) {
            throw "No native fps 1 binding for $field."
        }
    }

    # Restored members can compile but call unregistered internal calls at runtime.
    # Require the precise overloads used in the capture path to be native IL2CPP members.
    $required = @('UnityEngine.Camera::get_nonJitteredProjectionMatrix','UnityEngine.Camera::get_worldToCameraMatrix',
                  'EFT.GameWorld::get_CutscenesClientController','Cutscene.InGameCutsceneController::IsPlaying',
                  'EFT.AnimationSequencePlayer.SequencePlayer::get_IsPlaying','EFT.UI.ItemUiContext::get_SubtitlesController',
                  'UI.Subtitles.SubtitlesAuthorityController::get_CurrentAuthority','UnityEngine.Behaviour::get_isActiveAndEnabled',
                  'EFT.UI.PreloaderUI::get_FPSCounter','EFT.UI.TMP_FPSCounter::get_Active',
                  'UnityEngine.Canvas::get_rootCanvas','UnityEngine.Canvas::get_scaleFactor',
                  'UnityEngine.UI.Graphic::get_canvas','UnityEngine.RectTransform::get_rect','UnityEngine.Rect::get_width',
                  'UnityEngine.UI.LayoutElement::set_ignoreLayout','UnityEngine.UI.LayoutElement::set_minWidth',
                  'UnityEngine.UI.LayoutElement::get_minWidth','TMPro.TMP_Text::set_maxVisibleCharacters',
                  'TMPro.TMP_Text::set_fontSize','TMPro.TMP_Text::get_fontSize','TMPro.TMP_Text::get_rectTransform',
                  'TMPro.TMP_Text::get_text','TMPro.TMP_Text::set_text','TMPro.TMP_Text::GetPreferredValues',
                  'TMPro.TMP_Text::set_textWrappingMode','TMPro.TMP_Text::set_enableAutoSizing',
                  'TMPro.TMP_Text::set_overflowMode','TMPro.TMP_Text::get_overflowMode',
                  'UnityEngine.UI.LayoutElement::get_preferredWidth','UnityEngine.UI.LayoutElement::set_preferredWidth',
                  'UnityEngine.GL::GetGPUProjectionMatrix','UnityEngine.SystemInfo::get_graphicsDeviceVendorID',
                  'UnityEngine.SystemInfo::get_graphicsDeviceID','UnityEngine.Graphics::SetRenderTarget','UnityEngine.Graphics::ExecuteCommandBuffer',
                  'UnityEngine.QualitySettings::get_activeColorSpace','UnityEngine.GL::IssuePluginEvent',
                  'UnityEngine.Rendering.CommandBuffer::Blit','UnityEngine.Rendering.CommandBuffer::IssuePluginEvent',
                  'UnityEngine.Rendering.CommandBuffer::SetRenderTarget',
                  'UnityEngine.Object::Instantiate','UnityEngine.Object::Destroy','UnityEngine.Object::set_hideFlags',
                  'UnityEngine.Cursor::get_lockState','UnityEngine.Material::get_shader','UnityEngine.Material::get_passCount',
                  'RenderStackStructure.Core.CameraRenderer::SetUpscaler','RenderStackStructure.Core.DynamicRenderTarget::get_Size',
                  'RenderStackStructure.Core.FeatureContext::GetInputSize','RenderStackStructure.Core.FeatureContext::get_Camera',
                  'RenderStackStructure.Core.FeatureContext::get_CameraType',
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
        $assembly = switch ($ref.DeclaringType.Scope.Name) {
            'RenderStack' { $stack }
            'Assembly-CSharp' { $eft }
            'UnityEngine.UI' { $ui }
            'UnityEngine.UIModule' { $canvas }
            'Unity.TextMeshPro' { $tmp }
            default { $unity }
        }
        $type = $assembly.MainModule.GetType($ref.DeclaringType.FullName)
        $method = $type.Methods.Where({$_.FullName -eq $ref.FullName})[0]
        # Newer Il2CppInterop builds use the native InvokeValue path for value types.
        if (!$method -or !$method.HasBody -or !$method.Body.Instructions.Where({
            $_.OpCode.Name -eq 'call' -and $_.Operand.DeclaringType.FullName -eq 'Il2CppInterop.Runtime.IL2CPP' -and
            ($_.Operand.Name -eq 'il2cpp_runtime_invoke' -or ($method.ReturnType.IsValueType -and $_.Operand.Name -eq 'InvokeValue'))
        }).Count) {
            throw "No native IL2CPP binding for $($ref.FullName)"
        }
        $seen[$name] = $true
        ++$count
    }
    foreach ($name in $required) {
        if (!$seen[$name]) { throw "Graphics method missing from client: $name" }
    }
    Write-Output "PASS: verified $count EFT, Unity and RenderStack overloads for fps 1, capture and DLAA."
} finally {
    $canvas.Dispose()
    $tmp.Dispose()
    $ui.Dispose()
    $eft.Dispose()
    $plugin.Dispose()
    $stack.Dispose()
    $unity.Dispose()
}
