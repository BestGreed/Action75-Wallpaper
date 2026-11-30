param([switch]$DryRun,[switch]$CheckMap,[string]$StopFile=(Join-Path $PSScriptRoot 'stop-bridge'))
$ErrorActionPreference='Stop'
Add-Type -Path (Join-Path $PSScriptRoot BacklightBridge.cs)
if($CheckMap) {
    $expected=@(0,1,2,3,4,5,6,7)
    $actual=@(0,36,73,109,146,182,219,255 | ForEach-Object { [BacklightBridge]::Map($_) })
    if(Compare-Object $expected $actual -SyncWindow 0){throw 'Mapping differs'}
    $steps=@(0..255 | ForEach-Object { [BacklightBridge]::Map($_) })
    for($i=1; $i -lt $steps.Count; $i++){
        if($steps[$i] -lt $steps[$i-1] -or $steps[$i] -gt $steps[$i-1]+1){throw 'Mapping is not monotone'}
    }
    "Intensity mapping passed for all 256 values. Eight levels: $actual"
    exit
}
$instance=$null
if(!$DryRun){
    $physical=@(Get-PnpDevice -PresentOnly -Class HIDClass | Where-Object InstanceId -like 'HID\VID_1CA6&PID_1A0B&MI_02\*')
    if($physical.Count -ne 1){throw 'Expected one Action75 XSHID collection'}
    $instance=$physical[0].InstanceId
}
[BacklightBridge]::Run($instance,$DryRun.IsPresent,$StopFile)
