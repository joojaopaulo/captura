# Captura

Ferramenta de captura de tela para Windows 10/11, pensada para gastar o mínimo de memória e CPU.
Substitui programas como o Lightshot. Sem rede, sem conta, sem telemetria. Veja [SECURITY.md](SECURITY.md).

## Baixar

**[Baixar o Captura.exe](https://github.com/joojaopaulo/captura/releases/latest)** (Windows 10/11, um arquivo só, sem instalador obrigatório).
Como o programa não é assinado, o Windows pode mostrar um aviso na primeira vez.

## Como é

![Seleção de uma área com as ferramentas de desenho](docs/ferramentas.png)

![Página inteira aberta no editor](docs/pagina-inteira.png)

## Uso

| Ação | Como |
|---|---|
| Capturar uma área | **PrtScr** (ou clique no ícone da bandeja) |
| Salvar a tela inteira | **Shift+PrtScr** |
| Capturar a **página inteira** do navegador | **Ctrl+PrtScr** com a janela ativa (ou o menu do ícone da bandeja) |
| Página inteira em programa que não é navegador | **PrtScr**, selecione a parte que rola e aperte **I** |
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

### Página inteira

**Ctrl+PrtScr** rola a página sozinho, emenda tudo e abre a imagem no editor. Não usa o mouse nem clica: dá para deixar
a janela quieta e esperar (em teste, 6 a 20 s por página). **Esc** para no meio e mostra o que já foi capturado. No fim a
página volta para onde estava.

No editor valem as mesmas ferramentas da captura normal, e mais:

| Ação | Como |
|---|---|
| Rolar | roda do mouse, setas, PageUp/PageDown, Home/End (Shift+roda: para o lado) |
| Recortar | arraste sem ferramenta; junto à borda a imagem rola sozinha. **Ctrl+A** volta à página inteira |
| Espessura | **Ctrl+roda** |
| Fechar | **Esc** duas vezes (a primeira avisa; com recorte, antes desfaz o recorte) |

Nada é salvo nem copiado sozinho: use **Ctrl+S**, **Ctrl+Shift+S** ou **Ctrl+C**. Salvar ou copiar fecha o editor.

Com **PrtScr** e depois **I**: sem área selecionada, captura a página da janela sob o mouse; com área, usa o método
antigo, que gira a roda do mouse sobre ela (não mexa no mouse enquanto rola).

**Limites:**
- Menu lateral fixo se repete a cada trecho, e elemento preso no meio da página pode aparecer mais de uma vez. Cabeçalho
  e rodapé fixos saem uma vez só.
- Página muito animada, com anúncio que troca ou que ainda está carregando pode sair com emenda imperfeita: o editor avisa.
- Só a maior área que rola é capturada. Site que troca a rolagem por animação própria não funciona.
- Para em 30.000 linhas ou 256 MB. Não gera PDF.
- Programas abertos como administrador não aceitam o pedido de rolagem.

## Consumo (medido neste computador, dois monitores)

| | Memória (working set / privada) |
|---|---|
| Em repouso (só ícone na bandeja) | 0,1 MB / 1,1 MB, zero CPU, sem timers |
| Captura aberta | ~46 MB / ~25 MB (versão anterior: ~93 / ~68 MB) |
| Em repouso depois de usar a página inteira | 0,6 MB / 3 MB |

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
