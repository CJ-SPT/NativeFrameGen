# Resolve the client's references against the actual SPT, Mono and Unity binaries.
param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client,
      [Parameter(Mandatory)][string]$GameAssembly)
$ErrorActionPreference = 'Stop'
$core = Join-Path $GameRoot 'BepInEx\core'
$managed = Join-Path $GameRoot 'EscapeFromTarkov_Data\Managed'
[void][Reflection.Assembly]::LoadFrom("$core\Mono.Cecil.dll")
$resolver = [Mono.Cecil.DefaultAssemblyResolver]::new()
$resolver.AddSearchDirectory((Split-Path -Parent $GameAssembly))
$resolver.AddSearchDirectory($managed)
$resolver.AddSearchDirectory($core)
$params = [Mono.Cecil.ReaderParameters]::new()
$params.AssemblyResolver = $resolver
$plugin = [Mono.Cecil.AssemblyDefinition]::ReadAssembly((Resolve-Path -LiteralPath $Client).Path, $params)
try {
    $entry = $plugin.MainModule.GetType('NativeFrameGen.Plugin')
    if ($entry.BaseType.FullName -ne 'BepInEx.BaseUnityPlugin') { throw 'Expected a BepInEx 5 plugin.' }
    $attribute = $entry.CustomAttributes.Where({$_.AttributeType.Name -eq 'BepInPlugin'})[0]
    $dependencies = $entry.CustomAttributes.Where({$_.AttributeType.Name -eq 'BepInDependency'})
    $dependency = $dependencies.Where({$_.ConstructorArguments[0].Value -ceq 'com.SPT.core'})[0]
    if ($attribute.ConstructorArguments[2].Value -ne $plugin.Name.Version.ToString(3) -or
        $dependency.ConstructorArguments[0].Value -cne 'com.SPT.core' -or
        $dependency.ConstructorArguments[1].Value -ne '4.1.0') {
        throw 'Incorrect plugin version or SPT dependency.'
    }
    $optional = $dependencies.Where({$_.ConstructorArguments[0].Value -ceq 'com.janky.hollywoodcam'})[0]
    $flags = $optional.ConstructorArguments[1]
    if ($flags.Type.FullName -cne 'BepInEx.BepInDependency/DependencyFlags' -or
        $flags.Value -ne $flags.Type.Resolve().Fields.Where({$_.Name -eq 'SoftDependency'})[0].Constant -or
        $plugin.MainModule.AssemblyReferences.Where({$_.Name -eq 'HollywoodCam'}).Count) {
        throw 'HollywoodCam must be an optional BepInEx plugin with no assembly reference.'
    }
    Write-Output 'PASS: HollywoodCam soft dependency without a hard assembly reference.'
    $capture = $plugin.MainModule.GetType('NativeFrameGen.Capture')
    foreach ($pass in 'LateUpdate','EndFrame') {
        $code = $entry.Methods.Where({$_.Name -eq $pass})[0].Body.Instructions
        if (!$code.Where({$_.Operand.DeclaringType.FullName -eq 'NativeFrameGen.HollywoodCam' -and $_.Operand.Name -eq 'TryRead'}).Count) {
            throw "Missing HollywoodCam perspective check in $pass."
        }
        if (!$code.Where({$_.Operand.Name -eq 'CapturePlayer'}).Count) {
            throw "Missing raid and dialogue check in $pass."
        }
    }
    foreach ($pass in 'Attach','EndFrame') {
        $code = $capture.Methods.Where({$_.Name -eq $pass})[0].Body.Instructions
        $expected = if ($pass -eq 'Attach') { 1 } else { 2 }
        if ($code.Where({$_.Operand.Name -eq 'get_SuppressWarp'}).Count -ne $expected) {
            throw "Check provisional, confirmed and submitted Frame Warp poses in $pass."
        }
    }
    Write-Output 'PASS: recheck perspective after camera updates and suppress all three paths for third-person Frame Warp.'
    foreach ($name in 'Awake','Update','LateUpdate','OnDestroy') {
        if (!$entry.Methods.Where({$_.Name -eq $name -and !$_.IsStatic -and !$_.HasParameters}).Count) {
            throw "Missing Unity lifecycle method $name."
        }
    }
    # The isolated Mono host cannot call Unity's clock. Check the actual wrapper
    # call sites here and let VerifyBridge exercise the bound native functions.
    $bridge = $plugin.MainModule.GetType('NativeFrameGen.Bridge')
    $ctor = $bridge.Methods.Where({$_.Name -eq '.ctor'})[0]
    $exports = @(
        @('NfgFrameV3','_frame','System.Int32 NativeFrameGen.Bridge/FrameFn::Invoke(System.Int32,NativeFrameGen.Frame*,System.Single)'),
        @('NfgLateCameraV3','_lateCamera','System.Void NativeFrameGen.Bridge/LateCameraFn::Invoke(System.Int32,System.Int32,UnityEngine.Matrix4x4*,System.Int32,System.Single)'),
        @('NfgTimingV3','_timing','NativeFrameGen.TimingStats NativeFrameGen.Bridge/TimingFn::Invoke()')
    )
    foreach ($binding in $exports) {
        $export,$field,$signature = $binding
        $delegate = $bridge.Fields.Where({$_.Name -eq $field})[0].FieldType.Resolve()
        $abi = $delegate.CustomAttributes.Where({$_.AttributeType.Name -eq 'UnmanagedFunctionPointerAttribute'})[0]
        if (!$ctor.Body.Instructions.Where({$_.OpCode.Name -eq 'ldstr' -and $_.Operand -ceq $export}).Count -or
            $abi.ConstructorArguments[0].Value -ne [int][Runtime.InteropServices.CallingConvention]::Cdecl -or
            !$delegate.Methods.Where({$_.FullName -ceq $signature}).Count) {
            throw "Incorrect Mono binding for $export."
        }
    }
    $submit = $bridge.Methods.Where({$_.Name -eq 'Submit'})[0].Body.Instructions
    $camera = $bridge.Methods.Where({$_.Name -eq 'LateCamera'})[0].Body.Instructions
    if (!$submit.Where({$_.Operand.Name -eq 'get_frameCount'}).Count -or
        !$submit.Where({$_.Operand.FullName -eq 'System.Single NativeFrameGen.InputTiming::AgeMs(System.Int32)'}).Count -or
        !$submit.Where({$_.Operand.FullName -eq $exports[0][2]}).Count -or
        !$submit.Where({$_.Operand.FullName -eq $exports[1][2]}).Count -or
        !$camera.Where({$_.Operand.Name -eq 'get_unscaledDeltaTime'}).Count -or
        !$camera.Where({$_.Operand.FullName -eq $exports[1][2]}).Count) {
        throw 'Missing frame input timestamp, warp suppression or late camera timing.'
    }
    Write-Output 'PASS: V3 Mono exports, delegates, input clock and late camera calls.'

    # Harmony targets Update by name, so ordinary member resolution misses it.
    $inputType = $plugin.MainModule.GetTypeReferences().Where({$_.FullName -eq 'EFT.InputSystem.InputManager'})[0].Resolve()
    if (!$inputType.Methods.Where({$_.Name -eq 'Update' -and !$_.HasParameters -and !$_.IsStatic -and $_.HasBody}).Count) {
        throw 'The EFT input update is unavailable.'
    }
    $counter = $plugin.MainModule.GetType('NativeFrameGen.RaidCounter')
    foreach ($name in 'Attach','Clear') {
        $body = $counter.Methods.Where({$_.Name -eq $name})[0].Body.Instructions
        if (!$body.Where({$_.OpCode.Name -eq 'stfld' -and $_.Operand.Name -eq '_fpsCounterLabel'}).Count) {
            throw "RaidCounter.$name must redirect or restore the EFT fps 1 label."
        }
    }

    $required = @('UnityEngine.Camera::get_nonJitteredProjectionMatrix','UnityEngine.Camera::get_worldToCameraMatrix',
                  'Cutscene.InGameCutsceneController::IsPlaying','EFT.AnimationSequencePlayer.SequencePlayer::get_IsPlaying',
                  'EFT.UI.Screens.EftScreenManager::_instance','EFT.UI.TraderDialogScreen::_subtitlesView',
                  'BepInEx.Bootstrap.Chainloader::get_PluginInfos','EFT.Player::get_FirstPersonPointOfView',
                  'EFT.PlayerBody::PointOfView','EFT.HealthSystem.IHealthController::get_IsAlive',
                  'EFT.UI.PreloaderUI::get_FPSCounter','EFT.UI.TMP_FPSCounter::get_Active',
                  'EFT.UI.TMP_FPSCounter::_fpsCounterLabel','EFT.UI.TMP_FPSCounter::_layoutElement',
                  'EFT.UI.TMP_FPSCounter::_fpsMaxCounterLabel','UnityEngine.Canvas::get_rootCanvas',
                  'UnityEngine.Canvas::get_scaleFactor','UnityEngine.UI.Graphic::get_canvas',
                  'UnityEngine.UI.Graphic::get_color','UnityEngine.UI.Graphic::set_color',
                  'UnityEngine.RectTransform::get_rect','UnityEngine.Rect::get_width',
                  'UnityEngine.UI.LayoutElement::set_ignoreLayout','UnityEngine.UI.LayoutElement::set_minWidth',
                  'UnityEngine.UI.LayoutElement::get_minWidth','UnityEngine.UI.LayoutElement::get_preferredWidth',
                  'UnityEngine.UI.LayoutElement::set_preferredWidth','TMPro.TMP_Text::set_maxVisibleCharacters',
                  'TMPro.TMP_Text::set_fontSize','TMPro.TMP_Text::get_fontSize','TMPro.TMP_Text::get_rectTransform',
                  'TMPro.TMP_Text::get_text','TMPro.TMP_Text::set_text','TMPro.TMP_Text::GetPreferredValues',
                  'TMPro.TMP_Text::set_enableWordWrapping','TMPro.TMP_Text::set_enableAutoSizing',
                  'TMPro.TMP_Text::set_overflowMode','TMPro.TMP_Text::get_overflowMode',
                  'UnityEngine.GL::GetGPUProjectionMatrix','UnityEngine.GL::IssuePluginEvent',
                  'UnityEngine.Rendering.CommandBuffer::Blit','UnityEngine.Rendering.CommandBuffer::IssuePluginEvent',
                  'UnityEngine.Rendering.CommandBuffer::SetRenderTarget','UnityEngine.Rendering.CommandBuffer::DrawMesh',
                  'SSAAImpl::IsUsingDLSS','SSAAImpl::UsesFSR3Upscaler','SSAAPropagator::CopyDLSSResources',
                  'UnityEngine.Rendering.PostProcessing.TemporalAntialiasing::get_jitterPixelSpace',
                  'SSAA::Switch','DLSSWrapper::ObtainOptimalResolution','SSAAImpl::ComputeOptimalResamplingFactor')
    $seen = @{}
    $count = 0
    foreach ($ref in $plugin.MainModule.GetMemberReferences()) {
        $scope = $ref.DeclaringType.Scope.Name
        if ($scope -in 'netstandard','NativeFrameGen.dll') { continue }
        if ($scope -notin 'BepInEx','0Harmony','Comfort','Assembly-CSharp','Unity.Postprocessing.Runtime','UnityEngine.CoreModule',
                          'UnityEngine.UI','UnityEngine.UIModule','Unity.TextMeshPro') {
            throw "Unexpected plugin dependency: $scope"
        }
        if (!$ref.Resolve()) { throw "Cannot resolve $($ref.FullName) in $scope." }
        $seen["$($ref.DeclaringType.FullName)::$($ref.Name)"] = $true
        ++$count
    }
    foreach ($name in $required) {
        if (!$seen[$name]) { throw "Graphics member missing from client: $name" }
    }
    $dlaa = $plugin.MainModule.GetType('NativeFrameGen.Dlaa')
    if ($dlaa.Fields.Where({$_.Name -eq 'Native'})[0].Constant -ne 5) { throw 'Unexpected NVIDIA DLAA quality.' }
    $scale = $dlaa.Fields.Where({$_.Name -eq 'UpscalePath'})[0].Constant
    if ($scale -le 0 -or $scale -gt 0.999) { throw 'SSAAPropagator would skip native DLSS.' }
    Write-Output "PASS: BepInEx 5 metadata and $count member references for fps 1, capture and DLAA on Mono."
} finally {
    $plugin.Dispose()
    $resolver.Dispose()
}
