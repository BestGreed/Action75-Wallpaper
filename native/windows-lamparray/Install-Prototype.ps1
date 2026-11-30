[CmdletBinding()]
param([Parameter(Mandatory)][string]$WdkRoot)

$ErrorActionPreference='Stop'
$out=Join-Path $PSScriptRoot out
$log=Join-Path $out install.log
$devcon=(Resolve-Path -LiteralPath (Join-Path $WdkRoot 'tools\10.0.26100.0\x64\devcon.exe')).Path
Start-Transcript -LiteralPath $log -Force | Out-Null
try {
    $identity=[Security.Principal.WindowsIdentity]::GetCurrent()
    if(!([Security.Principal.WindowsPrincipal]::new($identity)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){throw 'Install requires an elevated process'}
    $nodes=@(Get-PnpDevice -PresentOnly -Class System | Where-Object FriendlyName -eq 'Action75 HMD Backlight')
    if($nodes.Count -gt 1){throw 'Multiple prototypes found'}
    if($nodes.Count -eq 1){
        $ids=(Get-PnpDeviceProperty -InstanceId $nodes[0].InstanceId -KeyName DEVPKEY_Device_HardwareIds).Data
        if($ids -notcontains 'ROOT\ACTION75LAMPRGB'){throw 'Unexpected device identity'}
    }
    $publicCert=Join-Path $out Action75LampTest.cer
    $cert=[System.Security.Cryptography.X509Certificates.X509Certificate2]::new($publicCert)
    $signature=Get-AuthenticodeSignature -LiteralPath (Join-Path $out Action75LampRgb.sys)
    if($cert.Thumbprint -ne $signature.SignerCertificate.Thumbprint){throw 'Test certificate does not match the driver'}
    Import-Certificate -FilePath $publicCert -CertStoreLocation 'Cert:\LocalMachine\Root' | Out-Null
    Import-Certificate -FilePath $publicCert -CertStoreLocation 'Cert:\LocalMachine\TrustedPublisher' | Out-Null
    $verb=if($nodes){'update'}else{'install'}
    & $devcon $verb (Join-Path $out Action75Lamp.inf) 'ROOT\ACTION75LAMPRGB'
    $exitCode=$LASTEXITCODE
    if($exitCode -notin @(0,1)){throw "DevCon install returned $exitCode"}
    $device=@(Get-PnpDevice -PresentOnly -Class System | Where-Object FriendlyName -eq 'Action75 HMD Backlight')
    if($device.Count -ne 1 -or $device[0].Status -ne 'OK'){throw 'The prototype device did not start'}
    $installed=(Get-PnpDeviceProperty -InstanceId $device[0].InstanceId -KeyName DEVPKEY_Device_DriverVersion).Data
    $expected=(Select-String -LiteralPath (Join-Path $out Action75Lamp.inf) -Pattern '^DriverVer=[^,]+,(\S+)$').Matches[0].Groups[1].Value
    if($installed -ne $expected){throw "Installed version $installed does not match $expected"}
    $device | Format-Table Status,Class,FriendlyName,InstanceId
} catch {
    Write-Host $_.ToString()
    throw
} finally {
    Stop-Transcript | Out-Null
}
