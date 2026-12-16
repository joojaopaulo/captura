# Compila o Captura.exe (precisa do gcc/windres do MinGW-w64 no PATH).
#   .\build.ps1          -> Captura.exe de producao (sem modos de teste) + SHA256SUMS
#   .\build.ps1 -Tests   -> Captura-test.exe, com /test e /snaptest (nao distribuir)
param([switch]$Tests)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

# o gcc instalado numa pasta com espaço ("Joao Paulo") quebra o linker: usa o caminho curto 8.3
$fso = New-Object -ComObject Scripting.FileSystemObject
$bin = $fso.GetFolder((Split-Path (Get-Command gcc).Source)).ShortPath
function gcc { & "$bin\gcc.exe" @args; if ($LASTEXITCODE) { throw "gcc falhou" } }
function windres { & "$bin\windres.exe" @args; if ($LASTEXITCODE) { throw "windres falhou" } }

if (-not (Test-Path captura.ico)) {
    gcc -O2 -nostdlib -e start -fno-tree-loop-distribute-patterns -o mkicon.exe mkicon.c -lkernel32
    .\mkicon.exe
    Remove-Item mkicon.exe
}
windres captura.rc -O coff -o captura_res.o

$flags = @(
    '-Os', '-s', '-municode', '-mwindows', '-nostdlib', '-e', 'start',
    '-ffunction-sections', '-fdata-sections', '-fno-asynchronous-unwind-tables',
    '-fno-ident', '-fstack-protector-strong', '-fno-tree-loop-distribute-patterns',
    '-fno-math-errno', '-Wall', '-Wno-cast-function-type',
    # endurecimento do binario: ASLR (com .reloc), DEP, endereco alto de 64 bits
    '-Wl,--gc-sections,--no-insert-timestamp,--nxcompat,--dynamicbase,--high-entropy-va'
)
$out = 'Captura.exe'
if ($Tests) { $flags += '-DCAPTURA_TESTS'; $out = 'Captura-test.exe' }
gcc @flags -o $out captura.c captura_res.o -lkernel32 -luser32 -lgdi32 -lgcc
Remove-Item captura_res.o
Get-Item $out | Select-Object Name, Length

if (-not $Tests) {
    # hash do binario para publicar junto (quem baixa confere com: Get-FileHash Captura.exe)
    $h = (Get-FileHash $out -Algorithm SHA256).Hash.ToLower()
    "$h *$out" | Set-Content -Encoding ascii SHA256SUMS
    "SHA256 $h"
}
