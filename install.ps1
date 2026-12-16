# Instala (ou atualiza) o Captura para o usuário atual, sem admin.
#   .\install.ps1                  instala e liga "iniciar com o Windows"
#   .\install.ps1 -NoAutostart     instala sem ligar a inicialização automática
# Se existir um SHA256SUMS ao lado, o Captura.exe é conferido antes de copiar.
param([switch]$NoAutostart)
$ErrorActionPreference = 'Stop'
$src = Join-Path $PSScriptRoot 'Captura.exe'
$dir = Join-Path $env:LOCALAPPDATA 'Programs\Captura'
$exe = Join-Path $dir 'Captura.exe'

if (-not (Test-Path -LiteralPath $src)) { throw "Captura.exe não encontrado em $PSScriptRoot" }
$sums = Join-Path $PSScriptRoot 'SHA256SUMS'
if (Test-Path -LiteralPath $sums) {
    $esperado = ((Get-Content -LiteralPath $sums | Where-Object { $_ -match '\*?Captura\.exe\s*$' } | Select-Object -First 1) -split '\s+')[0]
    $real = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash
    if (-not $esperado -or $esperado.ToLower() -ne $real.ToLower()) { throw "SHA256 do Captura.exe não confere com o SHA256SUMS. Instalação cancelada." }
    "SHA256 conferido: $real"
} else {
    "Aviso: sem SHA256SUMS ao lado; SHA256 do arquivo: $((Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash)"
}

# encerra só a instância instalada (pelo caminho do executável), nunca outro programa com o mesmo nome
# Primeiro pede para fechar (WM_CLOSE): assim o programa tira o próprio ícone da bandeja.
# Stop-Process -Force sozinho deixaria um ícone-fantasma até o mouse passar por cima.
Add-Type -Namespace Cap -Name Win -MemberDefinition @'
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@
$old = @(Get-Process Captura -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe })
if ($old.Count) {
    $h = [Cap.Win]::FindWindowW('CapturaMain', $null)
    if ($h -ne [IntPtr]::Zero) {
        $wpid = 0
        [void][Cap.Win]::GetWindowThreadProcessId($h, [ref]$wpid)
        if ($old.Id -contains [int]$wpid) { [void][Cap.Win]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    }
    $old | ForEach-Object { [void]$_.WaitForExit(3000) }
    # último recurso, se não fechou sozinho
    $old | Where-Object { -not $_.HasExited } | Stop-Process -Force
}
Start-Sleep -Milliseconds 300
New-Item -ItemType Directory -Force $dir | Out-Null
try { Copy-Item -LiteralPath $src -Destination $exe -Force } catch { throw "Não foi possível copiar para $exe (arquivo em uso?): $($_.Exception.Message)" }

if (-not $NoAutostart) {
    # inicia com o Windows (HKCU\...\Run, valor "Captura" = "<exe>" /tray)
    Start-Process -FilePath $exe -ArgumentList '/autostart' -Wait
}

# atalho no Menu Iniciar
$lnk = Join-Path ([Environment]::GetFolderPath('Programs')) 'Captura.lnk'
$sh = New-Object -ComObject WScript.Shell
$s = $sh.CreateShortcut($lnk)
$s.TargetPath = $exe
$s.WorkingDirectory = $dir
$s.Description = 'Captura de tela (PrtScr)'
$s.Save()

Start-Process -FilePath $exe -ArgumentList '/tray'
"Instalado em $exe" + $(if ($NoAutostart) { ' (sem iniciar com o Windows)' } else { ' (inicia com o Windows)' })
