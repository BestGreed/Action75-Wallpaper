[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$WdkRoot,
    [Parameter(Mandatory)][string]$VcVars,
    [string]$SdkRoot=(Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10')
)
$ErrorActionPreference='Stop'
$wdk=(Resolve-Path -LiteralPath $WdkRoot).Path
$kit=(Resolve-Path -LiteralPath $SdkRoot).Path
$vc=(Resolve-Path -LiteralPath $VcVars).Path
Push-Location $PSScriptRoot
try {
$env:A75_WDK=$wdk
$env:A75_KIT=$kit
New-Item -ItemType Directory -Path out -Force | Out-Null
$c='call "'+$vc+'" && cl /nologo /kernel /c /TC /std:c17 /W4 /O2 /GS /DKMDF_VERSION_MAJOR=1 /DKMDF_VERSION_MINOR=33 /D_AMD64_ /DNTDDI_VERSION=0x0A00000C /I"%A75_WDK%\Include\10.0.26100.0\km" /I"%A75_KIT%\Include\10.0.26100.0\shared" /I"%A75_WDK%\Include\wdf\kmdf\1.33" /Foout\Lamp.obj Lamp.c && link /nologo /driver /subsystem:native /entry:FxDriverEntry /nodefaultlib /integritycheck /machine:x64 /out:out\Action75LampRgb.sys out\Lamp.obj /libpath:"%A75_WDK%\Lib\10.0.26100.0\km\x64" /libpath:"%A75_WDK%\Lib\wdf\kmdf\x64\1.33" ntoskrnl.lib hal.lib vhfkm.lib wdfdriverentry.lib wdfldr.lib BufferOverflowFastFailK.lib'
cmd /d /c $c
if($LASTEXITCODE){exit $LASTEXITCODE}
Copy-Item Action75Lamp.inf out/
$certPath=Join-Path (Get-Location).Path 'out\Action75LampTest.cer'
if(Test-Path -LiteralPath $certPath){
    $cert=[System.Security.Cryptography.X509Certificates.X509Certificate2]::new($certPath)
} else {
    $cert=New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Action75 LampArray Prototype Local Test' -KeyAlgorithm RSA -KeyLength 2048 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(14) -CertStoreLocation 'Cert:\CurrentUser\My'
    Export-Certificate -Cert $cert -FilePath $certPath | Out-Null
}
$sign=Join-Path $kit 'bin\10.0.26100.0\x64\signtool.exe'
& $sign sign /fd sha256 /sha1 $cert.Thumbprint out/Action75LampRgb.sys
if($LASTEXITCODE){exit $LASTEXITCODE}
& "$wdk\bin\10.0.26100.0\x86\Inf2Cat.exe" /driver:out /os:10_GE_X64 /uselocaltime
if($LASTEXITCODE){exit $LASTEXITCODE}
& $sign sign /fd sha256 /sha1 $cert.Thumbprint out/Action75LampRgb.cat
exit $LASTEXITCODE
} finally { Pop-Location }
