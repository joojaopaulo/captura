# Remove o Captura (exe, inicialização automática, atalho e configurações). As capturas salvas não são apagadas.
$dir = Join-Path $env:LOCALAPPDATA 'Programs\Captura'
$exe = Join-Path $dir 'Captura.exe'
# encerra só a instância instalada, pelo caminho do executável
Get-Process Captura -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } | Stop-Process -Force
Start-Sleep -Milliseconds 300
Remove-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name Captura -ErrorAction SilentlyContinue
Remove-Item 'HKCU:\Software\Captura' -Recurse -ErrorAction SilentlyContinue
Remove-Item (Join-Path ([Environment]::GetFolderPath('Programs')) 'Captura.lnk') -ErrorAction SilentlyContinue
# só apaga a pasta se for exatamente a pasta de instalação esperada, dentro do perfil do usuário
$esperada = [IO.Path]::GetFullPath((Join-Path $env:LOCALAPPDATA 'Programs\Captura'))
if ([IO.Path]::GetFullPath($dir) -eq $esperada -and $esperada.StartsWith($env:LOCALAPPDATA, [StringComparison]::OrdinalIgnoreCase) -and (Test-Path -LiteralPath $dir)) {
    Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
}
"Captura removido."
