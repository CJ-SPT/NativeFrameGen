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
if ([Runtime.InteropServices.Marshal]::SizeOf([type]$frame) -ne 220 -or
    [Runtime.InteropServices.Marshal]::OffsetOf($frame,'TargetFps').ToInt32() -ne 216 -or
    [Runtime.InteropServices.Marshal]::SizeOf([type]$plugin.GetType('NativeFrameGen.DisplayStats',$true)) -ne 20 -or
    [Runtime.InteropServices.Marshal]::OffsetOf($frame,'Projection').ToInt32() -ne 152) {
    throw 'Managed frame does not match native view and projection offsets.'
}
$static = [Reflection.BindingFlags]'Static,NonPublic'
$instance = [Reflection.BindingFlags]'Instance,NonPublic'

# Menu and scope transitions cut history once. Consecutive frames in either
# view can interpolate for the entire time the camera supplies valid inputs.
$view = $plugin.GetType('NativeFrameGen.RaidView',$true)
$makeView = $view.GetConstructors()[0]
$play = $makeView.Invoke(@($false,$false))
$menu = $makeView.Invoke(@($false,$true))
$scope = $makeView.Invoke(@($true,$false))
$continues = $view.GetMethod('Continues',$instance)
$dt = [float](1/60)
foreach ($transition in @(@($play,$menu),@($menu,$play),@($play,$scope),@($scope,$play),@($scope,$menu))) {
    if ($continues.Invoke($transition[1],@($transition[0],10,11,$dt))) { throw 'Blended across a menu or scope change.' }
}
for ($i = 1; $i -le 1200; $i++) {
    if (!$continues.Invoke($menu,@($menu,$i,($i+1),$dt))) { throw "Lost menu history at frame $i." }
}
if ($continues.Invoke($play,@($play,-1,0,$dt)) -or $continues.Invoke($play,@($play,10,12,$dt)) -or
    $continues.Invoke($play,@($play,10,11,[float]0.2)) -or !$continues.Invoke($play,@($play,11,12,$dt))) {
    throw 'Incorrect history reset on a fresh camera, frame gap, hitch or resume.'
}
Write-Output 'PASS: menu and scope transitions, 20 seconds of menu history, camera gaps and resume.'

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
    $choices = $method.Invoke($null,@($limit,0))
    if ($choices.Length -ne 1+[Math]::Clamp([int]$limit,1,6)+[int]($limit -ge 3)) { throw "Unexpected modes for $limit" }
    if ((10 -in [int[]]$choices) -ne ($limit -ge 3)) { throw 'Dynamic requires NVIDIA MFG.' }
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
$noNvidia = $method.Invoke($null,@(0,0))
if ([int]$value.GetValue((Read-GenerationSelection $noNvidia)) -ne 0) { throw 'Unavailable selection should be off.' }
Write-Output 'PASS: frame layout, supported mode lists, config persistence, migration and unavailable GPU fallback.'

$availability = $plugin.GetType('NativeFrameGen.Availability',$true)
$value.SetValue($mode,$choices[-1])
if ([int]$choices[-1] -ne 10 -or $availability.GetMethod('IsIntel',$static).Invoke($null,@($choices[-1])) -or
    (Get-Content -Raw $cfg) -notmatch 'Mode = NVIDIA DLSS \(Dynamic\)') { throw 'Incorrect Dynamic backend or label.' }
if ([int]$value.GetValue((Read-GenerationSelection $method.Invoke($null,@(2,4)))) -ne 0) {
    throw 'Missing NVIDIA MFG must fall back to Off even when XeSS 4x is available.'
}
$bindTarget = $availability.GetMethod('BindTarget',$static)
function Read-DynamicTarget {
    $file = [BepInEx.Configuration.ConfigFile]::new([IO.Path]::GetFullPath($cfg),$false)
    return $bindTarget.Invoke($null,(,$file))
}
$target = Read-DynamicTarget
if ($target.Value -ne 0) { throw 'Dynamic must default to monitor refresh.' }
$target.Value = 144
if ((Read-DynamicTarget).Value -ne 144) { throw 'Lost Dynamic FPS target.' }
$target.Value = -1
if ($target.Value -ne 0) { throw 'Negative Dynamic target.' }
Write-Output 'PASS: NVIDIA Dynamic routing, fallback, automatic refresh and custom FPS target.'

# Intel IDs 7..9 must survive missing NVIDIA entries and changes in GPU capabilities.
foreach ($limits in @(@(0,2),@(0,4),@(2,2),@(3,3),@(6,2),@(6,5))) {
    $xeChoices = $method.Invoke($null,$limits)
    $xeCount = [Math]::Min(4,[int]$limits[1])-1
    $xeStart = 1+[Math]::Max(1,[int]$limits[0])+[int]($limits[0] -ge 3)
    if ($xeChoices.Length -ne $xeStart+$xeCount) { throw 'Incorrect Intel mode count.' }
    Set-Content -LiteralPath $cfg -Value '[Graphics]'
    $xe = Read-GenerationSelection $xeChoices
    for ($j=0; $j -lt $xeCount; $j++) {
        $choice = $xeChoices[$xeStart+$j]
        if ([int]$choice -ne 7+$j) { throw 'Incorrect XeSS bridge mode.' }
        $value.SetValue($xe,$choice)
        if ($value.GetValue((Read-GenerationSelection $xeChoices)) -ne $choice) { throw "Lost $choice." }
        if ((Get-Content -Raw $cfg) -notmatch [regex]::Escape("Mode = Intel XeSS ($($j+2)x)")) { throw 'Incorrect XeSS label.' }
    }
    if ([int]$value.GetValue((Read-GenerationSelection $choices)) -ne 0) { throw 'Missing XeSS must fall back to Off.' }
}
Write-Output 'PASS: independent Intel and NVIDIA capability limits, dropdown mapping, saved labels and fallback.'

# The 9070 XT has no NVIDIA modes, so XeSS 2x is dropdown index 2 but native mode 7.
$amdChoices = $method.Invoke($null,@(0,2))
$intel = $amdChoices[2]
$ft = $plugin.GetType('NativeFrameGen.FrameFeedback',$true)
$feedback = [Activator]::CreateInstance($ft,$true)
$observe = $ft.GetMethod('Observe',$instance)
$message = $ft.GetMethod('Message',$instance)
$wait = $ft.GetMethod('Wait',$instance)
$counts = [Activator]::CreateInstance($plugin.GetType('NativeFrameGen.Stats',$true))
[void]$observe.Invoke($feedback,@($intel,$counts,[float]1))
$counts.Originals = 75
$counts.Generated = 150
$counts.Extras = 73
$counts.Dropped = 2
[void]$observe.Invoke($feedback,@($intel,$counts,[float]2))
[void]$wait.Invoke($feedback,@($intel,'Paused',$true))
if ($message.Invoke($feedback,@($intel)) -notlike '*XeSS queued 75 original and 73 generated*2 dropped*' -or
    $message.Invoke($feedback,@($amdChoices[1]))) { throw 'Wrong XeSS readout after pause or mode change.' }
[void]$observe.Invoke($feedback,@($intel,$counts,[float]20))
$counts.Originals += 60
[void]$observe.Invoke($feedback,@($intel,$counts,[float]21))
if ($message.Invoke($feedback,@($intel)) -notlike '*60 original and 0 generated*') { throw 'Stale output after resume.' }
[void]$wait.Invoke($feedback,@($intel,'Missing upscaler',$false))
[void]$wait.Invoke($feedback,@($intel,'Paused',$true))
if ($message.Invoke($feedback,@($intel)) -ne 'Missing upscaler') { throw 'Lost the capture blocker when opening Graphics.' }
Write-Output 'PASS: Radeon menu mapping, actual XeSS queue counts, pause, resume and diagnostic messages.'

# Saving a DLAA-only edit must work even without NVIDIA frame generation.
Set-Content -LiteralPath $cfg -Value '[Graphics]'
$file = [BepInEx.Configuration.ConfigFile]::new([IO.Path]::GetFullPath($cfg),$false)
$mode = $ctor.Invoke(@($file,$noNvidia))
$bind = $plugin.GetType('NativeFrameGen.Availability').GetMethod('BindDlaa',$static)
$dlaa = $bind.Invoke($null,(,$file))
if ($dlaa.Value) { throw 'DLAA must be opt-in.' }
$edits = $plugin.GetType('NativeFrameGen.GraphicsEdits',$true)
$edit = $edits.GetConstructors()[0]
$commit = $edits.GetMethod('Commit',$instance)
$dirty = $edits.GetProperty('HasChanges',$instance)
$empty = $edit.Invoke(@($null,$null))
$on = $edit.Invoke(@($null,$true))
if ($dirty.GetValue($empty) -or !$dirty.GetValue($on) -or $dlaa.Value) { throw 'Incorrect unsaved DLAA state.' }
$pending = $commit.Invoke($on,@($mode,$dlaa,$on))
if ($dirty.GetValue($pending) -or !$dlaa.Value -or [int]$value.GetValue($mode) -ne 0) {
    throw 'DLAA failed to save independently of frame generation.'
}
$reload = [BepInEx.Configuration.ConfigFile]::new([IO.Path]::GetFullPath($cfg),$false)
if (!$bind.Invoke($null,(,$reload)).Value) { throw 'Lost DLAA setting on reload.' }
$both = $edit.Invoke(@($noNvidia[1],$false))
$pending = $commit.Invoke($both,@($mode,$dlaa,$both))
if ($dirty.GetValue($pending) -or $dlaa.Value -or [int]$value.GetValue($mode) -ne 1) {
    throw 'Failed to save both graphics settings together.'
}
Write-Output 'PASS: DLAA default, draft, save, reload, independent and combined frame generation settings.'

$measure = $plugin.GetType('NativeFrameGen.DlaaStatus',$true).GetMethod('Measure',$static)
function Test-DlaaReadout($expected, [object[]]$inputs) {
    $reading = $measure.Invoke($null,$inputs)
    if ($reading.State.ToString() -ne $expected) { throw "Expected $expected, got $reading" }
}
Test-DlaaReadout 'Waiting' @($true,$false,2560,1440,2560,1440,2560,1440)
Test-DlaaReadout 'Upscaling' @($false,$true,1707,960,1707,960,2560,1440)
Test-DlaaReadout 'Upscaling' @($false,$true,2560,1440,2560,1440,2560,1440)
Test-DlaaReadout 'Failed' @($true,$true,1707,960,1707,960,2560,1440)
Test-DlaaReadout 'Failed' @($true,$true,2560,1440,1707,960,2560,1440)
Test-DlaaReadout 'Active' @($true,$true,2560,1440,2560,1440,2560,1440)
Write-Output 'PASS: DLAA readout requires an evaluated native profile and matching camera, DLSS and output dimensions.'
