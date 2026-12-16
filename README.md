# Captura

Ferramenta de captura de tela para Windows 10/11, pensada para gastar o mínimo de memória e CPU.
Substitui programas como o Lightshot. Sem rede, sem conta, sem telemetria. Veja [SECURITY.md](SECURITY.md).

## Uso

| Ação | Como |
|---|---|
| Capturar uma área | **PrtScr** (ou clique no ícone da bandeja) |
| Salvar a tela inteira | **Shift+PrtScr** |
| Copiar a seleção | **Enter**, **Ctrl+C** ou duplo clique |
| Salvar direto na pasta de capturas | **Ctrl+Shift+S** |
| Salvar como... | **Ctrl+S** |
| Desfazer anotação | **Ctrl+Z** |
| Selecionar o monitor inteiro | **Ctrl+A** |
| Cancelar / limpar a seleção | **Esc** / botão direito |
| Ferramentas | **P** caneta, **L** linha, **A** seta, **R** retângulo, **C** círculo, **M** marcador, **T** texto, **B** borrar |
| Espessura | roda do mouse |

**Ímã (snap):** a seleção gruda em bordas de janelas, botões e painéis, e se ajusta ao redor de texto e objetos
pequenos com uma folga mínima. Segure **Ctrl** para soltar o ímã; liga/desliga no menu da bandeja.

## Consumo (medido neste computador, dois monitores)

| | Memória (working set / privada) |
|---|---|
| Em repouso (só ícone na bandeja) | 0,1 MB / 1,1 MB, zero CPU, sem timers |
| Captura aberta | ~46 MB / ~25 MB (versão anterior: ~93 / ~68 MB) |

Depois de fechar a captura a memória é devolvida ao sistema.

## Instalar e remover

```powershell
.\install.ps1                # instala em %LOCALAPPDATA%\Programs\Captura (sem admin)
.\install.ps1 -NoAutostart   # sem iniciar com o Windows
.\uninstall.ps1              # remove (as capturas salvas ficam)
```

Ao atualizar, o instalador pede ao Captura em execução que feche sozinho (assim o ícone sai da bandeja) e só força o encerramento se ele não fechar em 3 s.

## Licença

[MIT](LICENSE).

## Compilar

Veja a seção "Compilar" em [SECURITY.md](SECURITY.md). Arquivo único: `captura.c`.
