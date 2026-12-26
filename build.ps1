# Compila Vita Twitch y deja "Vita Twitch <version>.vpk" en esta carpeta.
# vita.cmake no admite rutas con espacios al empaquetar, asi que se compila a
# traves de un enlace sin espacios (uno por carpeta, para que nunca apunte a otra).
$ErrorActionPreference = "Stop"
if (-not $env:VITASDK) { $env:VITASDK = "C:/vitasdk" }
$env:PATH = "$($env:VITASDK -replace '/', '\')\bin;" + [Environment]::GetEnvironmentVariable("PATH", "Machine") + ";" + [Environment]::GetEnvironmentVariable("PATH", "User")

$src = $PSScriptRoot
$root = $src
if ($src -match ' ') {
    $md5 = [Security.Cryptography.MD5]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($src.ToLower()))
    $root = "C:\Users\Public\vt-" + ([BitConverter]::ToString($md5, 0, 4) -replace '-', '')
    if (-not (Test-Path $root)) { New-Item -ItemType Junction -Path $root -Target $src | Out-Null }
}

cmake -S $root -B "$root\build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS=-Wno-format-truncation"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build "$root\build"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$v = [regex]::Match((Get-Content "$src\CMakeLists.txt" -Raw), 'VITA_VERSION\s+"0*([0-9.]+)"').Groups[1].Value
$out = "$src\Vita Twitch $v.vpk"
Copy-Item "$root\build\VitaTwitch.vpk" $out -Force
Write-Host "OK -> $out"
