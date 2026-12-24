# Installs the ZeroNod helper on Windows, for your user only.
#   irm https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/main/zeronod/install.ps1 | iex
# $env:ZERONOD_REF = '<commit>' before it installs the helper of that commit.
& {
  $ErrorActionPreference = 'Stop'
  $ProgressPreference = 'SilentlyContinue'
  $ref = if ($env:ZERONOD_REF) { $env:ZERONOD_REF } else { 'main' }
  $base = "https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/$ref/dist"
  $file = 'zeronod-pc-windows-amd64.exe'
  $dir = Join-Path $env:LOCALAPPDATA 'Programs\zeronod'
  $exe = Join-Path $dir 'zeronod-pc.exe'
  New-Item -ItemType Directory -Force $dir | Out-Null
  $new = "$exe.new"
  Invoke-WebRequest -UseBasicParsing "$base/$file" -OutFile $new
  $sums = (Invoke-WebRequest -UseBasicParsing "$base/SHA256SUMS").Content
  if ($sums -is [byte[]]) { $sums = [Text.Encoding]::ASCII.GetString($sums) }
  $line = $sums -split "`n" | Where-Object { $_ -match [regex]::Escape($file) } | Select-Object -First 1
  if (-not $line -or ($line -split '\s+')[0] -ne (Get-FileHash $new -Algorithm SHA256).Hash) {
    Remove-Item $new
    throw 'The download is damaged. Try again.'
  }
  $was = $false
  if (Test-Path $exe) {
    # Windows PowerShell stops at anything a program writes to stderr while the preference is Stop.
    $ErrorActionPreference = 'Continue'
    & $exe stop *> $null
    $was = $LASTEXITCODE -eq 0
    $ErrorActionPreference = 'Stop'
  }
  Move-Item -Force $new $exe
  $path = [Environment]::GetEnvironmentVariable('Path', 'User')
  if (($path -split ';') -notcontains $dir) {
    [Environment]::SetEnvironmentVariable('Path', (($path, $dir | Where-Object { $_ }) -join ';'), 'User')
  }
  if (($env:Path -split ';') -notcontains $dir) { $env:Path += ";$dir" }
  if ($was) { & $exe start; Write-Host "Updated to $(& $exe version)."; return }
  Write-Host 'Installed. Now open ZeroNod on the Zero, press P, and type here:'
  Write-Host '  zeronod-pc pair <address> <code>'
}
