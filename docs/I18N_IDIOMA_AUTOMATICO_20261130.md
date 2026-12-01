# Idioma automático e localização — 2026-11-30

Branch `feature/i18n-auto-language`, criada a partir de `feature/ui-review-native` @ `33fcaf9`, a base visual do
candidato da próxima atualização, em uma worktree isolada (`../MoonX360-i18n`). O checkout `projeto/` e suas
alterações staged (`README.md`, `experiments/xcloud-video/*`) ficaram como estavam. Esta entrega trata só de idioma,
teclado e textos. Decoder, apresentação de vídeo e layout dos menus não mudaram; a exceção são ajustes de medida
onde o texto traduzido não cabia: diálogo de confirmação e selos da Biblioteca.

## 1. Preferência salva e idioma efetivo

`src/ui_language.h` (sem dependências, testável no host):

| Valor de `language=` | Significado |
|---|---|
| `0`, `1`, `2` | Inglês, espanhol, PT-BR. Valores legados, incluindo a escolha explícita de inglês |
| `3`..`7` | Francês, italiano, alemão, polonês, russo |
| `100` | Automático (idioma do Xbox). Padrão em instalação nova e em arquivo sem a chave |
| outro | Inglês, como antes |

- O que fica salvo é só a preferência. O idioma detectado nunca é gravado; `config_save` guarda `language=100`.
- XDK: `plat_console_language()` chama `XGetLanguage()`. `main_xdk.cpp` verifica em tempo de compilação cada
  `XC_LANGUAGE_*` usado contra o `xconfig.h` instalado. Mapeamento: 1→EN, 3→DE, 4→FR, 5→ES, 6→IT, 9→PT-BR,
  11→PL, 12→RU. Japonês, coreano, chinês, sueco, turco, norueguês, holandês, valores desconhecidos e consulta
  indisponível resolvem para inglês. `XGetLocale()` não é usado: cada idioma tem um único catálogo, e o país do
  console não escolhe idioma.
- A resolução acontece em `main_xdk.cpp` antes do primeiro splash. Isso cobre a falha de rede e o Aurora Direct
  Launch, que passam pelo mesmo início. `app_main()` resolve de novo do mesmo jeito, depois do segundo
  `config_load`. Ambos registram `[LANG] preference=… effective=…`.
- Em Configurações → Interface → Idioma da interface, a ordem é Automático, English, Español, Português (Brasil),
  Français, Italiano, Deutsch, Polski, Русский. Os nomes aparecem na própria língua e nunca são traduzidos. A
  escolha vale na hora, e voltar para Automático consulta o console de novo.
- Notas de versão do atualizador: EN, ES e PT-BR usam as próprias; os demais idiomas usam as notas em inglês.
- libxenon (`src/main.c`): sem consulta de idioma, então Automático resolve para inglês.

## 2. Catálogos

- Fonte: `src/ui/i18n/<idioma>.txt` em UTF-8. Cada linha tem `id` e texto; o id é o SHA-1 da chave em inglês.
- `python -I tools/i18n_catalog.py` gera `src/ui/translations.h`: uma tabela ordenada com uma coluna por idioma.
  O Quick Menu entrou na mesma tabela e `quick_translations.h` foi removido.
- `ui_catalog_lookup()` devolve a coluna do idioma efetivo; se a entrada estiver ausente ou vazia, devolve a chave
  em inglês.
- `--check` (agora no `run_host_tests.py` como `i18n-catalog`) falha nestes casos: id ou chave duplicados, id órfão,
  placeholders `printf` diferentes do inglês em ordem ou tipo, glifo ausente em qualquer das duas fontes Inter, ou
  header desatualizado.
- 1.516 chaves vivas, traduzidas em todos os 8 idiomas. 298 chaves que nenhum código usava foram removidas.
  Cerca de 460 textos visíveis que nunca chegavam ao catálogo entraram: Aurora, Explorador, cache de capas,
  detalhes do PC, linhas de latência, erros do GameStream, painéis de teclado, rótulos curtos como "PCs" e Sim/Não.
- Pontos de desenho que pulavam a tradução passaram a traduzir: corpo da confirmação, diálogo "Switch App", aviso
  CRT da tela de abertura de jogo, títulos de estatísticas, atributos do Explorador, prompts do teclado do sistema no
  Aurora e cabeçalho do teclado do Desktop. Os erros do GameStream são traduzidos onde são formados, e o texto
  vindo do PC é mantido.
- ES/PT-BR: acentos restaurados em cerca de 290 entradas e bytes `?` corrompidos reparados. O espanhol ficou
  neutro: control, mouse, cuadros, video, presionar.
- Nomes de jogos, PCs, perfis e arquivos não passam pela tradução. Os logs de diagnóstico continuam em inglês.

## 3. Rótulos corrigidos por divergir da função real

| Antes (EN / PT-BR) | Agora (EN / PT-BR) | Motivo |
|---|---|---|
| Video resolution / Resolução do vídeo | Stream resolution / Resolução da transmissão | É o tamanho pedido ao PC |
| App resolution / Resolução do aplicativo | Interface resolution / Resolução da interface | É onde o MoonX360 desenha os menus e a imagem; a ajuda diz que o Xbox a escala para a saída física |
| Detected video output (ajuda) | idem, ajuda "somente leitura" | Só informa; o modo HDMI/VGA/componente fica no Dashboard |
| Language / Idioma | Interface language / Idioma da interface | Idioma dos menus; Automático usa o idioma do Xbox |
| Periodic picture refresh (ajuda "IDR opcional") | Pede ao PC um novo quadro completo no intervalo escolhido, separado da recuperação automática de erros | Descreve o pedido real (`request_picture_refresh`) e a distinção |
| Fast decode (ajuda) | "Só H.264", sem efeito em MPEG-2 | O vídeo desliga o flag em sessão MPEG-2 (`!session_mpeg2 && fast_decode`) |
| Decode workers (ajuda) | Threads de decodificação H.264 | Não se aplica ao MPEG-2; a observação "recompilar o FFmpeg" saiu da ajuda |
| App display / Video Refresh & Recovery (páginas) | Descrevem o que a página contém | Pedido periódico de quadro completo; resolução da interface vs. saída detectada |

"Otimização da CPU" não existe nesta base (`33fcaf9`). As opções próximas são "Distribuição da CPU" (Equilibrado
ou Legado, vale na próxima conexão) e "Threads de decodificação"; os textos de ambas foram revisados e nenhuma é
marcada como experimental no build.

## 4. Teclado

- Novo layout ЙЦУКЕН. Compacto: 12/11/10 teclas, fileiras escalonadas, com ъ e ё no fim de fileira. Completo: mesma
  geometria de 5 fileiras do QWERTY, com os dígitos shiftados do layout russo. As 33 letras aparecem nos dois casos,
  e o foco segue a largura real de cada fileira.
- O idioma efetivo define o layout inicial e o dicionário, de forma independente. Em russo, o teclado abre em
  ЙЦУКЕН; RT alterna ЙЦУКЕН → QWERTY → símbolos → acentos sem mexer no texto. FR/IT/DE/PL/RU digitam sem
  sugestões; o russo fica assim até existir um dicionário próprio. Campos de endereço, senha e nome de arquivo
  (FATX) abrem em QWERTY. IP, porta e resolução continuam numéricos.
- Desktop:
  - O texto sai por `LiSendUtf8TextEvent`. Setas, Backspace e atalhos continuam como teclas; Ctrl/Alt/Win na página
    russa usam a tecla latina da mesma posição (Ctrl+С vira Ctrl+C).
  - O fallback ASCII valida o texto inteiro antes de enviar e não manda nada se algum caractere não existir no
    teclado US.
  - Em Compor, se o envio falhar, o texto fica e Start tenta de novo.
  - `[KB] utf8_queued / utf8_rejected / ascii_queued / ascii_refused / pc_confirmed=unavailable`: o GameStream não
    confirma o recebimento de eventos de texto, então "aceito na fila" é tudo o que o console sabe.
- A busca da Biblioteca passou a ignorar maiúsculas e minúsculas também em cirílico, Latin-1 e polonês.

## 5. Validação

### Host (Windows, MSVC, APIs do Xbox simuladas)

- `run_host_tests.py` completo em `1c47a63`: 88 de 92. Os 4 que falham, `product-flow`, `latency`, `host-ui` e
  `launch-flow`, são fixtures desatualizadas que falham igual na base `33fcaf9`. Testes novos ou ampliados:
  - `config`: cada `XC_LANGUAGE_*` coberto, desconhecido, indisponível, INI legado, chave ausente, Automático
    salvo como Automático, segundo carregamento.
  - `settings-control`: Automático → inglês → Automático (consulta o console de novo) → russo; Automático com
    console em japonês resolve para inglês.
  - `ui-features`: todas as colunas, fallback para inglês e lookup compartilhado.
  - `smart-keyboard` (agora no runner): ЙЦУКЕН, foco, campos que abrem em latino, atalhos, "Привет, Xbox 360! Ёж"
    em Compor/Direto, fallback e repetição.
  - `ui-core`: rodapé nos 8 idiomas em 16:9, 4:3 e CRT.
  - `i18n-catalog`.
- `run_expansion_tests.py`: a busca com acentos passa. A asserção seguinte (`factory:14`) falha igual na base
  `33fcaf9`, porque o teste é anterior ao perfil MPEG-2; fica fora do escopo.
- Capturas no renderer real em software, 640×480 (4:3) e 1280×720 (16:9), nos 8 idiomas: abertura, falha de rede,
  Hub, Biblioteca, teclado, confirmação, linhas de Interface e as páginas reais de Configurações
  (`settings-preview`). O Quick Menu e o teclado do Desktop vêm do código real de `gfx_stream_menu.cpp`. Ficam em
  `evidencias/i18n-20261130/`, fora do Git. Para reproduzir: `python -I tools/i18n_capture_build.py <saída>` e
  `xdk/tests/make_quick_panel_preview.py`.
- Auditoria de glifos: 206 code points de todos os catálogos, nomes de idiomas e teclas cirílicas, presentes nas duas
  fontes Inter. A folha `glyphs-*.png` mostra Ł/ł, Œ/œ, ß, Ё/ё, „“, «» e №.

### Xbox 360 — pendente (instalar só em pasta descartável)

1. Instalação nova (sem `moonlight.ini`) com o Dashboard em cada idioma: o splash já aparece no idioma; o log mostra
   `[LANG] preference=100 console=0x0N effective=…`.
2. Console em japonês: interface em inglês.
3. INI antigo com `language=0`, `1` e `2`: continua em inglês, espanhol e PT-BR, sem trocar para Automático.
4. Trocar o idioma em Configurações, voltar para Automático e reabrir o app: mesmo idioma.
5. Falha de rede (cabo desconectado) e Aurora Direct Launch: telas no idioma do Xbox.
6. 480i/4:3 com área segura CRT e 720p: Configurações em alemão e russo; legenda do rodapé e B Voltar visíveis.
7. Teclado: digitar, mover o cursor, apagar, confirmar e cancelar em ЙЦУКЕН nas versões Compacta e Completa;
   RT para QWERTY sem perder texto.
8. Desktop num PC real com Sunshine, campo de texto aberto: "Привет, Xbox 360! Ёж" em Compor e em Direto, depois
   setas, Backspace, Ctrl+C. Se o host recusar UTF-8, confirmar que nada parcial é digitado e que Start tenta de
   novo. O recebimento só é confirmado olhando o PC.

## 6. Limitações conhecidas

- As abreviações técnicas do overlay de estatísticas, a página de benchmark do decoder e os relatórios de
  diagnóstico continuam em inglês.
- O executável do lançador (`launcher_xdk`) e o stub de atalho do Aurora não carregam o catálogo; suas
  mensagens de erro continuam em inglês.
- "%d controles/unidades" em polonês e russo usa a forma plural de 2 a 4 itens.
- Não há dicionário de sugestões para FR, IT, DE, PL e RU.

## 7. Build de teste

Release, perfil aggressive (`xdk/scripts/build_best_performance.py --out xdk/build-i18n-1c47a63`), commit `1c47a63`.
Pacote isolado em `dist-candidate-1c47a63/`, fora do Git, com `CANDIDATE_INFO.json` e `SHA256SUMS`. Não foi
instalado nem publicado.
