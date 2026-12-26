# SantaRecorder 1.0.0-beta

Gravador de tela para Windows 10 (1903+) e 11. C++17, Qt 6, FFmpeg e WASAPI.

**Estado:** a lógica central e os comandos do FFmpeg foram testados em Linux com fontes de teste.
A parte Windows (interface, captura, áudio, atalhos, bandeja) ainda **não foi compilada nem executada**.

## Gerar o programa

**Sem instalar nada (GitHub Actions)**
1. Crie um repositório no GitHub e envie o conteúdo desta pasta (incluindo a pasta oculta `.github`).
2. Aba *Actions* > *Compilar para Windows* > *Run workflow*.
3. Baixe o artefato `SantaRecorder-windows`, extraia e abra `SantaRecorder.exe`.

**No seu PC:** Visual Studio 2022 (C++), CMake e Qt 6.5+:
`build.bat C:\Qt\6.7.3\msvc2019_64`, depois copie `ffmpeg.exe` e `ffprobe.exe` (8.1+, com `gfxcapture`) para `dist`.

Se a compilação falhar, envie o texto do erro.

## Arquitetura
| Módulo | Arquivo |
|---|---|
| Configurações (escrita atômica + backup) e perfis | `src/core/Settings`, `Profiles` |
| Comandos de codificação, replay, nomes, atalhos | `src/core/Media` |
| Gravação, replay, exportação | `src/app/Recorder` |
| Áudio e mixer (WASAPI) | `src/app/Audio` |
| Monitores, janelas, monitoramento | `src/app/WinUtil` |
| Interface | `src/app/MainWindow`, `Pages`, `main` |

Captura: Windows Graphics Capture pelo filtro `gfxcapture` do FFmpeg ("todos os monitores" usa GDI).
Áudio: WASAPI > pipes nomeados > FFmpeg. A gravação é feita em MKV e convertida ao parar, sem recodificar.
Pausar encerra uma parte; continuar abre outra, e elas são unidas no final.

## Não implementado ou diferente do pedido
- Áudio de um único aplicativo.
- Idiomas além de português; verificação de atualizações.
- Efeitos de clique no cursor.
- Atalhos: até 3 modificadores + 1 tecla (não aceita quatro teclas comuns, como A+B+C+D).
- Replay Buffer fica em disco: há limite de disco, não um ajuste de memória.
- Screenshots não incluem o cursor.
- Live Streaming: W.I.P.

## Roteiro de teste no Windows
1. Assistente inicial, troca de perfil, fechar e reabrir (tudo mantido).
2. Gravar 30 s com microfone e áudio do PC; conferir imagem, som e **sincronia** (ajuste em Áudio).
3. Pausar, continuar, parar. Testar MP4 e MKV.
4. Gravar só uma janela e abrir outros programas por cima; depois fechar a janela gravada.
5. Ligar o Replay Buffer e salvar um clipe.
6. Atalhos com o app na bandeja.
7. Trocar pastas, renomear e excluir na biblioteca.
