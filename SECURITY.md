# Segurança e privacidade — Captura

Captura é uma ferramenta de captura de tela para Windows 10/11, em C puro, sem runtime C, sem rede.

## Privacidade

- **Não usa a rede.** Não há soquete, HTTP, telemetria, atualização automática nem log em disco.
- A imagem da tela fica **só na memória** enquanto a captura está aberta e é devolvida ao sistema ao fechar.
  Só vai para o disco quando você salva (Ctrl+S, Ctrl+Shift+S, Shift+PrtScr) e só vai para a área de
  transferência quando você copia (Enter, Ctrl+C). A página inteira abre no editor e segue a mesma regra.
- **Página inteira (Ctrl+PrtScr):** usa a UI Automation do Windows só para achar a área que rola na janela escolhida,
  ler a posição e pedir "vá para a linha X"; não lê texto, campos nem endereço da página. A imagem vem de `PrintWindow`,
  que fotografa apenas essa janela. O navegador liga o suporte a acessibilidade quando é consultado e pode mantê-lo
  ligado depois.
- **Entrada simulada:** só o método de reserva (tecla I com área selecionada) usa (`SendInput`): move o mouse e gira a
  roda, nunca clica nem digita. Antes de cada giro confere se a janela sob o ponto ainda é a escolhida.
  O Esc fica reservado só enquanto rola.
- **Atenção:** o histórico da área de transferência do Windows (Win+V) e a sincronização com a nuvem, se você os
  ativou, guardam o que foi copiado. Isso é do Windows, não do Captura.
- Se qualquer programa travar, o Windows pode gerar um relatório de erro (WER) com a memória daquele processo.
- Configurações ficam em `HKCU\Software\Captura` (cor, espessura, ímã, pasta de capturas) e a inicialização
  automática em `HKCU\...\Run`. Nada mais é gravado fora da pasta de capturas.

## Modelo de ameaça

**Dentro do escopo:** arquivos e entradas que o programa lê (valores do registro, caminho escolhido no diálogo),
caminho de carregamento de DLLs, estouro de memória, instalação e atualização.

**Fora do escopo:** um processo do mesmo usuário e no mesmo nível de integridade já consegue injetar código no
Captura, ler a memória dele e capturar a tela sozinho; isso não é escalada de privilégio. Quem tem esse acesso
também pode ler tudo que o usuário vê. Proteja a conta do usuário, não o Captura.

## O que foi endurecido (e como foi verificado)

| Proteção | Verificação feita |
|---|---|
| Carregamento de DLL só da System32 (`SetDefaultDllDirectories`, `LoadLibraryEx` com `SEARCH_SYSTEM32`, política `PreferSystem32Images`) | Uma `dwmapi.dll` falsa ao lado do .exe: a versão sem a proteção a carregou, a atual não |
| Canário de pilha (`-fstack-protector-strong`, `__stack_chk_fail` por `__fastfail`) | Estouro proposital de buffer local: termina com `0xC0000409` (sem a proteção: `0xC0000005`) |
| ASLR com realocação, DEP, endereçamento alto de 64 bits (`--dynamicbase --nxcompat --high-entropy-va`) | Flags do linker no `build.ps1` |
| Pasta de capturas validada: caminho absoluto de disco local, sem `..`, tamanho limitado; valor adulterado do registro cai para o padrão | Valores de 280 caracteres, UNC, relativo e com `..` no registro: o programa não cai e salva na pasta padrão (a versão anterior travava com violação de memória) |
| Nenhum `wsprintfW` com `%s`; tudo que junta texto usa `wcat` com limite | Revisão do código por auditor independente |
| Nome do arquivo reservado de forma atômica (`CREATE_NEW`, sem seguir link); não sobrescreve | Código |
| "Abrir pasta" usa o `explorer.exe` do Windows por caminho absoluto e só abre pasta comum (não link, não arquivo) | Código |
| Vetores de memória das anotações com teto (formas, pontos, texto) e falha tratada | Código |
| Texto digitado nas anotações é zerado antes de liberar | Código |
| Segunda instância só fala com a primeira se a janela pertencer ao mesmo executável; Shift+PrtScr limitado a 1 por segundo | Código |
| Página inteira: altura e memória com teto, liberada ao fechar o editor; outras capturas bloqueadas enquanto rola; navegador travado não trava o Captura (tempo limite de 3 s por pedido) | Teto e emenda conferidos em simulação (`/pagesim`); navegador fechado no meio: o programa continua. Tempo limite: código |
| Modos de teste (`/test`, `/uitest`, `/snaptest`, `/pagesim`, `/seeksim`, `/pageedit`, `/pagereal`, `/canary` e outros) só existem no build de testes, não no executável distribuído | `build.ps1` x `build.ps1 -Tests` |
| Instalador confere o SHA256 do `Captura.exe` contra o `SHA256SUMS`; só encerra o processo instalado (por caminho), primeiro com WM_CLOSE e à força só se não fechar em 3 s | Script |

**Não existe CFG** (Control Flow Guard): o GCC/binutils usados não oferecem essa opção. Para ter CFG seria
preciso compilar com LLVM (`-mguard=cf`).

## Verificar o binário baixado

```powershell
Get-FileHash .\Captura.exe -Algorithm SHA256   # compare com o conteúdo do SHA256SUMS
.\install.ps1                                  # confere o SHA256SUMS sozinho antes de instalar
```

Se o Windows bloquear o script: `powershell -ExecutionPolicy Bypass -File .\install.ps1`
(vale só para aquele processo; não mude a política da máquina) ou `Unblock-File .\install.ps1`.
O executável não é assinado (Authenticode); o SmartScreen pode avisar na primeira execução.

## Compilar

```powershell
.\build.ps1          # Captura.exe de produção + SHA256SUMS
.\build.ps1 -Tests   # Captura-test.exe (modos de teste; usa outra chave de registro; não distribuir)
```

Requer MinGW-w64 (GCC) no PATH. Para o build reproduzível, anote a versão do compilador usada na publicação.

## Reportar uma vulnerabilidade

Abra um aviso privado de segurança no repositório (GitHub: *Security → Report a vulnerability*).
Não publique detalhes antes de uma correção estar disponível.
