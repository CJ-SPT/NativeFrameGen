param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client,
      [Parameter(Mandatory)][string]$GameAssembly,
      [string]$HollywoodCamAssembly)
$ErrorActionPreference = 'Stop'
$managed = Join-Path $GameRoot 'EscapeFromTarkov_Data\Managed'
foreach ($name in 'UnityEngine.CoreModule','UnityEngine','UnityEngine.UI','UnityEngine.UIModule','Comfort','Comfort.Unity',
                  'Sirenix.Serialization','Sirenix.Utilities','Unity.TextMeshPro','Unity.Postprocessing.Runtime') {
    [void][Reflection.Assembly]::LoadFrom("$managed\$name.dll")
}
foreach ($name in 'BepInEx','0Harmony') {
    [void][Reflection.Assembly]::LoadFrom((Join-Path $GameRoot "BepInEx\core\$name.dll"))
}
$asm = [Reflection.Assembly]::LoadFrom($GameAssembly)
$plugin = [Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $Client).Path)
$frame = $plugin.GetType('NativeFrameGen.Frame',$true)
if ([Runtime.InteropServices.Marshal]::SizeOf([type]$frame) -ne 220 -or
    [Runtime.InteropServices.Marshal]::OffsetOf($frame,'View').ToInt32() -ne 88 -or
    [Runtime.InteropServices.Marshal]::OffsetOf($frame,'TargetFps').ToInt32() -ne 216 -or
    [Runtime.InteropServices.Marshal]::SizeOf([type]$plugin.GetType('NativeFrameGen.DisplayStats',$true)) -ne 20 -or
    [Runtime.InteropServices.Marshal]::SizeOf([type]$plugin.GetType('NativeFrameGen.WarpStats',$true)) -ne 8 -or
    [Runtime.InteropServices.Marshal]::OffsetOf($frame,'Projection').ToInt32() -ne 152) {
    throw 'Managed frame does not match native view and projection offsets.'
}
$static = [Reflection.BindingFlags]'Static,NonPublic'
$instance = [Reflection.BindingFlags]'Instance,NonPublic'

$cinematic = $plugin.GetType('NativeFrameGen.RaidContext',$true).GetMethod('IsCinematicScreen',$static)
foreach ($screen in [Enum]::GetValues($asm.GetType('EFT.UI.Screens.EEftScreenType',$true))) {
    $expected = $screen.ToString() -in 'TraderDialog','EventDialog'
    if ($cinematic.Invoke($null,@($screen)) -ne $expected) {
        throw "Wrong capture policy for EFT screen $screen."
    }
}
Write-Output 'PASS: dialogue screens pause capture while normal menus remain eligible.'

$timingType = $plugin.GetType('NativeFrameGen.TimingStats',$true)
if ([Runtime.InteropServices.Marshal]::SizeOf([type]$timingType) -ne 44) { throw 'Unexpected NfgTimingV3 size.' }
$timingFields = 'Originals','Extras','Seconds','P95Ms','LongestMs','InputSamples','InputToPresentMs','GameMs','RenderMs','QueueMs','WorkerMs'
for ($i = 0; $i -lt $timingFields.Length; $i++) {
    if ([Runtime.InteropServices.Marshal]::OffsetOf($timingType,$timingFields[$i]).ToInt32() -ne 4*$i) {
        throw "Incorrect NfgTimingV3 offset for $($timingFields[$i])."
    }
}
$sample = [Activator]::CreateInstance($timingType)
$counterText = $timingType.GetMethod('CounterText',$instance)
if ($counterText.Invoke($sample,@($false))) { throw 'An empty timing window must not produce a rate.' }
$sample.Originals = 90
$sample.Extras = 85
$sample.Seconds = [float]1.25
$sample.P95Ms = [float]8.25
$text = $counterText.Invoke($sample,@($false))
if ($text -notmatch '^140 FPS \(72 base\) \| 8[.,][23]ms p95 \| -- input$') {
    throw "Original and total rates must share one window. Got $text."
}
$sample.InputSamples = 66
$sample.InputToPresentMs = [float]45.3
$sample.QueueMs = [float]14.6
$sample.Seconds = [float]1
$sample.Originals = 66
$sample.P95Ms = [float]6.2
foreach ($extras in 0,66,114,132,264,330) {
    $sample.Extras = $extras
    $text = $counterText.Invoke($sample,@($false))
    if (!$text.StartsWith("$(66+$extras) FPS (66 base)") -or $text -notmatch '\| 6[.,]2ms p95 \| 45ms input$' -or
        $text.Length -gt 45 -or $counterText.Invoke($sample,@($true)) -ne "$(66+$extras) FPS (66 base) | 45ms input") {
        throw "A multiplier changed the base rate or input readout. Got $text."
    }
}
Write-Output 'PASS: fps 1 measures originals independently of multipliers, including 66 to 180 FPS.'
$width = $plugin.GetType('NativeFrameGen.RaidCounter',$true).GetMethod('CounterWidth',$static)
foreach ($canvas in 640,960,1280,1920,2560,3840) {
    $reserved = $width.Invoke($null,@([float]360,[float]$canvas))
    if ($reserved -ne [Math]::Min(368,[int]($canvas*.4))) { throw 'Counter exceeded its width budget.' }
}
Write-Output 'PASS: compact fps 1 layout for 640 to 3840 canvas units.'

# Inject a known tick offset into the test process only. Allow the real time
# spent in reflection but never reuse an adjacent frame's input timestamp.
$inputClock = $plugin.GetType('NativeFrameGen.InputTiming',$true)
$ageMs = $inputClock.GetMethod('AgeMs',$static)
$ticks = $inputClock.GetField('_ticks',$static)
$inputClock.GetField('_frame',$static).SetValue($null,117)
foreach ($age in 5,15,60) {
    $start = [Diagnostics.Stopwatch]::GetTimestamp()
    $ticks.SetValue($null,[long]($start - $age * [Diagnostics.Stopwatch]::Frequency / 1000))
    $measured = $ageMs.Invoke($null,@(117))
    $elapsed = [Diagnostics.Stopwatch]::GetElapsedTime($start).TotalMilliseconds
    if ($measured -lt $age-.001 -or $measured -gt $age+$elapsed+.001 -or
        $ageMs.Invoke($null,@(116)) -ne -1 -or $ageMs.Invoke($null,@(118)) -ne -1) {
        throw 'Input timing used the wrong time scale or accepted a mismatched Unity frame.'
    }
}
$inputClock.GetMethod('Uninstall',$static).Invoke($null,$null)
if ($ageMs.Invoke($null,@(117)) -ne -1) { throw 'Stale input timestamp after uninstall.' }
Write-Output 'PASS: input clock scale, matching Unity frame IDs and cleanup.'

$hollywood = $plugin.GetType('NativeFrameGen.HollywoodCam',$true)
$resolve = $hollywood.GetMethod('ResolveView',$static)
if ($null -ne $resolve.Invoke($null,@($plugin))) { throw 'Unexpected HollywoodCam component in the client.' }
if ($HollywoodCamAssembly) {
    $optional = [Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $HollywoodCamAssembly).Path)
    $component = $resolve.Invoke($null,@($optional))
    $metadata = $optional.GetType('HollywoodCam.Plugin',$true).CustomAttributes.Where({
        $_.AttributeType.Name -eq 'BepInPlugin'
    })[0]
    if ($component.FullName -cne 'HollywoodCam.ThirdPersonView' -or
        $metadata.ConstructorArguments[0].Value -cne $hollywood.GetField('Id',$static).GetRawConstantValue()) {
        throw 'HollywoodCam plugin ID or ThirdPersonView type mismatch.'
    }
    Write-Output "PASS: detected HollywoodCam $($metadata.ConstructorArguments[2].Value) and its Unity view component."
}
$allows = $hollywood.GetMethod('Allows',$static)
foreach ($pov in [Enum]::GetValues($asm.GetType('EFT.EPointOfView',$true))) {
    foreach ($alive in $false,$true) {
        foreach ($active in $false,$true) {
            $expected = $alive -and ($pov -eq 'FirstPerson' -or ($pov -eq 'ThirdPerson' -and $active))
            if ($allows.Invoke($null,@($pov,$alive,$active)) -ne $expected) {
                throw "Unexpected camera eligibility for $pov, alive=$alive, active=$active."
            }
        }
    }
}
Write-Output 'PASS: first person, optional third person, disabled camera, death and free camera.'

# Reset once when switching views, even when the camera and FOV are unchanged.
$view = $plugin.GetType('NativeFrameGen.RaidView',$true)
$makeView = $view.GetConstructors()[0]
$play = $makeView.Invoke(@($false,$false,$false))
$menuView = $makeView.Invoke(@($false,$true,$false))
$scope = $makeView.Invoke(@($true,$false,$false))
$third = $makeView.Invoke(@($false,$false,$true))
$thirdMenu = $makeView.Invoke(@($false,$true,$true))
$thirdScope = $makeView.Invoke(@($true,$false,$true))
$views = $play,$menuView,$scope,$third,$thirdMenu,$thirdScope
$continues = $view.GetMethod('Continues',$instance)
$suppress = $view.GetProperty('SuppressWarp',$instance)
$dt = [float](1/60)
foreach ($currentView in $views) {
    if ($suppress.GetValue($currentView) -ne (!$currentView.Equals($play))) { throw "Incorrect warp policy for $currentView." }
    foreach ($previousView in $views) {
        if ($continues.Invoke($currentView,@($previousView,10,11,$dt)) -ne $currentView.Equals($previousView)) {
            throw "Incorrect history between $previousView and $currentView."
        }
    }
}
for ($i = 1; $i -le 1200; $i++) {
    if (!$continues.Invoke($menuView,@($menuView,$i,($i+1),$dt))) { throw "Lost menu history at frame $i." }
    if (!$continues.Invoke($third,@($third,$i,($i+1),$dt))) { throw "Lost third-person history at frame $i." }
}
if ($continues.Invoke($play,@($play,-1,0,$dt)) -or $continues.Invoke($play,@($play,10,12,$dt)) -or
    $continues.Invoke($play,@($play,10,11,[float]0.2)) -or !$continues.Invoke($play,@($play,11,12,$dt))) {
    throw 'Incorrect history reset on a fresh camera, frame gap, hitch or resume.'
}
Write-Output 'PASS: HollywoodCam, menu, scope and first-person ADS switches, warp suppression, 1200 consecutive frames, gaps and resume.'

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
$ft.GetProperty('WarpStatus',$instance).SetValue($feedback,'Ready')
$thirdPerson = $ft.GetProperty('ThirdPerson',$instance)
$warpMessage = $ft.GetProperty('WarpMessage',$instance)
$thirdPerson.SetValue($feedback,$true)
if ($warpMessage.GetValue($feedback) -notlike '*HollywoodCam*') { throw 'Missing third-person warp explanation.' }
$thirdPerson.SetValue($feedback,$false)
if ($warpMessage.GetValue($feedback) -ne 'Ready') { throw 'Lost warp status on return to first person.' }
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
$bindWarp = $availability.GetMethod('BindWarp',$static)
$warp = $bindWarp.Invoke($null,(,$file))
if ($warp.Value) { throw 'Frame Warp must default to off.' }
if ($dlaa.Value) { throw 'DLAA must be opt-in.' }
$edits = $plugin.GetType('NativeFrameGen.GraphicsEdits',$true)
$edit = $edits.GetConstructors()[0]
$commit = $edits.GetMethod('Commit',$instance)
$dirty = $edits.GetProperty('HasChanges',$instance)
$empty = $edit.Invoke(@($null,$null,$null))
$on = $edit.Invoke(@($null,$true,$null))
if ($dirty.GetValue($empty) -or !$dirty.GetValue($on) -or $dlaa.Value) { throw 'Incorrect unsaved DLAA state.' }
$pending = $commit.Invoke($on,@($mode,$dlaa,$warp,$on))
if ($dirty.GetValue($pending) -or !$dlaa.Value -or [int]$value.GetValue($mode) -ne 0) {
    throw 'DLAA failed to save independently of frame generation.'
}
$reload = [BepInEx.Configuration.ConfigFile]::new([IO.Path]::GetFullPath($cfg),$false)
if (!$bind.Invoke($null,(,$reload)).Value) { throw 'Lost DLAA setting on reload.' }
$both = $edit.Invoke(@($noNvidia[1],$false,$null))
$pending = $commit.Invoke($both,@($mode,$dlaa,$warp,$both))
if ($dirty.GetValue($pending) -or $dlaa.Value -or [int]$value.GetValue($mode) -ne 1) {
    throw 'Failed to save both graphics settings together.'
}
Write-Output 'PASS: DLAA default, draft, save, reload, independent and combined frame generation settings.'

$issue = $availability.GetMethod('WarpIssue',$static)
foreach ($choice in $method.Invoke($null,@(6,4))) {
    $allowed = [int]$choice -in 0,2,3,4,5,6,10
    $inputs = @($choice,$true,$true,$true,$true)
    if ([bool]$issue.Invoke($null,$inputs) -eq $allowed) { throw "Incorrect Frame Warp eligibility for $choice." }
    foreach ($i in 1..4) {
        $inputs[$i] = $false
        if (!$issue.Invoke($null,$inputs)) { throw "Missing Frame Warp requirement $i." }
        $inputs[$i] = $true
    }
}
$warpOn = $edit.Invoke(@($null,$null,$true))
if (!$dirty.GetValue($warpOn) -or $warp.Value) { throw 'Frame Warp edit applied before Save.' }
$pending = $commit.Invoke($warpOn,@($mode,$dlaa,$warp,$on))
if (!$warp.Value -or !$pending.Dlaa -or $pending.FrameWarp -or $dlaa.Value -or [int]$value.GetValue($mode) -ne 1) {
    throw 'Saving Frame Warp should preserve new edits and unrelated settings.'
}
$reload = [BepInEx.Configuration.ConfigFile]::new([IO.Path]::GetFullPath($cfg),$false)
if (!$bindWarp.Invoke($null,(,$reload)).Value) { throw 'Lost Frame Warp preference.' }
Write-Output 'PASS: Frame Warp opt-in, independent save, persistence, Reflex, HUD, GPU, runtime and backend requirements.'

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

# Exercise the graphics callbacks with SPT settings objects, without a Unity scene.
$static = [Reflection.BindingFlags]'Static,NonPublic'
$instance = [Reflection.BindingFlags]'Instance,NonPublic,Public'
$menu = $plugin.GetType('NativeFrameGen.GraphicsMenu',$true)
$av = $plugin.GetType('NativeFrameGen.Availability',$true)
$type = $plugin.GetType('NativeFrameGen.ModeSetting',$true)
$cfg = Join-Path $PSScriptRoot '../artifacts/menu-test.cfg'
Set-Content -LiteralPath $cfg -Value '[Graphics]'
$file = [BepInEx.Configuration.ConfigFile]::new($cfg,$false)
$choices = $av.GetMethod('Modes',$static).Invoke($null,@(3,0))
$mode = $type.GetConstructors($instance)[0].Invoke(@($file,$choices))
$enabled = $av.GetMethod('BindDlaa',$static).Invoke($null,(,$file))
$menuWarp = $av.GetMethod('BindWarp',$static).Invoke($null,(,$file))
$state = $menu.GetConstructors($instance)[0].Invoke(@($mode,$choices,[BepInEx.Logging.ManualLogSource]::new("GraphicsMenu tests"),$true,$null,$enabled,$null,$null,$null,$menuWarp,$null,$true,$true))
$menu.GetField('_active',$static).SetValue($null,$state)
$controllerType = $asm.GetType('EFT.UI.Settings.SettingsScreen+SettingsScreenController',$true)
$groupType = $controllerType.GetNestedType('SettingsGroups')
$graphicsType = $asm.GetType('EFT.Settings.Graphics.GraphicsSettingsGroup',$true)
$tab = $asm.GetType('EFT.UI.Settings.GraphicsSettingsTab',$true)
$anchor = $tab.GetMethod('SetUpFsr3Blocker')
$field = $menu.GetMethod('AddRow',$static).GetParameters()[2]
if (!$anchor -or $tab.GetField($field.Name.Substring(3),$instance).FieldType -ne $field.ParameterType) {throw 'Missing anchor or field mismatch'}
Write-Output 'PASS: anchor and protected field binding'
$group = [Runtime.CompilerServices.RuntimeHelpers]::GetUninitializedObject($groupType)
$other = [Runtime.CompilerServices.RuntimeHelpers]::GetUninitializedObject($groupType)
$ctrl = [Runtime.CompilerServices.RuntimeHelpers]::GetUninitializedObject($controllerType)
$graphics = [Runtime.CompilerServices.RuntimeHelpers]::GetUninitializedObject($graphicsType)
$group.Graphics = $graphics
$ctrl.TempSettings = $group
$menu.GetField('_settings',$instance).SetValue($state,$graphics)
$draft = $menu.GetField('_draft',$instance)
$edit = $draft.FieldType.GetConstructors()[0].Invoke(@($choices[-1],$true,$true))
$draft.SetValue($state,$edit)
$ours = @($group,$true)
$theirs = @($other,$true)
$menu.GetMethod('Compare',$static).Invoke($null,$ours)
$menu.GetMethod('Compare',$static).Invoke($null,$theirs)
if ($ours[1] -or !$theirs[1]) { throw 'Dirty flag mismatch' }
Write-Output 'PASS: dirty flag isolated to active settings group'
$menu.GetMethod('Reverted',$static).Invoke($null,(,$ctrl))
if ($dirty.GetValue($draft.GetValue($state)) -or $enabled.Value -or $menuWarp.Value) { throw 'Revert committed settings' }
Write-Output 'PASS: discard clears draft'
$draft.SetValue($state,$edit)
$save = [Threading.Tasks.TaskCompletionSource[bool]]::new()
$menu.GetMethod('Saved',$static).Invoke($null,@($ctrl,$save.Task))
if ($enabled.Value -or $menuWarp.Value) { throw 'Saved before task completed' }
$menu.GetField('_settings',$instance).SetValue($state,$null)
$draft.SetValue($state,[Activator]::CreateInstance($draft.FieldType))
$save.SetResult($true)
$menu.GetMethod('Update',$instance).Invoke($state,@())
if (!$enabled.Value -or !$menuWarp.Value -or $type.GetProperty('Value',$instance).GetValue($mode) -ne $choices[-1]) { throw 'Save lost after close' }
Write-Output 'PASS: successful save after screen close'

$menu.GetField('_settings',$instance).SetValue($state,$graphics)
$off = $draft.FieldType.GetConstructors()[0].Invoke(@($choices[0],$false,$false))
foreach ($outcome in 'Cancellation','Exception') {
    $draft.SetValue($state,$off)
    $save = [Threading.Tasks.TaskCompletionSource[bool]]::new()
    $menu.GetMethod('Saved',$static).Invoke($null,@($ctrl,$save.Task))
    if ($outcome -eq 'Cancellation') { $save.SetCanceled() }
    else { $save.SetException([InvalidOperationException]::new('simulated failure')) }
    $menu.GetMethod('Update',$instance).Invoke($state,@())
    if (!$enabled.Value -or !$menuWarp.Value -or $type.GetProperty('Value',$instance).GetValue($mode) -ne $choices[-1]) { throw 'Unsuccessful save modified settings' }
    Write-Output "PASS: $outcome on save preserves settings"
}
