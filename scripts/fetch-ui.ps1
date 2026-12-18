$ErrorActionPreference = "Stop"

# Recupere la page exacte servie par le worker Cloudflare et la dechiffre dans assets/.
$root = Split-Path -Parent $PSScriptRoot
$assets = Join-Path $root "assets"
New-Item -ItemType Directory -Force $assets | Out-Null

$tmp = Join-Path $env:TEMP "divisi-p.b64"
Invoke-WebRequest -Uri "https://raw.githubusercontent.com/theparadoxofthedream-arch/divisi-apercu/main/p.b64" -OutFile $tmp

$key = "divisi-meridien-2026-cle-privee"
$bytes = [Convert]::FromBase64String((Get-Content $tmp -Raw).Trim())
for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = $bytes[$i] -bxor [byte][char]$key[$i % $key.Length] }

[IO.File]::WriteAllBytes((Join-Path $assets "divisi_ui.html"), $bytes)
Write-Host ("assets/divisi_ui.html : " + $bytes.Length + " octets")
