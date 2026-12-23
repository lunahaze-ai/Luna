<#
.SYNOPSIS
  Signs a release so that installed copies of Luna accept it as an update.
.EXAMPLE
  scripts\sign.ps1 dist\Luna-1.9.0.exe     # writes dist\Luna-1.9.0.exe.sig; publish both files
  scripts\sign.ps1 -NewKey                 # once: makes the key and src\update\PublicKey.h
.NOTES
  The private key never belongs in the repository. It is encrypted for the current
  Windows user. If it is lost, installed copies can only be updated by hand.
#>
param([string]$File, [switch]$NewKey, [string]$Key = "$env:USERPROFILE\.luna\release-key", [string]$Header = "$PSScriptRoot\..\src\update\PublicKey.h")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Core, System.Security
$format = [Security.Cryptography.CngKeyBlobFormat]
if ($NewKey) {
    if (Test-Path -LiteralPath $Key) { throw "There is a key already: $Key" }
    $p = New-Object Security.Cryptography.CngKeyCreationParameters
    $p.ExportPolicy = 'AllowPlaintextExport'
    $new = [Security.Cryptography.CngKey]::Create([Security.Cryptography.CngAlgorithm]::ECDsaP256, [NullString]::Value, $p)  # not kept by Windows
    $secret = [Security.Cryptography.ProtectedData]::Protect($new.Export($format::Pkcs8PrivateBlob), $null, 'CurrentUser')
    New-Item -ItemType Directory -Force (Split-Path $Key) | Out-Null
    [IO.File]::WriteAllBytes($Key, $secret)
    $point = $new.Export($format::EccPublicBlob)[8..71] | ForEach-Object { '0x{0:X2}' -f $_ }
    $rows = for ($i = 0; $i -lt 64; $i += 16) { '    ' + ($point[$i..($i + 15)] -join ', ') + ',' }
    $text = [IO.File]::ReadAllText($Header) -replace '(?s)kPublicKey\[64\] = \{.*?\};', ("kPublicKey[64] = {`n" + ($rows -join "`n") + "`n};")
    [IO.File]::WriteAllText($Header, $text)
    "Key: $Key"
}
if ($File) {
    $path = (Resolve-Path -LiteralPath $File).Path
    $secret = [Security.Cryptography.ProtectedData]::Unprotect([IO.File]::ReadAllBytes($Key), $null, 'CurrentUser')
    $signer = New-Object Security.Cryptography.ECDsaCng ([Security.Cryptography.CngKey]::Import($secret, $format::Pkcs8PrivateBlob))
    $hash = [Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes($path))
    $signature = $signer.SignHash($hash)
    # The key must be the one built into Luna.
    $known = [regex]::Matches([IO.File]::ReadAllText($Header), '0x([0-9A-F]{2})') | ForEach-Object { [Convert]::ToByte($_.Groups[1].Value, 16) }
    $blob = [byte[]](@(0x45, 0x43, 0x53, 0x31, 32, 0, 0, 0) + $known)
    $check = New-Object Security.Cryptography.ECDsaCng ([Security.Cryptography.CngKey]::Import($blob, $format::EccPublicBlob))
    if (!$check.VerifyHash($hash, $signature)) { throw 'This key does not match src\update\PublicKey.h' }
    [IO.File]::WriteAllBytes("$path.sig", $signature)
    Get-Item "$path.sig" | Select-Object Name, Length
}
