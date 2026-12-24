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
    $dependency = $entry.CustomAttributes.Where({$_.AttributeType.Name -eq 'BepInDependency'})[0]
    if ($attribute.ConstructorArguments[2].Value -ne $plugin.Name.Version.ToString(3) -or
        $dependency.ConstructorArguments[0].Value -cne 'com.SPT.core' -or
        $dependency.ConstructorArguments[1].Value -ne '4.1.0') {
        throw 'Incorrect plugin version or SPT dependency.'
    }
    foreach ($name in 'Awake','Update','LateUpdate','OnDestroy') {
        if (!$entry.Methods.Where({$_.Name -eq $name -and !$_.IsStatic -and !$_.HasParameters}).Count) {
            throw "Missing Unity lifecycle method $name."
        }
    }
    $required = @('UnityEngine.Camera::get_nonJitteredProjectionMatrix','UnityEngine.Camera::get_worldToCameraMatrix',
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
        if ($scope -notin 'BepInEx','0Harmony','Comfort','Assembly-CSharp','Unity.Postprocessing.Runtime','UnityEngine.CoreModule') {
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
    Write-Output "PASS: BepInEx 5 metadata and $count member references for the Mono client."
} finally {
    $plugin.Dispose()
    $resolver.Dispose()
}
