param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client)
$ErrorActionPreference = 'Stop'
if ([Environment]::Version.Major -lt 10) {
    Write-Output 'SKIP: loading the managed settings test requires PowerShell on .NET 10 or later.'
    return
}
foreach ($dep in 'core/BepInEx.Core.dll','core/Il2CppInterop.Runtime.dll','interop/Il2Cppmscorlib.dll','interop/UnityEngine.CoreModule.dll') {
    [void][Reflection.Assembly]::LoadFrom((Join-Path $GameRoot "BepInEx/$dep"))
}
$plugin = [Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $Client).Path)
$frame = $plugin.GetType('NativeFrameGen.Frame',$true)
if ([Runtime.InteropServices.Marshal]::SizeOf([type]$frame) -ne 216 -or
    [Runtime.InteropServices.Marshal]::OffsetOf($frame,'Projection').ToInt32() -ne 152) {
    throw 'Managed frame does not match native view and projection offsets.'
}
$static = [Reflection.BindingFlags]'Static,NonPublic'
$instance = [Reflection.BindingFlags]'Instance,NonPublic'
$method = $plugin.GetType('NativeFrameGen.Availability',$true).GetMethod('Modes',$static)
$type = $plugin.GetType('NativeFrameGen.ModeSetting',$true)
$ctor = $type.GetConstructors($instance)[0]
$value = $type.GetProperty('Value',$instance)
$cfg = Join-Path $PSScriptRoot '../artifacts/settings-test.cfg'
function Read-GenerationSelection($choices) {
    $file = [BepInEx.Configuration.ConfigFile]::new([IO.Path]::GetFullPath($cfg),$false)
    return $ctor.Invoke(@($file,$choices))
}
foreach ($limit in 0,2,3,4,5,6,9) {
    $choices = $method.Invoke($null,@($limit))
    if ($choices.Length -ne 1+[Math]::Clamp([int]$limit,1,6)) { throw "Unexpected modes for $limit" }
    Set-Content -LiteralPath $cfg -Value '[Graphics]'
    $mode = Read-GenerationSelection $choices
    if ([int]$value.GetValue($mode) -ne 0) { throw 'Default mode must be off.' }
    foreach ($choice in $choices) {
        $value.SetValue($mode,$choice)
        $reloaded = Read-GenerationSelection $choices
        if ($value.GetValue($reloaded) -ne $choice) { throw "Lost setting $choice." }
    }
}
Set-Content -LiteralPath $cfg -Value "[Graphics]`nEnabled = true"
$mode = Read-GenerationSelection $choices
if ([int]$value.GetValue($mode) -ne 1) { throw 'FSR checkbox migration failed.' }
$value.SetValue($mode,$choices[0])
if ([int]$value.GetValue((Read-GenerationSelection $choices)) -ne 0) { throw 'Legacy setting overwrote Off.' }
$value.SetValue($mode,$choices[6])
$noNvidia = $method.Invoke($null,@(0))
if ([int]$value.GetValue((Read-GenerationSelection $noNvidia)) -ne 0) { throw 'Unavailable selection should be off.' }
Write-Output 'PASS: frame layout, supported mode lists, config persistence, migration and unavailable GPU fallback.'
