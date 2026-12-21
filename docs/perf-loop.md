# Diário de desempenho

## 2026-12-16 02:23 UTC (execução 1)

Mudou:
- loop.refresh roda uma vez por lote de callbacks, não após cada função (menos varreduras de Texts por rajada de eventos). Não entrou no commit 2d9c574: callback.go ficou de fora; aplicado na correção de 02:49 UTC.
- Benchmark BenchmarkRefreshUnchanged (refresh_test.go): 1000 Texts sem mudança = 3640 ns/op, 0 alocações.
- Corrigido erro de compilação no cross-compile do Windows (macro ID2D1PathGeometry_FillContainsPoint do mingw) chamando a vtable direto. Não executado no Windows.

Verificação: go vet, build, test no Linux e cross-compile Windows passando.

Relatório do Testador (xvfb): janela vazia RSS ~78 MB; binário ~4,8 MB; CPU ociosa ~0-1%; 5000 Texts = 89 MB, 100 mil = 316 MB (~2,3 KB/item). Não há scroll/overflow nem flex (Display "flex" dá panic). Bind lido sem trava (goroutines escrevendo = race). README sem Pages/Async/Styles. Não foi possível verificar o Bind visualmente (sem captura de tela).

Relatório do Analista: o ticker de 60 Hz do OnFrame roda sempre; refresh varre todos os Texts; Bind com tipo desconhecido usa reflect+fmt.Sprint; engine_set_text faz malloc+g_idle_add por texto; Navigate remonta a árvore inteira; Vulkan lê de volta a GPU para Cairo todo quadro e sem render sob demanda; queue_draw global sem dirty rect; nomes inconsistentes (PaddingDown/BorderRadiusUpLeft); Styles.merge não permite zerar campos.

Ficou sem corrigir: tudo acima exceto o refresh em lote.

Próximos passos:
1. OnFrame via frame clock do GTK em vez de ticker; pausar sem foco/minimizada.
2. Dirty flag em Texts; batch de engine_set_text por lote.
3. Vulkan sob demanda (só quando a cena muda).
4. Dirty rect e cache de PangoLayout; Navigate com reaproveitamento.
5. Reduzir RSS base (~78 MB) e custo por elemento; perfil de heap.
6. go-only: PoC de trampolim assembly vs cgo (ns/chamada) em internal/.
7. README: Pages, Async, Styles, thread-safety do Bind; usar Do().

## 2026-12-16 02:49 UTC (correção feita no Windows)

Mudou:
- loop.refresh agora roda uma vez depois de cada lote de callbacks, e não roda quando o lote vem vazio (callback.go).
- Teste TestRefreshAfterBatch (refresh_test.go): depois de um lote que muda um valor ligado com Bind, o texto mostra o valor final.

Verificação no Windows: go vet, build, test e o teste novo com -race (20 vezes) passando.

Lição: confira com git show --stat que todo arquivo citado no diário entrou no commit antes do push.

## 2026-12-18 01:33 UTC (bugs que travavam o uso, feito no Windows)

Mudou:
- Async declarado dentro de uma Page agora pertence à página: liga ao entrar, para ao sair e começa de novo a cada visita, com o estado da visita atual. asyncTasks não cresce mais a cada montagem. engine_set_root passou a receber as tarefas da página (App.page_tasks para a primeira); o daemon troca o agendador da página na thread da UI (Windows e Linux). Uma execução já enfileirada da página antiga é descartada (a.mounted != m).
- Navigate e Container.Navigate devolvem erro na hora para página não registrada, sem enfileirar nada (antes: panic na goroutine do loop).
- Panic com mensagem clara na criação: Page(nil), Async(nil), Every(<=0), SetSize <= 0/NaN/Inf, SetMin/Max* e SetSize de Vulkan/WebView negativos ou não finitos, SetFPS negativo, Styles inválido (cor, display, cursor, Hover e medidas negativas/NaN; só margens podem ser negativas) em Div/Text/Button/Input/Vulkan/WebView/SetStyle. toC também rejeita medidas inválidas, então mudar Style depois da criação falha no Start/Navigate com o nome do campo.
- audio.SetVolume devolve erro e Sound.SetVolume dá panic para valor negativo, NaN ou Inf (antes: negativo virava 0 calado).
- Camera: a cópia enviada ao engine é feita na mesma trava da mudança (uma trava por operação em vez de duas); a chamada cgo já rodava sem a trava.

Verificação no Windows: gofmt, go vet, go build, go test ./... passando; testes novos (async_test.go, TestInvalidVolume) com -race 5 vezes passando. Programa de teste com janela real (3 execuções): tarefas da página param ao navegar, voltam ao retornar, Wait() também para, e nada roda depois de fechar. Linux: só gcc -fsyntax-only do linux_daemon.c no WSL (sem Go no WSL); não rodou em runtime.

Mudança de API: Navigate agora retorna error; quem passava volume negativo para "silêncio" precisa passar 0.
## 2026-12-16 03:22 UTC (execução 2)

Mudou:
- Bind agora cobre int8, int16, uint8, uint16 e time.Duration sem reflect (antes: fmt.Sprint + alocação por Text por varredura). BenchmarkRefreshUnchangedSmallInts, 1000 Texts uint8: 57411 ns/op e 1000 allocs/op, depois 3664 ns/op e 0 allocs/op.
- PoC go-only (internal/gocall): cgo 53,5 ns/chamada vs trampolim assembly 1,5 ns/chamada. Detalhes em docs/go-only.md.

Verificação: go vet, build, test e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Analista (resumo): o OnFrame posta no loop a cada tick, então refresh varre todos os Texts a ~60 Hz sempre que há OnFrame (o lote só ajuda sem OnFrame); guiKey aloca string por tecla e guiMouse faz uma chamada cgo por evento; mount faz um C.CString por campo e engine_set_root copia de novo; engine_set_text faz malloc+g_idle_add por texto; PangoLayout recriado a cada set_text; engine_set_root bloqueia o loop; Mouse() liga pointerLock como efeito colateral; mistura panic/erro e português/inglês. Faltam: scroll/overflow, flex, API de fonte, atualização incremental de Style, eventos por elemento, clipboard público, diálogos, DnD, imagem, widgets, acessibilidade, multijanela, tray. Corrigido: só o Bind reflect (acima). O resto ficou.

Relatório do Testador (xvfb, 6 projetos): build frio 64 s, com cache 0,8 s; binário 4,75 MB (5,47 MB com Vulkan); RSS ocioso 76-77 MB (81,5 MB com áudio); CPU ociosa 0%, exceto OnFrame a 30 fps = 2,6%. Form, Pages, frameless Drag, mouse e teclado funcionam. Bugs: Navigate para página inexistente dá panic no loop e derruba o app; Style inválido dá panic no Start; audio.Load sem placa de som devolve nil e SetVolume não valida; elementos inline por padrão e Input/Button sem borda tornam o exemplo do README confuso; sem SetPosition. README sem Pages/Async/Do/Use/Hover/SetFPS. Nada disso foi corrigido nesta execução.

Próximos passos:
0. Navigate para página inexistente: erro em vez de panic; README sobre Pages/Async/Do.
1. Dirty flag por Bind para o refresh não varrer a 60 Hz com OnFrame; guiKey sem alocação (Key com ponteiro resolvido).
2. OnFrame via frame clock do GTK em vez de ticker; pausar sem foco.
3. Batch de engine_set_text e arena única no mount; coalescer mouse/gamepad em C.
4. Vulkan sob demanda; dirty rect; cache de PangoLayout.
5. Scroll/overflow e flex (maior buraco funcional).
6. go-only: trampolim real em .syso, fila plana de eventos.

## 2026-12-16 04:22 UTC (execução 3)

Mudou:
- Mouse: uma chamada cgo por movimento (engine_mouse_motion → guiMotion, um lock) em vez de duas (MOVE + POSITION), no Linux e no Windows. Antes ~2 travessias e 2 locks por evento; agora 1 e 1. Não medido em ns (depende de evento real); Windows não executado.
- Navigate para página inexistente agora é ignorado em vez de panic no loop.

Verificação: go vet, build, test e cross-compile Windows (mingw) passando.

Relatório do Testador (xvfb, 7 projetos): build frio ~53 s, com cache 0,6 s; binário 4,7-4,8 MB (5,5 MB com Vulkan); RSS ocioso 79 MB, ~2 KB por Text; 2000 ciclos Navigate/Back sem vazamento (79 MB). Um Bind mudando por quadro com N Texts irmãos custa CPU proporcional a N a 60 Hz (10 = 4%, 1000 = 12%, 5000 = 27%, 20000 = 79%): falta dirty rect/relayout parcial. Async roda na goroutine do loop da UI e congela tudo se bloquear (sem doc). Texts inline colam sem espaço e sem scroll. Display "none" dá panic; números sem validação; SetFPS tem teto ~66 não documentado; sem sinal de Vulkan indisponível. Não verificados: Hover, composição, cena Vulkan, cliques (sem xdotool).

Relatório do Analista (novo): KeyHandler faz string+map por tecla/clique (usar enum numérico); Key.Hold aloca map e usa mutex global; app.Key valida com slices.Contains por chamada; callbacks sob mutex global; engine_set_text/web/instance/camera fazem malloc+lock+g_idle_add por chamada (fazer engine_set_texts em lote); mount faz closure de release por campo (usar arena); parseColor a cada mount; ticker do OnFrame aloca closure por tick. API: Input.SetValue e SetText de Button/Text não atualizam após o Start; Maximize é toggle; erro vs panic inconsistente; unidades float32/float64 misturadas; faltam eventos de janela, Show/Hide, SetStyle vivo, Screenshot e Stats. Corrigido: só o mouse e o Navigate acima.

Próximos passos:
1. Value[T]/Signal com Set() que marca dirty; refresh só dos dirty; relayout parcial do Text alterado (maior custo medido).
2. engine_set_texts em lote (arena, um g_idle_add); mesmo para web/instance/camera.
3. Teclas por enum numérico (sem string/map/alloc), constantes gui.KeyW; Key sem mutex global.
4. Async em goroutine própria (ou documentar); README: Async, Do, Pages, Hover, SetFPS, Display.
5. OnFrame via frame clock do GTK; Vulkan sob demanda; cache de PangoLayout.
6. Setters vivos (SetStyle, Input.SetValue, Button.SetText); Display "none"; scroll/overflow.
7. go-only: trampolim real em .syso, fila plana de eventos.

## 2026-12-16 05:22 UTC (execução 4)

Mudou:
- refresh agrupa todos os textos alterados num buffer reutilizável e faz uma chamada cgo (engine_set_texts) com um malloc e um g_idle_add por lote, em vez de um por texto. BenchmarkRefreshChanged, 1000 Texts mudando: 120 µs/op, depois 40 µs/op (alocações Go iguais, ~990, vindas do strconv). Windows: laço sobre engine_set_text, não executado. Stubs darwin/iphone/android adicionados.
- Gamepad: applyPadLocked só chama setKeyLocked nos botões que mudaram (XOR com pads.applied), sem 16 lookups e lock de keys por evento.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando.

Relatório do Testador (xvfb, list/transp/pad/async/edge): build com cache 0,75 s; binário 4,8 MB; RSS ocioso 77 MB (87,6 MB com 5000 Texts); CPU ociosa 0-0,75%, mas 5000 Texts + OnFrame 60 Hz = 31% (refresh varre tudo). Sem pânico nem vazamento. Atritos: Bind de float64 sem formato ('g' -1 mostra 1.0166666666666666); sem Size/OnResize/SetSize vivo; sem API para saber se a transparência está ativa; Every(0), Bind(&struct), Do/Close antes do Start são no-op silenciosos; sem como injetar gamepad em testes; README sem Async/Do/Pages/Hover/SetFPS/Gamepad. Não verificado: transparência visual, resize por arrasto, gamepad real.

Relatório do Analista: gamepad Linux manda callback a cada SYN_REPORT sem filtrar duplicatas (engine/linux/gamepad.c gamepad_send); Key.Pressed/Click/Hold alocam estado ao consultar (keyLocked); audio.SetVolume não limita em cima nem NaN; audio_load decodifica síncrono sob startMu; engine_web/audio fazem malloc+g_idle_add por comando; View.Send faz json.Marshal; vkWaitForFences sem timeout; PangoLayout novo por medição; faltam Eval com retorno, OnLoad/OnTitle, OnEnd de áudio, rumble. Corrigido: só o diff de botões do gamepad (Go).

Próximos passos:
1. Dirty flag por Bind (Value[T]/Signal) para o refresh não varrer 5000 Texts a 60 Hz; relayout parcial do Text alterado.
2. gamepad_send com memcmp do último estado; keyLocked sem alocar em leitura; SetVolume com clamp/NaN.
3. Teclas por enum numérico; batch para engine_web/audio/instance.
4. OnFrame via frame clock do GTK; Vulkan sob demanda; cache de PangoLayout.
5. Scroll/overflow e flex; Bind com formato; Size/OnResize.
6. go-only: trampolim real em .syso, fila plana de eventos (o buffer de engine_set_texts já é um passo nessa direção).
7. README: Async (roda no loop da UI), Do, Pages, Hover, SetFPS, Gamepad.

## 2026-12-16 06:50 UTC (execução 5)

Mudou:
- Gamepad Linux: gamepad_send ignora estados idênticos ao último enviado (engine/linux/gamepad.c), então SYN_REPORT sem mudança não atravessa mais para Go; desconexão zera o último estado. Não medido em ns (depende de dispositivo real).
- audio.SetVolume e Sound.SetVolume: NaN vira 0 e o teto é 1000%.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, cliques reais): build frio 67 s, com cache ~1 s; binário 4,7-4,8 MB; RSS ocioso 78,7 MB (82 MB com áudio); CPU ociosa 0-0,2%; 20 mil Texts = 125 MB (~2,3 KB/item) e 4% de CPU só com OnFrame. Hover, OnClick e Input.OnChange funcionam. Bugs confirmados: Input.SetValue e Button.SetText após o Start não atualizam a tela (Value() muda, tela não); Display "none" dá panic no Start; sem scroll/overflow (20 mil Texts vazam do Div); Bind float64 sem formato; sem API para saber se Vulkan está disponível; ruído de ALSA/JACK no stderr sem placa de som. README ainda sem Hover, Pages, Async, Do, Use, SetFPS, Display, Drag.

Relatório do Analista (novo): faltam Checkbox/Slider/Image/Textarea, fontes no Style, clipboard público, diálogos, DnD, multijanela, tray, acessibilidade, atalhos, animações, eventos por elemento (OnHover/OnFocus), eventos de janela, Restore/Maximized. Inconsistências: panic vs erro, Padding/Margin com ordem de campos diferente e Down em vez de Bottom, AsyncFunc.Wait com nome ruim, panic morto em provider.go:183. Custos: engine_set_root bloqueia o loop Go; engine_instance/camera/web/audio fazem malloc+lock+g_idle_add por chamada (falta lote); mount com C.CString por campo; View.Send faz json.Marshal; um lock global no motor. Corrigido: só gamepad e volume acima.

Próximos passos:
1. Setters vivos (Input.SetValue, Button.SetText) via engine_set_texts; Display "none".
2. Dirty flag por Bind (Value[T]) para o refresh não varrer tudo a 60 Hz.
3. Lote para engine_instance/camera/web/audio; engine_set_root sem bloquear o loop.
4. Teclas por enum numérico; Key sem mutex global/alocação.
5. Scroll/overflow e flex; Bind com formato; Size/OnResize/SetPosition.
6. OnFrame via frame clock do GTK; Vulkan sob demanda; cache de PangoLayout.
7. go-only: trampolim real em .syso, fila plana de eventos.
8. README: Pages, Async, Do, Hover, SetFPS, Gamepad, Display.

## 2026-12-16 07:22 UTC (execução 6)

Mudou:
- Bind de float32/float64 com NaN não marca mais o Text como alterado em todo refresh (antes NaN != NaN gerava engine_set_texts a 60 Hz). Teste TestWatchNaNStable.
- keyLocked não aloca mais o mapa de Hold por tecla; é criado só em Hold.
- PoC go-only real: C freestanding em .syso chamado por trampolim assembly com CGO_ENABLED=0: 2,1 ns/chamada; fill de 1K uint32 em 192 ns, 0 alocações (docs/go-only.md, internal/gocall/sysobench).

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 4 projetos): build frio ~64 s, com cache 0,8 s; binário 4,8 MB; RSS ocioso 77 MB (81 MB com audio+Vulkan); CPU ociosa 0-1%, 3,6% com 4 Binds mudando por quadro. Funcionam: Hover, Navigate/Back, Input, Key, Mouse, Bind(&struct), audio.Load inexistente devolve erro. Bugs: Input.SetValue e Button.SetText após o Start não atualizam a tela; Display "none" dá panic no Navigate; Key.Click perde toques rápidos (amostragem por quadro); Bind float64 sem formato; inline por padrão deixa Texts colados. Não verificado: transparência visual e cena Vulkan renderizada.

Relatório do Analista: além do já listado — Key(name) faz ToLower+slices.Contains por chamada; fallback reflect do Bind aloca; provider.go:189 ainda tem panic alcançável por Style inválido em Navigate; Sound.SetVolume encadeável e audio.SetVolume devolve error (inconsistente); AsyncFunc.Every/Wait/At sem doc, Ticks/ExecIn exportados. Corrigido: NaN e mapa de Hold. O resto ficou.

Próximos passos:
1. Setters vivos (Input.SetValue, Button.SetText): precisa de engine_set_button_text/input_value ou ids de elemento no lote de engine_set_texts.
2. Display "none" e panic de provider.go:189 virar erro; Click com latch entre quadros.
3. Dirty flag por Bind (Value[T]) para o refresh não varrer tudo a 60 Hz.
4. Lote para engine_instance/camera/web/audio; teclas por enum numérico.
5. Scroll/overflow e flex; Bind com formato; Size/OnResize/SetPosition.
6. OnFrame via frame clock do GTK; Vulkan sob demanda; cache de PangoLayout.
7. go-only: trampolim pela pilha do sistema (cgocall), fila plana de eventos, Windows em Go puro.
8. README: Pages, Async, Do, Hover, SetFPS, Gamepad, Display, Click por quadro.

## 2026-12-16 08:35 UTC (execução 7)

Mudou:
- Vulkans.Apply não acumula mais o mesmo objeto em v.objects a cada chamada (antes o remount/Navigate repetia câmeras, luzes e instâncias já aplicadas). Não medido em ns.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 5 projetos): build frio 67-73 s, com cache 0,76 s; binário 4,75-4,83 MB; RSS ocioso 78-79 MB (101 MB com 10 mil Texts); CPU ociosa 0 ticks, ~1% com OnFrame. Bugs ainda abertos: Input.SetValue e Button.SetText após o Start não atualizam a tela; Display "none" dá panic em Navigate (provider.go:189); Key.Click contou 8 de 20 toques rápidos (xdotool 5 ms); sem scroll. Atritos: Texts/Inputs inline e sem borda por padrão; Display só aceita inline/block, sem documentação. Não verificado: fechar janela sem barra, transparência com compositor, Vulkan/WebView/áudio/gamepad.

Relatório do Analista: Light não é viva (scene.go:104, mudanças depois do Apply nunca chegam à GPU); PlayAnimation, Gamepad(i) e Gamepad.Key dão panic enquanto LoadModel/audio.Load devolvem erro; Instance.Place e Model.Place com o mesmo nome e significados diferentes; Camera.changed, Instance.Place/PlayAnimation/Remove fazem calloc+lock+g_idle_add por chamada (falta lote); Eval sem retorno; Sound sem finalizer, OnEnd, Seek, PlayOneShot; audio_load decodifica sob startMu; Key por string faz ToLower+Index por consulta. Corrigido: só o acúmulo de v.objects.

Próximos passos:
1. Setters vivos (Input.SetValue, Button.SetText) via ids de elemento no lote de engine_set_texts.
2. Display "none" e provider.go:189 virarem erro; Click com latch entre quadros (o Testador ainda vê perda; a mudança presses==clicked em callback.go:276 não bastou).
3. Light viva (mutex + changed + engine_set_light); PlayAnimation/Gamepad com erro em vez de panic.
4. Lote para engine_instance/camera/web/audio; teclas por enum numérico.
5. Dirty flag por Bind (Value[T]); scroll/overflow e flex; Bind com formato.
6. OnFrame via frame clock do GTK; Vulkan sob demanda; cache de PangoLayout.
7. go-only: trampolim pela pilha do sistema (cgocall), fila plana de eventos, Windows em Go puro.
8. README: Display, Pages, Async, Do, Hover, SetFPS, Gamepad, Click por quadro, setters só antes do Start.

## 2026-12-16 09:22 UTC (execução 8)

Mudou:
- set_text (engine/linux/ui.c) reaproveita o PangoLayout do nó em vez de criar e destruir um por texto alterado; o queue_draw saiu de ui_set_text e roda uma vez por lote em on_set_texts (linux_daemon.c). Não medido em ns; Windows não alterado.
- Navigate com Style inválido ou Display "none" volta para a página anterior em vez de panic (provider.go, show).

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool + captura): build frio 81 s, com cache ~1 s; binário 4,8 MB (5,5 MB com Vulkan+audio); RSS ocioso 78 MB; CPU ociosa ~1%. Funcionam: resize externo refluindo, frameless, aviso de sem compositor, Input com teclado, aviso de Vulkan indisponível. Bugs: Key.Click devolve bool, então vários toques no mesmo quadro viram um (7 de 20 a 1 ms; contradiz o doc); Input focado consome as teclas (sem doc); cor só aceita #hex, "white" dá panic no Start; SetSize negativo gera Gtk-CRITICAL; Navigate com estilo inválido agora falha em silêncio (falta log); audio despeja ~35 linhas ALSA/JACK. Sem Size/OnResize/SetPosition. README ainda sem Pages, Async, Do, Hover, SetFPS, Drag, Display, formato de cor.

Relatório do Analista: on_motion cruza o cgo em todo movimento mesmo sem Mouse() (linux_daemon.c:371); ui_paint sem culling (ui.c:1172); hit_test usa cairo mesmo com raio zero (ui.c:889); content_pref_width O(profundidade²) (ui.c:471); vulkan_tick faz queue_draw todo quadro; guiKey usa GoString+map (usar id numérico); Styles.merge com reflect; mount sem arena; Bind default com reflect+Sprint (falta Stringer e tipos nomeados). Inconsistências: float32/float64, Key.Click/Mouse.Move consomem ao ler. Faltam flex/grid, overflow, fontes, foco por Tab, animações, lista virtualizada, DPI, modo headless. Corrigido: só PangoLayout, queue_draw por lote e o panic do Navigate.

Próximos passos:
1. Key.Click com contagem (Clicks() int) ou latch; log em Navigate inválido; cor com nomes básicos; validar SetSize.
2. Mouse em C só quando usado; culling no paint; hit_test sem cairo para raio zero; pref_w em cache.
3. Setters vivos (Input.SetValue, Button.SetText); Light viva.
4. Dirty flag por Bind (Value[T]); arena no mount; Styles.merge sem reflect.
5. Lote para engine_instance/camera/web/audio; teclas por enum; Vulkan sob demanda; OnFrame pelo frame clock.
6. Scroll/overflow e flex; Bind com formato.
7. go-only: trampolim pela pilha do sistema (cgocall), fila plana de eventos, Windows em Go puro.
8. README: itens acima.

## 2026-12-16 10:50 UTC (execução 9)

Mudou:
- Navigate que falha ao montar (Style inválido, Display "none") agora escreve o erro no stderr, em vez de falhar em silêncio. Sem medição (não é caminho quente).

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + injetor XTest + captura, 4 projetos): build frio 65 s, com cache ~0,8 s; binário 4,8 MB; RSS ocioso 78-83 MB (86 MB com 3000 Texts); CPU ociosa 0,2-1% (2,2% com 3000 Texts e Async a 5 Hz). Funcionam: reaproveitamento do PangoLayout (texto longo/curto/vazio relayouta certo), Navigate com estilo inválido não derruba, Key.Click contou 6 de 6 toques, RSS estável após Navigate/Back. Abertos: Input.SetValue e Button.SetText vivos; Button sem Style difícil de clicar (hit-test ou alvo de 8 px, sem separar); OnClick repetido sobrescreve em silêncio; Bind float64 sem formato; inline cola os elementos; sem sinal de Vulkan indisponível; ruído de ALSA. Não verificado: transparência, Vulkan renderizado, gamepad, resize/arrasto, WebView.

Relatório do Analista (novo): Text sem quebra de linha/elipse e sem fonte no Style (ui.c:204); sem foco/desabilitado; clipboard só cola (bloqueante); setters de App (SetSize/Min/Max) só valem antes do Start e há três SetSize com semânticas diferentes; SetFullscreen(false) usa RESTORE; Maximize toggle; Texts sem lock vs Inputs com; AsyncFunc com campos e métodos duplicados. Custos: engine_set_texts copia o lote duas vezes; ui_set_text relayouta a árvore inteira quando a largura muda (contador 9→10); engine_set_root bloqueia sob engine_lock (risco de deadlock, não confirmado); loop.post aloca closure por evento; Texts estáticos são comparados em todo refresh (não dá para pular sem perder SetText pós-Start); Bind sem Stringer/tipos nomeados. Corrigido: só o log do Navigate.

Próximos passos:
1. Fonte no Style + wrap/elipse em Text (ui.c text_layout); relayout parcial quando só muda a largura de um nó.
2. Setters vivos (Input.SetValue, Button.SetText) e SetText marcando dirty (permite pular Texts estáticos no refresh); dirty por Bind.
3. Scroll/overflow e flex; Bind com formato/Stringer; Display padrão block.
4. Fila plana de eventos (sem closure por evento); mouse em C só quando usado; culling no paint.
5. Teste de estresse de engine_set_root vs callbacks (deadlock?); hit-test de Button sem Style.
6. go-only: trampolim pela pilha do sistema (cgocall), fila plana, Windows em Go puro.
7. README: Pages, Async, Do (no-op antes do Start), Hover, SetFPS, Display, Gamepad.

## 2026-12-16 11:45 UTC (execução 10)

Mudou:
- on_motion (Linux) e WM_MOUSEMOVE (Windows) só cruzam para Go quando o app chamou Mouse() antes do Start (mouse_wanted = pointer_lock). Sem Mouse(), zero travessias cgo por movimento. Mouse() documenta que deve ser chamado antes do Start. Não medido em ns (depende de injeção de eventos); Windows não executado.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando.

Relatório do Testador (xvfb + injetor XTest, 4 projetos): build frio 54 s, com cache 0,6 s; binário 4,8 MB (5,5 MB com audio+Vulkan); RSS ocioso 77-83 MB; CPU ociosa 0,6-1,2% (3,6-4,4% com OnFrame 60 Hz ou 3000 Texts com 50 SetText/100 ms). Funcionam: Input.OnChange, OnClick, Key.Click 4/4, Navigate/Back, Use. Abertos: Input.SetValue após o Start não atualiza a tela; Bind de tipo nomeado (type Celsius float64) mostra 38.100000000000020; Bind(&struct) mostra "{ab 0}" sem aviso; layout inline cola e empurra elementos; sem API para saber se Vulkan está disponível; ~35 linhas ALSA/JACK. Não verificado: gamepad, transparência, resize, WebView.

Relatório do Analista: confirmou setters vivos e Light viva ausentes, Key(name) com ToLower+GoString, SetVolume inconsistente, Place com dois significados, três SetSize, panic vs erro (PlayAnimation, Gamepad), refresh varrendo tudo, ui_paint sem culling, hit_test com cairo, engine_set_root sob lock (deadlock não confirmado). Corrigido: só o mouse em C. O resto ficou.

Próximos passos:
1. Setters vivos (Input.SetValue, Button.SetText) com ids no lote; dirty por Bind.
2. Bind com reflect.Kind (tipos nomeados), formato de float; Bind(&struct) com aviso.
3. Culling no paint; hit_test sem cairo para raio zero; pref_w em cache.
4. Teclas por enum numérico; Light viva; erro em vez de panic em PlayAnimation/Gamepad.
5. Fonte, wrap/elipse; scroll/overflow e flex; Display padrão block.
6. Fila plana de eventos; lote para instance/camera/web/audio; OnFrame pelo frame clock.
7. go-only: trampolim pela pilha do sistema (cgocall), Windows em Go puro.
8. README: Pages, Async, Do, Hover, SetFPS, Display, Gamepad, Mouse antes do Start.

## 2026-12-16 12:22 UTC (execução 11)

Mudou:
- Setters vivos: Button.SetText e Input.SetValue chamados depois do Start (em handlers, Do ou Async) chegam à tela pelo mesmo lote de engine_set_texts (id com bit 63 para Input; ui_set_input em Linux e Windows; ui_set_text aceita Button). Input digitado não ecoa de volta (shown atualizado em changed). Teste TestRefreshLiveSetters. Não verificado na tela (sem captura); Windows não executado.
- Bind de tipo nomeado (type Celsius float64, int, uint, bool, string) usa reflect.Kind sem alocar; Stringer e error continuam por fmt.Sprint. Novo benchmark: BenchmarkNamedBindUnchanged 6,9 ns/op, 0 alocações (antes: Sprint por varredura, alocava).

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando.

Relatório do Testador (4 projetos, xvfb): build frio 71-85 s; binário 4,8 MB; RSS ocioso 79 MB (86 MB com 500 Texts, 113 MB com 12 mil Texts, ~36% CPU com Binds de tipos nomeados a 5 Hz, hoje corrigido para tipos básicos); Navigate/Back a 200/s ~55% CPU sem vazamento; SetFPS(30) entregou 30 fps exatos. Sem panic. Abertos: sem Size/OnResize, sem Clear/Append (lista dinâmica só por Navigate), sem scroll (2000 linhas vazam), Display padrão inline sem doc, Do antes do Start executa (doc), README sem Pages/Use/Async/Do/SetFPS/Hover/Drag/Display/cor.

Relatório do Analista: faltam widgets (Checkbox, Slider, Image, Textarea, Select, lista virtualizada), flex/grid/scroll, fonte/wrap/elipse, IME, acessibilidade, DPI/monitores, drop de arquivos, diálogos de arquivo, clipboard público, multijanela, tray, atalhos com modificador, animações, eventos por elemento. Inconsistências: PlayAnimation/Gamepad com panic, Place com dois sentidos, três SetSize, Down vs Bottom, float32/float64, leituras que consomem. Custos: ~33 pontos engine_* sem lote, Key por string, mount sem arena, loop.post com closure, Vulkan readback por quadro. Corrigido: só setters vivos e Bind por Kind.

go-only: sem avanço nesta execução.

Próximos passos:
1. Key.Clicks() int com contagem; teclas por enum; dirty por Bind (Value[T]) para pular o refresh de 60 Hz.
2. Fonte, wrap/elipse; scroll/overflow e flex; Display padrão block; lista dinâmica sem remontar tudo.
3. Culling no paint; hit_test sem cairo para raio zero; pref_w em cache; Light viva; erro em vez de panic em PlayAnimation/Gamepad.
4. Lote para engine_instance/camera/web/audio; fila plana de eventos; OnFrame pelo frame clock.
5. Diálogos de arquivo e clipboard público; widgets Checkbox/Slider/Image.
6. go-only: trampolim pela pilha do sistema (cgocall), Windows em Go puro.
7. README: Pages, Use, Async, Do, SetFPS, Hover, Drag, Display, cor, Mouse antes do Start, setters vivos.

## 2026-12-16 13:22 UTC (execução 12)

Mudou:
- guiKey não aloca mais string por evento de tecla: usa uma visão sem cópia (unsafe.String) do nome vindo do C; a chave do mapa só é copiada (strings.Clone) quando a tecla é nova. Benchmark BenchmarkSetKeyLocked (keys_test.go): 93 ns/op, 0 alocações (o ganho de C.GoString fica fora do benchmark, pois testes não usam cgo). Windows não executado.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando.

Relatório do Testador (xvfb + xdotool, 4 projetos): build frio 78-87 s, com cache ~0,8 s; binário 4,8 MB (5,5 MB com audio+Vulkan); RSS ocioso 78-79 MB (89 MB com 5000 Texts, 102 MB depois de 100 Navigate); CPU ociosa 0-1% (4% com OnFrame 60 Hz + SetText por quadro). Funcionam: Bind de tipos nomeados e Stringer, setters vivos (Input.SetValue, Button.SetText) via clique e Async, Navigate/Back x100, frameless/transparente, Vulkan sem driver só avisa. Abertos: OnClick repetido sobrescreve em silêncio; cor "white" dá panic no Start; audio.Load devolve nil sem placa de som (README contradiz) e ALSA/JACK despeja ~20 linhas; Navigate para página inexistente sem log; Vulkan.OnFrame não dispara sem driver e não há API de disponibilidade; Input.SetValue não chama OnChange (sem doc); Bind float64 sem formato (37.200000000000003); inline por padrão cola tudo; sem scroll (5000 itens cortados), sem Size/OnResize. Não verificado: Vulkan renderizado, gamepad real, transparência real, WebView, arrasto, resize.

Relatório do Analista: só leitura de código. Novos: WebView sem Eval com retorno/OnLoad/CanGoBack; áudio sem Seek/Duration/OnEnd e Playing() com chamada cgo por consulta; cena sem material/textura/picking/Rotate/Scale e Light/Cam sem Remove; sem getters em Texts/Buttons, sem Hide/Show/Remove, OnSubmit/OnFocus; sem SetTitle vivo, SetIcon, SetPosition, OnClose com veto; sem modo de teste embutido (Press/Screenshot); Start sem retorno de erro. Custos: guiKey (corrigido), callbacks sob mutex global + map, mount com C.CString e closure por campo (~3N allocs), ~33 pontos engine_* sem lote, Inputs com mutex por refresh. Corrigido: só o alloc do guiKey.

go-only: sem avanço nesta execução.

Próximos passos:
1. Dirty por Bind (Value[T]) para pular a varredura a 60 Hz; teclas por enum numérico sem lock.
2. Arena/serialização única no mount (engine_set_root em um []byte); lote para engine_instance/camera/web/audio.
3. Scroll/overflow, Display padrão block, lista dinâmica sem remontar; fonte, wrap/elipse.
4. Erros em vez de panic (cor com nome, Key, Gamepad, PlayAnimation, Start); OnClick acumulativo ou doc; log em Navigate inexistente; Bind com formato.
5. Culling no paint; hit_test sem cairo para raio zero; pref_w em cache; Light viva.
6. go-only: trampolim pela pilha do sistema (cgocall), fila plana de eventos, Windows em Go puro.
7. README: Pages, Use, Async, Do, SetFPS, Hover, Display, cor, Mouse antes do Start, setters vivos, audio sem placa.

## 2026-12-16 14:22 UTC (execução 13)

Mudou:
- Navigate para página não registrada depois do Start agora loga no stderr e mantém a página atual (antes: panic). Antes do Start continua panic. Sem medida (correção de robustez).
- go-only: PoC do trampolim pela pilha do sistema em internal/gocall/sysobench: assembly chama runtime·asmcgocall com C do .syso, CGO_ENABLED=0: 5,7 ns/chamada, 0 alocações (cgo 53 ns). Detalhes e limite (sem entersyscall; C bloqueante exige cgocall/iscgo) em docs/go-only.md.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Benchmarks atuais: RefreshUnchanged 3,9 us/op 0 allocs; NamedBind 4,7 ns; SetKeyLocked 75 ns.

Relatório do Testador (4 projetos, xvfb): build frio 61 s, cache 0,6 s; binário 4,8 MB (5,5 MB com audio+Vulkan+WebView); RSS ocioso 78-79 MB; CPU ociosa 0-1%. OnFrame 60 fps estável durante resize; Gamepad sem dispositivo ok. Bugs: container com Height fixo não recorta nem rola (conteúdo sobrepõe o resto); README diz que audio.Load falha sem placa mas devolve Sound (e ALSA/JACK imprime ~38 linhas); Vulkan.OnFrame não dispara sem driver e não há API de disponibilidade; cor "white" panic no Start e SetSize negativo gera Gtk-CRITICAL (não retestados). Faltam Size/OnResize/SetPosition. Não verificado: gamepad real, transparência, arrasto, WebView, Vulkan renderizado, Windows.

Relatório do Analista: race em Button/Texts.SetText fora de Do/Async (sem lock e sem acordar o loop); Windows sem lote real em engine_set_texts (um PostMessage e malloc por registro, windows_daemon.c:833); ids do lote sem geração (texto velho pode cair na árvore nova após set_root); Key(name) com ToLower+lock global por consulta; SetValue não chama OnChange, move caret ao fim; faltam estado reativo, lista/tabela, foco/Tab, menus de contexto, tooltip. Corrigido: só o panic do Navigate.

Próximos passos:
1. SetText/SetValue seguros fora do loop (atômico ou post) e acordando o loop; dirty por Bind para pular a varredura.
2. Lote real no Windows (um PostMessage com buffer); geração no cabeçalho do lote.
3. Overflow/clip/scroll, Append/Clear, Display padrão block; fonte, wrap/elipse.
4. Erros em vez de panic (cor com nome, Key, Gamepad, PlayAnimation, Start); API de disponibilidade do Vulkan; Size/OnResize.
5. Key resolvida para índice sem lock; fila plana de eventos; arena no mount.
6. go-only: C bloqueante sem cgo, Windows em Go puro, fila plana de eventos.
7. README: audio sem placa, Vulkan.OnFrame sem driver, overflow ausente, SetValue sem OnChange, Mouse/Do antes do Start.

## 2026-12-16 15:22 UTC (execução 14)

Mudou:
- Navigate depois do Start para página inexistente agora loga de verdade (o filtro em Navigate engolia o caso e o log da execução 13 nunca disparava).
- Start concorrente (segundo Start enquanto outro roda) agora dá panic claro em vez de SIGABRT em engine_start (realloc invalid next size). Reinício sequencial continua permitido.
- Sem medidas de desempenho nesta execução (correções de robustez). go-only: sem avanço.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (4 projetos, xvfb): build frio 63 s, cache 0,7 s; binário 4,8 MB; RSS ocioso 78-79 MB (83 MB com audio+Vulkan), 79,6 MB após 24 Navigate; CPU ociosa ~0%; SetFPS(15) exato. Abertos: cor "white"/"rgb()"/Display "flex" dão panic só no Start; SetSize negativo gera Gtk-CRITICAL; Min>Max sem aviso; Height fixo não recorta; OnClick repetido sobrescreve; Display block não afeta os filhos (inline cola); Button/Input sem estilo padrão ficam invisíveis; audio.Load sem placa devolve sucesso (README errado) e ALSA despeja ~37 linhas; SetVolume sem validação; sem Size/OnResize/Available do Vulkan. Não verificado: WebView, transparência, arrasto, Vulkan renderizado, gamepad, Windows.

Relatório do Analista: bug do log do Navigate (corrigido). Faltam State[T] reativo, OnSubmit/OnFocus, eventos de tecla com modificador, estilo (Opacity, sombra, Position, Gap, TextAlign, % ), headless/Press/Screenshot, OnClose com veto, SetTitle vivo, Eval com retorno, áudio Seek/Duration/OnEnd, recover de panic em callbacks. Custos: registro de callbacks com mutex global+map (~3N allocs no mount), awaitFunc aloca chan+closure por tick, refresh O(N) a cada lote, guiInputChanged com GoString por tecla, Instance.send um cgo por setter (sem lote), Playing() com cgo por consulta, perda de foco varre o mapa de teclas. Corrigido: só Navigate e Start duplo.

Próximos passos:
1. State[T]/dirty por Bind para pular a varredura; SetText seguro fora do loop.
2. Arena no mount e registro de callbacks indexado sem mutex/map; fila plana de eventos; lote de transformações de cena.
3. Overflow/clip/scroll, Display padrão block, Append/Clear; fonte, wrap/elipse; estilo padrão de Button/Input.
4. Erros em vez de panic (cor com nome, Key, Gamepad, Start); validação de SetSize/Min/Max; Size/OnResize; vulkan.Available().
5. recover de panic em callbacks; OnClick acumulativo ou doc.
6. go-only: C bloqueante sem cgo, Windows em Go puro, fila plana.
7. README: Display, Hover, SetFPS, Pages, Start único, audio sem placa.

## 2026-12-16 16:22 UTC (execução 15)

Mudou:
- Nenhuma mudança de código nesta execução (só verificação e relatórios). go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado. Sem medidas novas; go-only sem avanço.

Relatório do Testador (6 projetos, xvfb + XTest): build frio 51 s, cache 0,6 s; binário 4,6 MB (4,9 MB com audio+WebView); RSS ocioso 78-79 MB (83,7 MB com audio); CPU ociosa 0-1%. Bugs novos: panic em OnClick/OnFrame/Async derruba o processo (goroutine interna, sem recover possível); sem foco por Tab, Input consome Tab/Enter, sem OnSubmit; Sound.Play/Close após Close passam em silêncio; Display block não empilha filhos. Atritos: Mouse usa float64 e Styles float32; sem SetPosition/Size; Async que dorme congela a UI. Não verificado: Vulkan renderizado, WebView, transparência, som real.

Relatório do Analista: on_scroll (linux_daemon.c) não filtra nem usa smooth scroll; guiInvoke/awaitFunc aloca chan+closure por tick e prende thread do pool; refresh compara Buttons/Inputs a cada lote (dirty só em Texts); Key(name) com ToLower + slices.Contains por chamada; Key.Hold com map; engine_set_texts com malloc+memcpy; callbacks global com mutex+map. Faltam clip/scroll em Div, State[T], foco, clipboard, diálogos, multijanela. Inconsistências: Key panic vs LoadModel erro; Maximize toggle vs Fullscreen on/off.

Corrigido: nada (nenhum item atacado nesta execução).

Próximos passos:
1. recover de panic em callbacks com log.
2. Dirty por Bind estendido a Button/Input; State[T] com Set thread-safe; Key resolvida para índice sem lock.
3. Clip + scroll vertical em Div (usa Mouse().Scroll()); Display block padrão.
4. Foco por Tab, OnSubmit; erros em vez de panic (cor, Key, Gamepad, Start); Size/OnResize/vulkan.Available.
5. Arena no mount, callbacks indexados, awaitFunc sem chan, fila plana de eventos.
6. go-only: C bloqueante sem cgo, Windows em Go puro.
7. README: Pages, Use, Async, Do, SetFPS, Hover, Display, audio sem placa, Input consome Tab/Enter.

## 2026-12-16 17:22 UTC (execução 16)

Mudou:
- Panic em OnClick/OnFrame/Async/Do não derruba mais o processo: o laço de eventos roda cada callback com recover e loga a pilha no stderr (callback.go, safe). Teste TestLoopSurvivesPanic. Custo: um defer por callback, sem alocação extra no caminho normal. Sem medida de desempenho; go-only sem avanço.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (5 projetos, xvfb): build frio 53 s, cache 0,55 s; binário 4,8 MB (5,5 MB com Vulkan); RSS ocioso 79-80 MB; lista de 3000 Div+Text 90,6 MB (~3,5 KB/linha); CPU ociosa ~0-1%. Bugs: Div com Height fixo não recorta (confirmado com 3000 linhas); estilo do App ignora BorderSize/Color/Radius (sem janela frameless arredondada); Text com Width fixo corta no meio da palavra; Vulkans.Apply com *Instance nil dá SIGSEGV em scene.Restore; cor nomeada ainda panic no Start; audio.Load sem placa devolve sucesso (README errado, ~30 linhas ALSA); SetFPS(0/negativo) volta a 60 em silêncio; SetFPS(1000) ~920 fps. Suspeita não reproduzida: Bind(&int) sem valor visível numa captura.

Relatório do Analista: refresh O(N) por lote é o maior custo medido (5000 Texts com OnFrame = 31% CPU); cgo por item em instance/camera/web/audio; mount com ~3N allocs; ui_paint sem culling, hit_test com cairo, queue_draw global; nomes Down vs Bottom, dois Place, três SetSize; Light não é viva. Faltam scroll/clip, flex, fonte/wrap, widgets, foco, clipboard, diálogos, multijanela, State[T], headless.
Corrigido: só o recover de panic. Resto aberto.

Próximos passos:
1. Dirty por Bind/SetText (State[T]) para o refresh pular o que não mudou; SetText seguro fora do loop.
2. Clip + scroll vertical em Div, Display padrão block.
3. Aceitar *Instance nil em Apply; borda/raio no estilo do App; erros em vez de panic (cor, Key, Gamepad, Start).
4. Lote para instance/camera/web/audio; arena no mount; ids com geração; Windows com lote real.
5. Culling no paint; hit_test sem cairo; OnFrame pelo frame clock do GTK.
6. go-only: C bloqueante sem cgo, Windows em Go puro, fila plana de eventos.
7. README: Pages, Use, Async, Do, SetFPS, Hover, Display, audio sem placa.

## 2026-12-16 18:22 UTC (execução 17)

Mudou:
- parseColor sem alocação (#RGB/#RGBA usavam strings.Builder): BenchmarkParseColor 32,7 ns/op, 0 allocs. Aceita nomes básicos (white, black, red, green, blue, yellow, cyan, magenta, gray/grey, orange, purple), então "white" não dá mais panic no Start. Teste TestParseColor.
- Vulkans.Apply ignora objetos nil (antes: SIGSEGV em scene.Restore com *Instance nil); scene.Compact.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado. go-only sem avanço.

Relatório do Testador (xvfb + injetor XTest, 5 projetos): build frio 56 s, cache 0,64 s; binário 4,8-4,9 MB (5,5 MB com Vulkan+WebView+audio); RSS ocioso 76,6 MB (81 MB com audio/Vulkan); CPU ociosa 0,25-1,25% (2,5% com OnFrame 60 Hz); 2000 linhas = 80,6 MB, 88 MB após 60 Navigate/Back (não distingue vazamento de lixo ainda não coletado). Abertos: estilo do App ignora borda/raio; Div com Height não recorta nem rola; Text com Width fixo corta a palavra; SetFPS(<=0) vira 60 em silêncio; OnClick repetido sobrescreve; ~38 linhas ALSA/JACK sem placa; Enter em Input sem OnSubmit; Button sem estilo tem alvo de ~8 px; sem SetPosition/Size/OnResize; README sem Pages/Use/Async/Do/SetFPS/Hover/Display.

Relatório do Analista: deadlock de engine_set_root não existe (riscado). Novos: sem Canvas 2D, sem tema do sistema, Async depois do Start é ignorado em silêncio, post não checa stop (fila cresce depois do fim), history sem teto, Hover não zera campos (merge só copia não-zero), toC/merge por reflect por elemento com Hover (~3 mil merges por Navigate numa lista de 3000), Apply O(n²), Camera.Position+LookAt+Fov = 3 cgo, refresh O(N) em todo evento (inclui mensagens de WebView), guiWebEvent com GoString+closure sem coalescer, vulkan_tick com queue_draw por tick e fence sem timeout, WebViews.SetURL pode vazar view se o mount falhar. Corrigido: só nil em Apply e cores.

Próximos passos:
1. Dirty por Bind/SetText (State[T]) para o refresh pular a varredura; SetText seguro fora do loop.
2. Clip + scroll vertical em Div; Display padrão block; borda/raio no estilo do App; padding mínimo em Button.
3. post descartar com loop parado; Async depois do Start; Hover que zera campos; cache de C.Style por *Styles (sem reflect por elemento).
4. Lote de cena (engine_scene_batch); Light viva; fence com timeout.
5. Arena no mount; fila plana de eventos; Windows com lote real.
6. go-only: C bloqueante sem cgo, Windows em Go puro.
7. README: Pages, Use, Async, Do, SetFPS, Hover, Display, cor, OnClick, audio sem placa.

## 2026-12-16 19:22 UTC (execução 18)

Mudou:
- Novo internal/evq (fila plana de eventos, PoC go-only) e internal/evq/cbbench (callback //export de referência). Medido: 7,5 ns/evento na fila plana vs 73,8 ns/evento no callback cgo (melhor caso), 0 alocações. Detalhes em docs/go-only.md.
- Baseline do refresh (sem mudança de código): 1000 Texts sem mudança 6,5 ns/texto (0 allocs); 1000 mudando ~36 µs (1 alloc por texto, do strconv). Eliminar isso exige formatar direto no lote (append); adiado, ganho pequeno.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (5 projetos, xvfb + XTest): build frio 68 s, cache 0,7 s; binário 4,7-4,9 MB; RSS ocioso 78-79 MB, CPU 0%; lista de 2000 linhas com Bind e Async a 10 Hz: 90-92 MB, 7-8% CPU; 44 consultas Key por quadro ~1,4% CPU; 1 Text com Bind mudando por quadro +3,8% CPU (relayout é o item caro); só audio: 12-20 MB RSS, 500 ciclos Load/Play/Close e 8 goroutines sem race nem vazamento. Bug novo: Input.OnChange que chama Navigate perde o foco a cada tecla (só o primeiro caractere entra); sem Append/Clear nem Focus(). Atritos: faltam nomes de tecla (capslock, super, menu, print, numpad, comma) que dão panic; Shift/Ctrl+A contam como Click de "a" e o modificador também; Ogg rejeitado com "Invalid file"; Text/Bind irmãos colados; Tab não move foco. Não verificado: transparência, arrasto, Vulkan, WebView, gamepad real.

Relatório do Analista: sem IME (GtkIMContext), sem acessibilidade (UI é um widget Cairo), sem escala DPI pública, clipboard só colar e bloqueante (gtk_clipboard_wait_for_text na thread da UI), sem drag and drop, diálogos, multijanela, tray, atalhos, animações. OnFrame usa ticker em goroutine enquanto ui.c já usa gdk_frame_clock (Vulkan tem o clock correto). Plurais inconsistentes (Text→*Texts, Use→*Container), Navigate duplicado em App e children, Mouse float64 vs Styles float32.

Corrigido: nada de bugs (execução de medidas e PoC). Tudo acima ficou aberto.

Próximos passos:
1. OnFrame pelo frame clock do GTK (um wake-up a menos, sem jitter).
2. Dirty por Bind/SetText (State[T]); relayout só do Text que mudou; Append/Clear e Focus() para filtrar lista sem Navigate.
3. Clip + scroll vertical em Div; Display padrão block; estilo padrão de Button; nomes de tecla faltantes sem panic; modificadores separados do Click.
4. Clipboard copiar/colar assíncrono; diálogos de arquivo; IME no Input; Tab de foco, OnSubmit.
5. Cache de C.Style por *Styles; lote de cena; arena no mount.
6. go-only: ring SPSC C→Go + engine_wait ligando ao evq; C que bloqueia sem cgo; Windows em Go puro.
7. README: Pages, Use, Async, Do, SetFPS, Hover, Display, cor, OnClick, audio sem placa, Ogg.

## 2026-12-16 20:22 UTC (execução 19)

Mudou:
- Key aceita capslock, numlock, scrolllock, super, menu, print, pause (Linux e Windows emitem os nomes; antes davam panic). Teste TestValidKeyLockAndSystemNames.
- Bind com ponteiro nil tipado dá panic claro no Bind (antes SIGSEGV no Start). Teste TestBindNilPointerPanics.
- Sem medida de desempenho nesta execução; go-only sem avanço.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (5 projetos, Xvfb + XTest): build frio 55 s, cache 0,7 s; binário 4,9 MB; RSS ocioso 78-82 MB (20 MB só audio); CPU ociosa 0-1%. Bugs: Close antes de Start se perde e Start bloqueia para sempre; SIGSEGV intermitente (~3-4%) em engine_start/gtk_main com Starts repetidos no mesmo processo (suspeita: Start inválido recuperado antes); dois Start simultâneos dão panic (sem doc); estilos inválidos dão panic no Start, valores absurdos (NaN, negativo) passam; UTF-8 inválido gera warning do Pango e NUL corta o texto; Sound.Close em nil; borda/raio do App ignorados; sem Transparent()/vulkan.Available(); Scroll horizontal não chegou (talvez limite do XTest). Audio: ogg rejeitado, sem placa devolve sucesso e ~40 linhas ALSA.

Relatório do Analista: janela sem canal com payload (SetTitle/Size/Position/OnResize/OnClose vivos); sem Append/Clear/Remove; Texts/Buttons não são thread-safe (maior armadilha); web.View.send segura v.mu durante cgo; Instance/Cam: 1 cgo+malloc+idle por setter; Instance.send trava duas vezes; Gamepad ~20 locks por quadro (snapshot); Eval sem retorno; audio sem OnEnd/Seek; nomes Down/Bottom, UpLeft/TopLeft, Place duplo, plurais. engine_audio não faz malloc (corrige relatório antigo).

Corrigido: nomes de tecla e Bind nil. Resto aberto.

Próximos passos:
1. Close antes de Start; investigar SIGSEGV de Starts repetidos.
2. SetText thread-safe (atomic + dirty) e dirty por Bind; Append/Clear/Remove.
3. Clip + scroll em Div; Display block; borda/raio no App.
4. web.View.send sem lock durante cgo; lote de cena; snapshot de Gamepad.
5. OnFrame pelo frame clock do GTK; sanitizar UTF-8/NUL em Text.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.
7. README: Start único, Close, cores, Cursor/Display, Pages, Use, Async, Do, SetFPS, Hover, audio sem placa, Ogg.

## 2026-12-16 21:22 UTC (execução 20)

Mudou:
- Close antes de Start vira flag (closeEarly): Start retorna logo em vez de bloquear para sempre; a flag é limpa ao fim de cada Start. Teste TestCloseBeforeStartReturns. Sem medida de desempenho nesta execução; go-only sem avanço.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (5 projetos, xvfb): build frio 49,8 s, cache 0,6 s; binário 4,79 MB (5,5 MB com Vulkan); RSS ocioso 79-81 MB; 10 mil Texts numa Page = 106 MB (~2,8 KB/linha); 20 Navigate de 10 mil linhas = ~90 ms cada com a UI parada, RSS 155 MB. SIGSEGV de Starts repetidos não reproduzido (120 Starts). Bugs: Close antes de Start (corrigido); Input/Text não sanitizam UTF-8 nem NUL (Pango warning). Atritos: Min/Max de janela sem doc; sem Size/OnResize/SetPosition; Model.Place(x,y,z) sem exemplo no README; Start repetível e Async.At/Do sem doc. Não coberto: áudio, alfa da transparência, Vulkan com GPU, Drag.

Relatório do Analista: Key(name) faz ToLower+varredura linear por chamada; callbacks é mutex+map (ids como índice de slice dariam lock-free com o evq); guiInvoke cria chan por chamada; guiInputChanged copia string e trava duas vezes; Key("A") vs "a" depende do nome cru do C; pad* colide com teclas de usuário no mapa keys; faltam getters simétricos de janela, foco/Tab, eventos de teclado com modificadores, Start() error/context, Image/Checkbox/Select/Slider, lista virtualizada. Corrigido: só o Close. O resto ficou.

Próximos passos:
1. Sanitizar UTF-8/NUL em Text e Input; documentar Min/Max, Start repetível, Place(x,y,z), Async.At/Do.
2. Navigate de lista grande: arena por nó (~2,8 KB) e menos pausa; Append/Clear/Remove ou lista virtualizada.
3. callbacks com id como índice de slice sem mutex; guiInvoke sem chan por chamada.
4. SetText thread-safe + dirty por Bind; scroll/overflow e flex; Size/OnResize/SetPosition.
5. OnFrame pelo frame clock do GTK; Vulkan sob demanda; cache de PangoLayout; lote para web/instance/camera.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-16 22:22 UTC (execução 21)

Mudou:
- ui_paint pula nós fora do clip (cairo_clip_extents; Vulkan sempre desenha) e hit_test pula rounded_rect+cairo_in_fill quando os raios são zero (linux/ui.c). Sem benchmark (exige GTK com janela); ganho esperado em listas grandes, não medido.
- Text/Button/Input sanitizam UTF-8 inválido (U+FFFD) e NUL (callback.go clean, usado em appendRecord e cstring): 0 alocações no caminho válido. Teste TestClean. Resolve o warning do Pango.
- go-only sem avanço nesta execução.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 4 projetos): build frio 49,7 s, cache 0,57 s; binário 4,8 MB (4,5 MB só audio); RSS ocioso 79 MB (19,8 MB só audio); CPU ociosa 0-1%; 300 ciclos de audio sem vazamento. Abertos: Input.OnChange com Navigate perde o foco (só a 1ª tecla entra); Sound.Close em nil dá panic; audio.SetVolume(NaN/-1) sem validação; Ogg "Invalid file" sem citar formatos; Drag no App engole Click de mouseleft; estilos NaN/negativos passam; Button sem estilo minúsculo; sem Size/OnResize/SetPosition. Não coberto: alfa real, Vulkan com GPU, WebView, gamepad, scroll.

Relatório do Analista: Bind lê *p sem sincronização (data race se escrito noutra goroutine); refresh chama fmt.Sprint em Stringer/error a cada lote mesmo sem mudança; PangoLayout por Text no mount (eager) explica ~2,8 KB/linha e ~90 ms por Navigate de 10 mil linhas; caret_blink e vulkan_tick fazem queue_draw da janela inteira; guiWebEvent/guiInputChanged sem coalescer; post acorda sempre; lookup com mutex+map; setters de Camera/Instance 1 cgo+calloc+idle cada. Faltam virtualização de lista, flex, scroll/clip, widgets, IME, DnD, multijanela. Corrigido: culling, hit_test, sanitização. Resto aberto.

Próximos passos:
1. Input.OnChange+Navigate sem perder o foco; Append/Clear/Remove e Focus().
2. Bind sem alocação para Stringer/error e documentar thread-safety; SetText atômico + dirty.
3. Shaping preguiçoso do Pango; caret_blink/vulkan_tick com queue_draw_area.
4. Clip + scroll em Div; Display block; borda/raio no App; padding mínimo em Button.
5. Coalescer web/input; post só acorda se fila vazia; callbacks por índice de slice.
6. Sound.Close nil-safe, SetVolume validado, mensagem de Ogg.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.
8. README: Pages, Navigate, Use, Async, Do, SetFPS, Hover, Drag engole Click, UTF-8, audio sem placa.

## 2026-12-16 23:22 UTC (execução 22)

Mudou:
- Sound nil-safe: métodos e Playing() com receptor nil não dão mais panic (internal/sound, teste TestNilSound). SetVolume já validava NaN e faixa. Sem medida de desempenho nesta execução; go-only sem avanço.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 5 projetos): build frio 67-70 s, cache 0,9 s; binário 4,5 MB só áudio, 4,8 MB GUI, 5,1 MB com WebView; RSS ocioso 20 MB só áudio, 78-79 MB com janela; CPU ociosa 0-2 ticks em 3 s. Áudio com WAV de 8/16/24 bits e 96 kHz, 64 sons, Close duplo: ok (sem placa, só estado). Scroll chega. Abertos: Input.OnChange+Navigate perde foco (só "abc" de "abcde"); README diz que audio.Load falha sem placa mas devolve nil, WAV truncado carrega; borda/raio do App ignorados; Div sem clip/scroll; Text sem quebra; Async com Sleep congela a UI; Button sem estilo com alvo de ~8 px. Não verificado: gamepad, WebView renderizando, som real, alfa real.

Relatório do Analista (novo): áudio sem Seek/Position/Duration/OnEnd; Eval sem retorno e sem OnLoad/OnTitle; gamepad sem rumble/conexão; Vulkan sem pick e sem remover objeto; sem tema; sem Value[T] reativo; retornos inconsistentes (Close/Minimize/Maximize não encadeiam); faltam getters de janela; children.Navigate duplicado; Gamepad.Key colide com pad*. Custos: setters de áudio/web fazem 1 cgo por chamada; View.Send usa json.Marshal; View.replay reenvia scripts a cada remount; Key/Pressed/Click/Hold pegam lock global; closure por Text. Corrigido: só Sound nil-safe.

Próximos passos:
1. Input.OnChange+Navigate sem perder o foco; Append/Clear/Remove.
2. Value[T] ou SetText atômico + dirty; Bind sem alocação para Stringer.
3. Clip + scroll em Div; borda/raio no App; padding mínimo em Button.
4. Getters de janela, OnResize; Seek/Position/OnEnd; Eval com retorno.
5. Lote de comandos de áudio/web; Send sem json; lookup sem mutex.
6. Pango preguiçoso; queue_draw_area no caret_blink/vulkan_tick.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.
8. README: Pages, Navigate, Use, Async/Do (nunca Sleep em Async), SetFPS, Hover, audio sem placa.

## 2026-12-17 00:22 UTC (execução 23)

Mudou:
- Benchmarks de Key (keybench_test.go): Key("W") 34 ns e 1 alocação de 8 B (ToLower de maiúscula; minúscula não aloca), Key.Pressed 28 ns, 0 alocações, setKeyLocked 113 ns, 0 alocações.
- go-only sem avanço nesta execução.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 4 projetos): build frio 70,9 s, cache 0,1-1 s; binário 4,87 MB (5,13 MB com WebView e Vulkan); RSS ocioso 79 MB; CPU ociosa 0 ticks; com OnFrame a 60 Hz e um Text com Bind ~4,6% de CPU (antes 2,5%). Bugs abertos: Input.OnChange+Navigate perde o foco com digitação lenta; Drag engole o Click de mouseleft; Async roda no loop da UI (Sleep em Async congela os eventos). Gamepad sem dispositivo, transparência sem compositor, Vulkan e WebView ausentes não dão panic (só stderr). Atritos: sem vulkan.Available()/view.Err(), Eval sem retorno, Input sem Styles invisível, sem Focus()/OnSubmit. Não verificado: alfa real, Vulkan/WebView renderizando, gamepad real.

Relatório do Analista: macOS/iOS/Android são stubs sem aviso (falta gate no Start); faltam clipboard, diálogos, DnD, tray, multijanela, acessibilidade, IME, DPI/Scale, atalhos com modificadores, OnKey/OnText, flex, scroll, widgets (Image, Checkbox, Slider, Select), animação. Inconsistências: Close/Minimize/Do/Navigate não encadeiam; Key duplicado em App e Gamepad; Vulkans.Apply vs WebViews.Apply; estilos por string dão panic tardio. Custos: Key por quadro (ToLower+lock), guiInvoke com chan por chamada, refresh geral após cada lote com fmt.Sprint, json.Marshal em View.Send, 1 cgo por comando de áudio/cena/web, closure por nó. Nada corrigido nesta execução.

Próximos passos:
1. Dirty por Bind + SetText atômico (custo de OnFrame+Bind, ~4,6% a 60 Hz).
2. Gate de plataforma no Start (macOS/iOS/Android); clipboard e diálogos de arquivo.
3. Input.OnChange+Navigate sem perder o foco; Drag deixa passar Click; documentar Async no loop da UI.
4. Key constante resolvida na criação ou lote de teclas; callbacks por índice de slice.
5. Clip + scroll em Div; flex; Scale/OnScale e FontSize.
6. vulkan.Available(), Eval com retorno.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 01:22 UTC (execução 24)

Mudou:
- Key("W") sem alocação (lowerKey, letra ASCII maiúscula vira fatia de constante): 34 ns/1 alocação → 7,9 ns/0 alocações (BenchmarkKeyLookup).
- Medido: refresh sem mudança custa ~4 ns por Text e 0 alocações (1000 Texts = 4,1 µs); com mudança ~41 µs e ~1 alocação por Text. O custo de ~4,6% de CPU com OnFrame a 60 Hz não vem do refresh; vem do ticker, do post e das travessias cgo. Dirty por Bind não compensa pelo refresh; o ganho está em OnFrame pelo frame clock.
- go-only sem avanço nesta execução.

Verificação: ver commit; Windows não executado.

Relatório do Testador (xvfb, 4 projetos): build frio 61 s, cache 0,65 s; binário 4,9 MB; RSS 79-84 MB; CPU ociosa 0 ticks. Bugs abertos: panic em OnFrame vira log com stack a cada quadro (600 em 5 s); Key("comma") panic e nomes de teclas sem doc; Text com Width fixo corta sem quebrar (falta Wrap); números absurdos no Style somem com elementos em silêncio; Bind com goroutine externa dá data race (usar Do, sem doc). 200 trocas de janela via Do sem crash.

Relatório do Analista: IME existe no Linux (falta preedit, seleção, Ctrl+C/A/X, senha, OnSubmit, Focus); Styles são strings sem constantes; Navigate descarta elementos antigos (Bind/SetText viram no-op); refresh varre texts, buttons e inputs a cada lote; guiInputChanged copia string mesmo sem fn; unity build de C explica o build frio de 50-80 s; SetFPS promete frame clock mas usa Ticker; Minimize/Maximize antes do Start são descartados. Nada corrigido além do Key.

Próximos passos:
1. Log único e desligar callback que dá panic em OnFrame; nomes de tecla completos (comma etc.) e doc.
2. Wrap/WhiteSpace no Styles; validar números de Style.
3. OnFrame pelo frame clock do GTK; guiInputChanged sem cópia sem fn.
4. Clip + scroll em Div; Append/Clear/Remove; Input.OnChange+Navigate sem perder foco.
5. Dividir o unity build C para reduzir o build frio.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 02:22 UTC (execução 25)

Mudou:
- Tabela de callbacks (callback.go): lookup deixou de usar mutex + map e passou a usar chunks de atomic.Pointer indexados pelo id (register ainda usa o lock; lookup e unregister não). BenchmarkLookup: 16,6 ns/op → 1,1 ns/op, 0 alocações. Teste TestRegisterLookup (callback_test.go). Cada guiInvoke/OnFrame deixa de pegar o lock global.
- go-only sem avanço nesta execução.

Verificação: go vet, build, test no Linux e cross-compile Windows (mingw); ver commit. Windows não executado.

Relatório do Testador (xvfb, 5 projetos): build frio 57,9 s, cache 0,7 s; binário 4,8 MB (5,57 MB com Vulkan + audio); RSS ocioso 79 MB (83 MB com Vulkan/audio/gamepad), 109 MB com 5000 Texts (~6 KB por Text com Hover); CPU ociosa 0 ticks sem OnFrame, ~2% com 5000 Texts + OnFrame vazio. Bugs abertos: scroll não faz nada em lista longa; Tab não muda foco entre Inputs e Ctrl+A não seleciona; Text com Width corta sem quebrar e inline por padrão cola os Texts; Key.Click consome o clique (segundo Click no quadro dá false); Escape não fecha a janela (sem doc). Sem crash.

Relatório do Analista: sem Value[T] tipado; sem Gap/Wrap/Grid/Overlay; sem foco/Tab/OnKey com modificadores/Focus(); sem Scale, Clipboard, diálogos, SetIcon, tema, fontes, imagens; Start() sem error nem context; sem modo headless de teste. Inconsistências: Close/Minimize/Maximize/Do não encadeiam e Minimize/Maximize antes do Start são descartados; Page/Navigate duplicados em App e children; Vulkans.Apply vs WebViews.Apply. Custos: guiInvoke com chan por tick (awaitFunc); loop.post com mutex + slice e evq só usado por teclado/gamepad (ligar mouse/input/web); Sound com 1 cgo por setter e Playing por quadro. Corrigido: só o lookup de callbacks.

Próximos passos:
1. Clip + scroll em Div; Wrap/WhiteSpace; Display padrão block para Text/Input.
2. Foco por Tab, Focus(), OnSubmit, Ctrl+A/C/V em Input.
3. Close/Minimize/Maximize/Do encadeáveis e guardados antes do Start; Start() error.
4. Ligar mouse/input/web ao evq; guiInvoke sem chan por tick; OnFrame pelo frame clock do GTK.
5. vulkan.Available(), Eval com retorno, Seek/Position/OnEnd no áudio.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.
7. README: Display, Click consome, Escape/F11, Hover, Async, Navigate, Use.

## 2026-12-17 03:22 UTC (execução 26)

Mudou:
- frameFunc.tick reaproveita o método-valor f.run (antes alocava um closure de 16 B a cada quadro de OnFrame). BenchmarkFrameTick (frame_test.go): 108,5 ns e 1 alocação → 90,3 ns e 0 alocações.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 4 projetos): build com cache 0,7-1 s; binário 4,87 MB (4,91 MB com audio); RSS ocioso 78,5-79 MB (83 MB com audio); CPU em 3 s: 0 ticks sem OnFrame, ~1,3% com OnFrame + Mouse().Position + Bind. Sem crash. Achados: Navigate para página inexistente só loga (sem erro); At no passado dispara na hora (sem doc); Async com Sleep trava o loop e atrasa outros Async (conhecido); cursor "grab" inválido dá panic só no Start, sem constantes nem doc; panic de Style não aponta a linha do usuário; SetVolume fora da faixa faz clamp silencioso; ALSA/Jack sem placa de som despejam ~30 linhas no stderr; Start() sem error. Não verificado: alfa, som real, Vulkan/WebView renderizando, scroll.

Relatório do Analista: Vulkan: Instance só tem Place/PlayAnimation (faltam rotação, escala, visibilidade, picking, screenshot); áudio sem Seek/Position/OnEnd/pan/pitch nem carga por bytes; WebView sem Eval com retorno, OnLoad/OnError; gamepad sem rumble nem eventos de conexão. Inconsistências: setters com 4 estilos, Model.Place vs Instance.Place, percentuais sem unidade, PlayAnimation com nome inválido dá panic, Vulkans.Apply vs WebViews.Apply, Bind por reflection. Custos: 1 cgo por Place/Camera/Light/Sound, Playing() por cgo, Gamepad.Key com Sprintf, cópia de string em WebView.command. Corrigido nesta execução: só a alocação por quadro de OnFrame.

Próximos passos:
1. Instance em lote (SetTransforms, Cam.Set atômico) e Sound.Playing sem cgo.
2. Gamepad.Key sem Sprintf; Style inválido com erro claro; constantes de cursor.
3. Clip + scroll em Div; Wrap/WhiteSpace; foco por Tab, Focus(), OnSubmit.
4. Close/Minimize/Maximize/Do encadeáveis; Start() error; gate de plataforma.
5. OnFrame pelo frame clock do GTK; ligar mouse/input/web ao evq; guiInvoke sem chan por tick.
6. Eval com retorno; vulkan.Available(); Seek/Position/OnEnd no áudio.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 04:22 UTC (execução 27)

Mudou:
- Gamepad.Key usa lowerKey (sem ToLower): "A" 0 alocações, 4,9 ns/op (BenchmarkGamepadKey). Não havia Sprintf no caminho de Key; só o panic de erro usa.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 4 projetos): build frio ~48 s, cache 0,07-0,6 s; binário 4,8-4,9 MB; RSS 78-83 MB, 128 MB com 20 mil Divs+Text (Navigate para 2 mil, devolução de memória não medida); CPU ociosa 0 ticks sem OnFrame, ~1,7% com OnFrame+Key+Gamepad, ~3% com 2 mil itens e OnFrame vazio. Bugs abertos: panic em OnFrame loga a cada quadro (299 em 5 s) e Key("comma") dá panic; nomes de tecla sem doc; audio.Load com arquivo inexistente abre o dispositivo e despeja ~40 linhas de ALSA (README diz que devolve erro sem placa, mas devolve nil); SetVolume(150) faz clamp silencioso; Navigate inexistente só loga. Falta modo headless/injeção de eventos para testar digitação. Sem crash.

Relatório do Analista: sem Bind[T] genérico; sem Append/Remove/Clear nem lista virtualizada; sem layout customizado; erros viram panic/log. Data race: refresh lê Buttons.Text sem lock (callback.go:173) enquanto Inputs usa in.mu; Texts/Buttons.SetText sem lock. Custos: Bind default com fmt.Sprint por refresh (facade.go:640); clean com 2 passadas (callback.go:151); engine_set_texts com malloc+g_idle_add por lote (linux_daemon.c:704); engine_set_root bloqueia com pthread_cond_wait (linux_daemon.c:724); mounter com C.CString + closure de free por string (provider.go:267-293), ~10 mil alocações para 5000 nós, explica ~6 KB por Text. Corrigido: só Gamepad.Key.

Próximos passos:
1. Arena de strings no mounter (1 free) e lock/atomic uniforme em Texts/Buttons.SetText (race).
2. Log único e desligar callback com panic em OnFrame; validar Key na criação; doc dos nomes (comma etc.).
3. Bind[T] genérico; clean em uma passada; engine_set_texts com buffer reutilizável.
4. Audio.Load sem abrir dispositivo para arquivo inexistente; corrigir README.
5. Clip + scroll em Div; Wrap/WhiteSpace; foco por Tab, Focus(), OnSubmit.
6. Close/Minimize/Maximize/Do encadeáveis; Start() error; gate de plataforma.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 05:22 UTC (execução 28)

Mudou:
- Panic em OnFrame/frameFunc agora é logado uma vez com stack e o callback é desligado (antes: um log com stack por quadro, ~300 em 5 s). Teste TestFramePanicDisables (frame_test.go).
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + injetor XTest, 5 projetos): build frio 45 s, cache 0,6 s; binário 4,8-4,9 MB (5,5 MB com áudio + Vulkan); RSS 78,5-79 MB (84,5 MB com áudio + Vulkan); CPU 0 ticks sem OnFrame, 3-8 ticks em 6 s com Async 100-300 ms. Bugs novos: (1) Navigate (ou Do) postado durante a primeira montagem, antes do motor rodar, é descartado em silêncio (engine_set_root devolve false com engine_running falso, linux_daemon.c:724; show() em provider.go:208 não loga); (2) hover se perde após remount com o ponteiro parado. Atritos: Width negativo vira largura automática em silêncio; Bind de float32 mostra dígitos crus, rune/byte mostram número; Async com SetValue sobrescreve digitação; Navigate dentro de builder cria cadeia sem limite; Enter e Tab não geram evento. Sem crash.

Relatório do Analista: lacunas vs Gio/Fyne/Qt: sem Checkbox/Radio/Slider/Select/Image/Tabs/lista virtualizada, sem flex/grid/clip/scroll, sem acessibilidade, DPI público, clipboard público (colar é bloqueante, ui.c:447), drag and drop, diálogos, multijanela, tray, atalhos com modificadores, animações, headless. Inconsistências: Down vs Bottom em Padding/Margin; três SetSize; Model.Place vs Instance.Place; Light não é viva, Camera é; Texts/Buttons.SetText sem lock (race). Custos: OnFrame por Ticker + post + refresh O(N); mount com ~3 alocações por nó (arena resolveria); 1 cgo por Place/Camera/Sound; View.Send com json.Marshal; Key com lock global por consulta; Vulkan faz readback e queue_draw por quadro. Corrigido nesta execução: só o panic em OnFrame.

Próximos passos:
1. Navigate/Do antes do motor rodar: segurar a fila ou logar; hover após remount.
2. Arena de strings no mounter (1 free) e lock/atomic uniforme em Texts/Buttons.SetText (race).
3. Validar Key na criação (comma etc.) e doc dos nomes; Style inválido com erro claro (Width negativo).
4. Clip + scroll em Div; Wrap/WhiteSpace; foco por Tab, Focus(), OnSubmit.
5. OnFrame pelo frame clock do GTK; ligar mouse/input/web ao evq; guiInvoke sem chan por tick.
6. Bind[T] genérico; clean em uma passada; engine_set_texts com buffer reutilizável.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 06:22 UTC (execução 29)

Mudou:
- Instance.Place/PlayAnimation/Remove leem e enviam o estado com um lock só (antes: lock, unlock, lock, unlock) e instância removida não envia mais Place/Play ao motor. BenchmarkInstancePlace (internal/scene): 41,1 ns → 27,4 ns, 0 alocações. Teste TestRemovedInstanceSendsNothing.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw). Windows não executado.

Relatório do Testador (xvfb, 3 projetos): build frio ~79 s, cache 0,8 s; binário 4,82-4,89 MB; RSS 78,7 MB (janela sem barra/transparente), 84 MB com 3000 Texts; CPU 0 ticks ocioso, ~3,7% com Async Every(50ms) sobre 3000 nós (refresh O(N)). Achados: Close/Minimize/Maximize não encadeiam e Minimize/Maximize antes do Start são descartados; falta doc de thread-safety de Async/Bind/SetText (race vista pelo usuário com n++ em Async); Page recebe *Container mas Div devolve *Containers (atrito); README sem Page/Navigate/Back/Use; panic em OnFrame desliga o callback só com aviso no stderr (~20 linhas de stack). Não verificado: digitação, Tab, scroll, Vulkan, áudio, WebView.

Relatório do Analista: Sound/Model sem estado closed nem finalizador; comandos de Sound antes do Start descartados (mesmo padrão do Navigate); Light sem mutex (race latente com Position); Mount faz calloc/free de lights e instances por Apply e 2 locks por instância; View.Send com json.Marshal; gamepad com 1 lock por consulta (5-10 por quadro; snapshot atômico resolveria); Instance sem rotação/escala/visibilidade/lote; webview sem Eval com retorno nem OnLoad/OnError; sem inspetor de debug, animações, tema, multijanela. Corrigido: só os locks de Instance.

Próximos passos:
1. Snapshot atômico do gamepad por quadro; Mount com um lock por instância e sem calloc por Apply; Light com lock.
2. Sound/Instance: guardar comandos antes do Start e ignorar após Close; Close idempotente com finalizador.
3. Navigate/Do antes do motor rodar: segurar a fila ou logar; hover após remount.
4. Arena de strings no mounter (1 free) e lock/atomic uniforme em Texts/Buttons.SetText (race); doc de thread-safety.
5. Clip + scroll em Div; Wrap/WhiteSpace; foco por Tab, Focus(), OnSubmit; Close/Minimize/Maximize encadeáveis.
6. OnFrame pelo frame clock do GTK; refresh incremental em vez de O(N); ligar mouse/input/web ao evq.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 07:22 UTC (execução 30)

Mudou:
- Race em Texts/Buttons.SetText corrigida: mutex por nó, usado por SetText, Texts.current e refresh. Teste TestSetTextRace (go test -race). Escrita direta no campo exportado Text continua sem lock.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + XTest): build frio 57-62 s; binário 4,8-4,9 MB; RSS 79 MB (125-137 MB com 2 páginas de 20 mil Texts); CPU ociosa 0 sem OnFrame, ~2% com OnFrame vazio e 0 nós, ~7% com 20 mil nós (refresh O(N) por quadro); montagem de 20 mil Texts ~0,4 s de CPU; digitar ~2 ms por tecla. Funcionou: digitação UTF-8/emoji/Backspace, Scroll, Navigate/Back com 20 mil nós, audio.Load com erro em arquivo inexistente/inválido, Close duplo. Bugs: Div com Height não corta nem rola; Texts irmãos colam sem espaço; ruído ALSA/JACK no stderr sem placa; SetVolume sem validação; Enter/Tab/Backspace em Input geram Key (README diz que não); Input e Button sem aparência padrão; Gamepad(i) fora de 0-3 dá panic. Não coberto: WebKitGTK, Vulkan real, evdev, áudio audível.

Relatório do Analista: confirmou race (corrigida agora), comandos descartados antes do motor rodar (engine_set_root, engine_view_apply, engine_instance, set_camera, web, window_command, mouse_lock), mounter com ~3 alocações por nó, engine_set_texts com malloc por lote, refresh O(N), Bind com reflect+Sprint, paste bloqueante. Novas lacunas: Async/Every/At sem context nem Stop, sem Enabled, Tooltip, diálogos, tema, OnResize/Size; Instance.Remove não encadeia; Panic como único canal de erro.

Próximos passos:
1. Lista suja no refresh e OnFrame (CPU ociosa O(alterados)).
2. Fila de comandos pendentes antes do motor rodar (Go), esvaziada no start.
3. Arena de strings no mounter e buffer reutilizável em engine_set_texts.
4. Clip + scroll em Div; coluna/bloco por padrão para Text; aparência padrão de Input/Button; OnSubmit/Tab.
5. Stop/context em Async/Every/At; Enabled; validar volume; Gamepad fora da faixa sem panic; silenciar ALSA/JACK.
6. Bind[T] genérico; clean em uma passada.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 08:22 UTC (execução 31)

Mudou:
- Sem mudança de código. Tentei tirar o defer de Texts.current: sem ganho mensurável (BenchmarkRefreshUnchanged 1000 Texts ~19-21 µs/op antes e depois, 0 alocações; a máquina está mais lenta que nas execuções 1-2), então foi desfeito.
- go-only sem avanço nesta execução.

Relatório do Testador (xvfb + xdotool, 4 projetos): build frio 68 s, cache 0,8 s; binário 4,82-4,88 MB; RSS 78-79 MB; CPU ociosa ~0. Bind de float32/rune/byte/Duration/bool/Stringer/error funciona. Async.Every para ao fechar. Do antes do Start executa. Sem compositor a transparência avisa no stderr. WebView sem WebKitGTK só loga e o app segue. Bugs/atritos: Input focado engole Enter e Tab (Key dá 0), Tab não muda foco, sem OnSubmit/Focus(); Bind(**string) mostra endereço e Bind(&rune) mostra número, sem aviso; janela abre 400x400 e centralizada sem doc; Start não sinaliza Vulkan/WebView indisponível; Async sem Stop; Page recebe *Container e Div devolve *Containers; Bind float64 sem formato.

Relatório do Analista: refresh roda após todo lote e varre todos os Texts/Buttons/Inputs (O(N) ocioso, 1 lock por nó); Bind default com reflect+Sprint; ui_set_text refaz Pango e relayout total quando a largura muda; Instance.Place/Camera/Sound fazem 1 cgo+calloc+g_idle_add e ui_instance/ui_set_camera varrem todos os nós (falta índice de views Vulkan); hit_test O(N) por movimento do mouse; place_webviews varre tudo a cada layout; Inputs.changed copia o valor inteiro por tecla; View.Send faz 3 alocações; on_set_root bloqueia o loop. Faltam Enabled, Tooltip, eventos por elemento, Opacity/Overflow/fonte/Gap no Style, OnResize/Size/DPI, OnClose, Eval com retorno, Seek/OnEnd no áudio. Nada disso foi corrigido nesta execução.

Verificação: go vet, build e test no Linux passando; cross-compile Windows não reexecutado (sem mudança de código).

Próximos passos:
1. Lista suja no refresh: SetText/SetValue marcam o nó; slice separado só dos nós com Bind (read != nil); não varrer quando o lote não mexe em estado.
2. Índice de views Vulkan em ui (sem varrer nós) e lote de comandos 3D.
3. Input: Enter/Tab, OnSubmit, Focus(); Bind com aviso para tipos sem suporte.
4. Clip + scroll em Div; Enabled; Stop/context em Async.
5. Hit-test só em nós interativos; ui_set_text sem relayout total.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 09:22 UTC (execução 32)

Mudou:
- audio_start protegido por spinlock, com o erro da primeira tentativa memorizado (antes: bool sem lock, dois audio.Load concorrentes podiam chamar ma_engine_init duas vezes e, sem placa de som, cada Load repetia o ruído ALSA). Não medido em execução; só leitura de código.
- evq.Push guarda float32 por bits (math.Float32bits) em vez de converter para uint32 (perdia fração e negativos). Teste TestNegativeFraction.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + injetor XTest próprio, 4 projetos): build frio 54 s, cache 0,6 s; binário 4,83-4,90 MB; RSS 78-79 MB, 89-120 MB com 3 páginas de ~6000 nós (plateau, sem vazamento); CPU ociosa 0; SetFPS(60) com 2 Binds por quadro ~4%; Async.Every(100ms) ~1,2%; montar ou voltar 6000 nós ~30 ms. Sem crash. Atritos: Input/Button ficam inline e MarginTop em Button inline é ignorado, sem doc; Page recebe *Container e Div devolve *Containers; Navigate sem limite de histórico nem Replace; sem OnSubmit/Focus; Async sem Stop; Bind float64 cru. Não coberto: -race, WebView, Vulkan, áudio.

Relatório do Analista (só leitura): Async/Page depois do Start são race e não surtem efeito; Gamepad.Connected ignora foco; Sound sem estado fechado nem finalizador; cada engine_key faz 1 cgo + lock mesmo sem consulta; movimento do mouse e eixo do gamepad 1 cgo por evento sem coalescer; Key.Hold aloca map por tecla; Load de áudio decodifica síncrono; Input só trata Ctrl+V; estilos sem distinção 0 vs indefinido; Navigate sem parâmetros; quatro políticas de erro. Corrigido: só os dois itens acima.

Próximos passos:
1. Coalescer teclado/mouse/gamepad em C, 1 snapshot por quadro; filtrar auto-repeat em C.
2. Lista suja no refresh; índice de views Vulkan.
3. Sound/Instance: estado fechado, Close idempotente, comandos antes do Start; Async/Page em runtime com lock e Stop.
4. Input: Enter/Tab, OnSubmit, Focus(), seleção e Ctrl+C/X/A; doc do layout inline/block.
5. Clip + scroll em Div; Enabled; limite de history e Replace.
6. go-only: ring C→Go ligado ao evq (agora com floats corretos), C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 10:22 UTC (execução 33)

Mudou:
- Race em mount corrigida: Buttons, Inputs e Texts leem o texto/valor sob o lock do nó ao montar (antes Buttons.mount lia b.Text sem b.mu; achado do Testador com -race). go test -race passa.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test (e -race na raiz) no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 5 projetos): build frio 65-69 s, cache 0,7 s; binário 4,8 MB (5,5 com vulkan); RSS ~79 MB (97 com -race); CPU ociosa 3-4 ticks só com OnFrame a 60 fps. Bugs: race do mount (corrigido); audio.Load/Stream abrem o dispositivo e despejam ~35 linhas ALSA/JACK mesmo com arquivo inválido; Vulkans.OnFrame nunca dispara sem GPU, sem aviso na doc; Navigate de página inexistente só imprime em stdout. Atritos: SetVolume não valida; sem vulkan.Available(); Vulkans.Apply(nil) ignorado; README sem seção Vulkan nem thread-safety. Não coberto: digitação/Tab, scroll real, GPU, WebView.

Relatório do Analista (só leitura): faltam handles/Ref de elemento, eventos por elemento (OnClick só em Button), seleção de texto, fonte/opacity/gap no Style, SetLogger/OnError, OnStart/OnShutdown, toque/gestos, Window com Size/OnResize/OnClose/Scale, clipboard/diálogos/DnD, estados :focus/:disabled. Custos: Vulkans.Apply O(n²) com calloc por chamada, Style copiado por valor por elemento (Style.Compile resolveria), guiInputChanged copia o valor inteiro por tecla, engine_lock global. Nada corrigido além do race.

Próximos passos:
1. audio: validar arquivo antes de abrir o dispositivo; silenciar ALSA/JACK; validar SetVolume.
2. Lista suja no refresh; índice de views Vulkan; Vulkans.Apply sem O(n²).
3. Coalescer teclado/mouse/gamepad em C, 1 snapshot por quadro.
4. Clip + scroll em Div; eventos por elemento; Ref; Input Enter/Tab/OnSubmit.
5. SetLogger/OnError; docs de Vulkan e thread-safety; vulkan.Available().
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 11:22 UTC (execução 34)

Mudou:
- audio.Load/Stream valida o arquivo com ma_decoder (audio_probe) antes de abrir o dispositivo: arquivo inválido ou inexistente falha em microssegundos, sem ruído ALSA/JACK. Confirmado pelo Testador (xvfb). SetVolume ainda abre o dispositivo na primeira chamada.
- Dirty por Bind avaliado de novo e não feito: Text é campo público e pode ser escrito sem marcação, então não dá para pular a varredura sem mudar a semântica; o custo medido na execução 24 (~4 ns por Text) não justifica.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 4 projetos): build frio 77 s, cache 0,8 s; binário 4,82-5,53 MB; RSS 77-83 MB; CPU ociosa 1-2% só com OnFrame/Async. Sem crash. Digitação e acentos em Input, scroll e Vulkan sem GPU (avisa no stderr) funcionam. Bugs: Div com Height fixo não recorta nem rola; Tab/Enter/Ctrl+A em Input não fazem nada; audio.SetVolume(-5) sem validação e abre o dispositivo com ~41 linhas ALSA/JACK; Minimize antes do Start ignorado; Vulkans.OnFrame não dispara sem GPU, sem API para saber. Docs faltando: áudio só abre dispositivo em SetVolume/Play, Page/Navigate/Async, thread-safety do Bind, Div sem overflow.

Relatório do Analista (só leitura): o dirty por Bind é baixa prioridade (4-7% de CPU a 60 Hz vem do ticker/post/cgo, não do refresh); sugere OnFrame pelo frame clock do GTK como nº 1. Faltam Ref/handle de elemento com Remove/Append, Enabled, Focus, layout flex/grid, clip e scroll, Start() error, vulkan.Available(). Inconsistências: Close/Minimize/Back/Do sem retorno encadeável, Page(*Container) vs Div(*Containers), erros por error vs panic. Custos: cgo + g_idle_add por item (camera, instance, web, audio, window), CString + closure por campo no mount, guiInvoke cria canal por chamada. Nada disso foi corrigido nesta execução.

Próximos passos:
1. OnFrame pelo frame clock do GTK e pausa sem foco.
2. Clip + scroll em Div; Display block por padrão.
3. Input: Enter/Tab, OnSubmit, Focus(); Ref de elemento, Enabled.
4. audio.SetVolume validado e sem abrir dispositivo antes do Play; doc de áudio.
5. Coalescer teclado/mouse/gamepad em C, 1 snapshot por quadro; índice de views Vulkan.
6. Start() error, vulkan.Available(), docs de Page/Async/thread-safety.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 12:22 UTC (execução 35)

Mudou:
- audio.SetVolume (master) não abre mais o dispositivo: o volume fica guardado em C (audio_master) e é aplicado quando o engine inicia no primeiro Play. Não medido com placa de som; só leitura de código, testes e vet.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 4 projetos): build frio 64 s, cache 0,8 s; binário 4,81-5,12 MB; RSS 79-90 MB; CPU ociosa 0. WebView sem WebKitGTK, janela transparente, áudio, Navigate x3000 (~65 µs) e Back x5000 ok. Bugs: Div com Height fixo sem clip/scroll (confirmado); history sem limite nem Replace; Async roda no loop da UI, Sleep dentro dele derruba OnFrame para ~1 fps e não há doc; Texts irmãos colam sem espaço; caminho de audio.Load relativo ao cwd sem doc.

Relatório do Analista (só leitura): caminho de entrada Go↔C saudável. Achados: scroll de touchpad sem fração no Linux (falta GDK_SMOOTH_SCROLL_MASK + gdk_event_get_scroll_deltas em on_scroll); auto-repeat atravessa o cgo; Shift esquerdo/direito e Enter/KP_Enter compartilham nome e soltam juntos; Key/Mouse/Gamepad pegam um mutex por consulta (Mouse.Frame e ponteiro de keyState reduziriam); README errado em audio.Load (diz que erra sem som) e sem aviso de Mouse() antes do Start. Patches propostos: App.OnKey (Go puro), App.Size/OnResize, scroll suave. Nada disso aplicado.

Próximos passos:
1. Scroll suave no Linux; OnKey; Size/OnResize.
2. Clip + scroll em Div; doc de Async na thread da UI; Stop/context.
3. OnFrame pelo frame clock do GTK e pausa sem foco.
4. Input: Enter/Tab, OnSubmit, Focus(); Ref de elemento, Enabled; limite de history e Replace.
5. Corrigir README (audio.Load, Mouse antes do Start); coalescer entrada em C; índice de views Vulkan.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 13:22 UTC (execução 36)

Mudou:
- Scroll suave no Linux: GDK_SMOOTH_SCROLL_MASK e gdk_event_get_scroll_deltas em on_scroll, entregando a fração do touchpad a engine_mouse (antes só ±1). Não exercitado em execução (XTest não gera eventos smooth); só compila.
- Light com mutex: Position/Intensity e scene.Mount não disputam mais (race apontada pelo Analista).
- README: audio.Load só valida e decodifica; o dispositivo abre no primeiro Play.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 5 projetos): build cache 0,7 s; binário 4,82-5,53 MB; RSS 79 MB (95-98 com -race), 110 MB com 5000 itens e 206 MB com 20000; CPU ociosa 2-3 ticks só com OnFrame, 3% com 5000 itens (refresh O(N)), 11% com 20000. Bugs: Bind lê a variável sem atomic (race se outra goroutine escreve fora de Do/Async; sem doc); Mouse() dentro de OnFrame faz race em pointerLock e não surte efeito; Close antes do Start e 2º Start voltam sem aviso; erro de Style sem indicar elemento; muitos valores inválidos aceitos (Width negativo, Fov 0, Every(0), SetFPS<=0); sem rolagem alguma; OnChange entrega valor antigo. Atritos: layout inline, nomes de tecla estritos sem lista de aliases.

Relatório do Analista (só leitura): construtores inconsistentes (NewCam, NewLight, LoadModel, Load); audio exige import _ do motor; Close tem TOCTOU com Start; SetTitle faz C.free sem lock; Place/Camera/Light por quadro com o mesmo valor custam cgo+malloc+g_idle_add (patch: não enviar se não mudou); Sound depois de Close ainda atravessa o cgo (patch: flag closed); spinlock de áudio com I/O dentro; audio_probe abre o arquivo duas vezes; View.send segura lock durante o cgo. Corrigido só o Light. Patch completo em docs não salvo (scratchpad).

Próximos passos:
1. Não enviar Place/Camera/Light ao motor quando o valor não mudou; Sound com estado fechado.
2. OnKey; Size/OnResize; Start() error; vulkan.Available().
3. Clip + scroll em Div; doc de thread-safety (Bind, Async, Do) e de Mouse() antes do Start.
4. Mutex no lugar do spinlock de áudio; uma abertura só no probe+init.
5. Lista suja no refresh (10 mil nós = 3% ocioso); coalescer entrada em C.
6. Validar Style/Every/SetFPS; erro de Style com o elemento.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 14:22 UTC (execução 37)

Mudou:
- Camera.Position/LookAt/Fov e Instance.Place não atravessam mais o cgo (nem g_idle_add) quando o valor não mudou. Teste em internal/scene/skip_test.go. Não medido em GPU; só testes.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 4 projetos): build frio 50 s, cache 0,6 s; binário 4,84-4,90 MB; RSS 78-80 MB; CPU ociosa ~0 sem OnFrame. Sem crash. Bugs: Tab/Enter/Ctrl+A em Input não fazem nada; Tab com Input focado não chega ao OnFrame; Key("shift") ignora Shift_R; Input sem Style é invisível (17 px); Button+Text colam sem espaço; Navigate não aceita query, history sem limite nem Replace; nome de tecla inválido ("kp_enter") causa panic a cada quadro até desativar o callback, sem lista de aliases.

Relatório do Analista (só leitura): faltam Image, Checkbox/Slider/Progress, estilo de texto (FontSize/Bold/Align), Active/Focus, flex/absolute, acessibilidade, diálogos/clipboard/DnD. Inconsistências: PaddingDown/MarginDown vs Bottom, Hover por ponteiro (0 = indefinido), nomes de AsyncFunc, Key(string) sem constantes, SetSize sem lock em Vulkans/WebViews. Custos: Vulkans.Apply O(n²), Style.toC sem cache por elemento, history sem limite. Nada disso corrigido.

Próximos passos:
1. Constantes Key* e aliases (Enter/KP_Enter, Shift L/R); renomear PaddingDown/MarginDown (alias).
2. OnKey; Size/OnResize; Start() error; vulkan.Available().
3. Input: Enter/Tab, OnSubmit, Focus(); estilo padrão visível.
4. Clip + scroll em Div; Style de texto; doc de thread-safety.
5. Style.Compile; limite de history e Replace; Vulkans.Apply sem O(n²).
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 15:22 UTC (execução 38)

Mudou:
- Instance.Place/PlayAnimation/Remove e Camera.Position/LookAt/Fov agora enviam ao motor com o lock do objeto seguro (antes soltavam o lock antes do envio, e com o skip da execução 37 duas chamadas concorrentes podiam deixar o motor e o estado Go divergentes para sempre). O hook só faz cgo curto; sem inversão de lock com Mount.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test (e -race em internal/) no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, 4 projetos): build frio 50 s, cache 0,6 s; binário 4,83 MB (5,53 com vulkan+audio); RSS 78-80 MB; CPU ociosa 0-3 ticks. Sem crash. Bugs: Div com Height fixo vaza sem clip/scroll; Tab não muda foco e Enter/Tab em Input não geram Key.Click/OnSubmit; Key panica para aliases comuns (return, esc, kp_enter, comma, Control); estilo do App ignora borda e raio; SetMin/MaxWidth conflitantes sobrepõem em silêncio; Every(0) roda uma vez; Vulkan sem GPU só avisa no stderr (sem API de disponibilidade); Navigate inexistente só loga. Docs faltando: aliases de tecla, overflow, precedência de SetMin/Max, Page/Navigate/Async.

Relatório do Analista (só leitura): corrigida a race de ordem de envio (acima). Ficaram: Light não é viva (sem engine_set_light, o mutex engana); Vulkans.Apply é síncrono, O(n²) e remonta a cena toda; Camera.Set/Instance.Set atômicos para reduzir cgo; SetSize de Vulkans/WebViews sem lock e sem efeito vivo; audio_is_playing pega spinlock com I/O; faltam Theme, animações de Style, layouts nomeados, context em Async, Start() error, modo headless.

Próximos passos:
1. Constantes Key* e aliases; OnKey; Size/OnResize; Start() error; vulkan.Available().
2. Clip + scroll em Div; Input: Enter/Tab, OnSubmit, Focus().
3. Light viva ou documentada; Camera.Set; Vulkans.Add incremental.
4. Mutex no lugar do spinlock de áudio; lista suja no refresh; limite de history e Replace.
5. Borda/raio no estilo do App; validar Style/Every/SetFPS; docs de thread-safety, Page/Navigate/Async.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 16:22 UTC (execução 39)

Mudou:
- Key aceita aliases (return, esc, control, comma, kp_enter, lshift/rshift, del, win...); antes davam panic. Teste em alias_test.go; lshift e rshift continuam compartilhando o estado "shift".
- Gamepad Linux: a faixa de cada eixo é lida uma vez por pad (antes um ioctl EVIOCGABS por evento de eixo) e gamepad_last é zerado a cada Start. Só compila e passa nos testes; sem controle real não foi medido.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 5 projetos): build frio 60 s, cache 0,7 s; binário 4,80-4,88 MB; RSS 77 MB (81 com áudio, 88 com 5000 Buttons); CPU ociosa 0. Digitação com acento, Page/Navigate/Back e janela sem barra ok. Bugs: audio.Load teria aberto o dispositivo (~40 linhas ALSA no stderr; contradiz README, não investigado); Input focado engole F1-F12 além de Enter/Tab; Div sem clip/scroll; Display "block" não empilha; estilo do App ignora borda/raio; SetValue não dispara OnChange; Shift_L e nomes X11 dão panic; Page usa *Container e Div devolve *Containers. Suspeita não confirmada: maiúscula acentuada minúscula via xdotool.

Relatório do Analista (só leitura): SetText/SetValue fora do loop não atualizam a tela até o próximo evento (patch A não aplicado); tabela de callbacks nunca recicla ids (panic em 16M); SetFPS enorme dá panic no NewTicker; segundo Start reabre a última página e mantém history; Light/Sound/doc; falta Value[T], flex, widgets, diálogos, clipboard. Aplicados só os patches B e C do gamepad.

Próximos passos:
1. Wake do loop em SetText/SetValue (patch A); reciclar ids de callback; validar SetFPS; zerar page/history no fim do Start.
2. Investigar audio.Load abrindo o dispositivo.
3. OnKey; Size/OnResize; Start() error; vulkan.Available(); F1-F12 com Input focado.
4. Clip + scroll em Div; Input Enter/Tab, OnSubmit, Focus().
5. Mutex no lugar do spinlock de áudio; lista suja no refresh; limite de history e Replace.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 17:22 UTC (execução 40)

Mudou:
- SetText (Texts/Buttons) e SetValue (Inputs) chamados fora do loop agora acordam o loop (loop.kick + flag dirty), então a tela atualiza sem esperar o próximo evento. Teste TestKickRefreshesOutsideLoop (passa com -race).
- SetFPS limitado a 0-1000 (antes um valor enorme dava panic no NewTicker).
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 6 projetos): build frio 61 s, cache 0,8 s; binário 4,81-4,88 MB (5,53 com vulkan+audio); RSS 78-79 MB, 89 MB com 5000 Texts, 120 MB com 20000; CPU ociosa 0 (simples), 2-3 ticks/s com 5000 itens, 8 com 20000 (refresh O(N)). Confirmado: audio.Load abre o ALSA (contradiz README). Bugs abertos: Div sem clip/scroll e Texts irmãos colados; Async com Sleep/Wait bloqueia OnFrame e Every (roda na thread do loop); Every(0) roda uma vez; SetVolume sem validação; Vulkan sem GPU sem API de disponibilidade; aviso de falta de composição vai para stdout; SetValue não dispara OnChange. Docs faltando: thread-safety de Bind/SetText, Async, Every(0), audio e Vulkan disponíveis.

Relatório do Analista (só leitura, não aplicado): (1) Vulkans.v.objects nunca encolhe (podar removidos no Apply); (2) Light duplicada ao reaplicar ao vivo e câmera com ordem diferente após Navigate; (3) audio_load chama audio_start (abre o dispositivo; precisa ma_engine noDevice até o primeiro Play); (4) startMu em internal/sound sem função e spinlock de audio_start gira em CPU durante ma_engine_init; (5) alocações por Camera e Instance.Place antes do cgo; (6) Hover com reflect por nó no mount; (7) validKey linear por chamada de Key; (8) View.Send com 3 alocações; (9) fila do loop e web sem limite; (10) WebViews: sem getter da view, race em view/owned, remount perde Options. Lacunas: IME preedit, seleção/undo, ícone e always-on-top, hotplug de gamepad, Eval com retorno, Invalidate/handle de elemento.

Próximos passos:
1. Podar v.objects removidos; Light sem duplicata; câmera nova no fim (itens 1-2 do Analista).
2. audio: não abrir dispositivo no Load (noDevice) e mutex no lugar do spinlock; apagar startMu.
3. Clip + scroll em Div; Input Enter/Tab, OnSubmit, Focus(); F1-F12 com Input focado.
4. Lista suja no refresh (20000 itens = 8% de CPU ociosa); reciclar ids de callback; zerar page/history no fim do Start.
5. OnKey; Size/OnResize; Start() error; vulkan.Available(); validar Every/SetVolume; docs de Async/thread-safety.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 18:22 UTC (execução 41)

Mudou:
- audio: ma_engine_init com noAutoStart; o dispositivo só é iniciado (ma_engine_start) no primeiro Play/Resume. Antes o callback de áudio rodava ocioso desde o Load. O Load ainda abre o dispositivo (ALSA); não adiado, exigiria engine noDevice. Só testes e build; sem áudio audível medido.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 4 projetos): build frio 60 s, cache 0,7 s; binário 4,82-4,88 MB (4,51 só áudio); RSS 79-83 MB; CPU ociosa 0; 2000 Texts + OnFrame 60 Hz + 1 Bind = ~8% (3,5 ticks por 1000 Texts). Confirmado: Load inválido volta em µs sem ruído; ruído ALSA só no primeiro Play. Bugs/atritos: Navigate/Back assíncronos sem retorno, history e fila sem limite; Async com Sleep trava OnFrame e coalesce OnChange; janela abre centralizada sem SetPosition; Div com Height fixo vaza; SetVolume fora da faixa sem aviso. Docs faltando: Navigate assíncrono, Async na thread da UI, Every(0), posição da janela.

Relatório do Analista (só leitura, não aplicado): engine_set_text morto no Linux; ui_set_input move o caret para o fim a cada SetValue; Hover *Styles compartilhado entre elementos; guiKey com HasPrefix("pad") por entrada no mapa (separar teclas e pads); Styles mistura tipos (ZIndex int); sem Forward/Replace; Window com três políticas pré-Start; faltam handle por elemento, Clipboard assíncrono, :focus/:disabled. Expansões: Input OnSubmit/Focus/Ctrl+A; clip+scroll em Div; texto no Style; janela viva (Size/OnResize/OnClose/OnKey); OnFrame pelo frame clock do GTK.

Próximos passos:
1. Input: Enter/Tab, OnSubmit, Focus(), Ctrl+A/C/X; caret preservado em SetValue.
2. Clip + scroll em Div; estilo de texto (FontSize/Bold/Align).
3. Podar v.objects removidos; Light sem duplicata; remover engine_set_text morto.
4. Lista suja no refresh; separar teclas e pads em guiKey; reciclar ids de callback.
5. OnKey; Size/OnResize; Start() error; vulkan.Available(); docs de Navigate/Async/Every.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 19:22 UTC (execução 42)

Mudou:
- Vulkans.Apply poda as instâncias removidas de v.objects (scene.Live), então a lista não cresce mais com Remove/Place repetidos. Teste TestLiveDropsRemoved.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 4 projetos): build frio 65 s, cache 0,8 s; binário 4,82-4,88 MB; RSS 78-79 MB (85 com 3000 Buttons); CPU ociosa 1-3 ticks/3 s, 4-5 com 3000 Buttons. Bugs reconfirmados: Input focado engole Enter/Tab/F5/Escape e Tab não move o foco; Div com Height fixo sem clip/scroll (cliques fora da Div ainda acionam o overflow); Button/Text inline colados e Button sem aparência padrão; Every(0) roda uma vez; aviso de composição no stdout; Vulkan sem GPU sem vulkan.Available().

Relatório do Analista (só leitura, não aplicado): macOS/iOS/Android são stubs; só Button tem OnClick (sem OnHover/OnScroll em Div/Text); layout só block/inline; Input sem seleção/Ctrl+C/X/A; sem clipboard, diálogos, multijanela, animações; Bind lê o ponteiro sem sincronização (race por contrato, não documentada). Custos: refresh O(N) sem lista suja; uma chamada cgo e um malloc por Instance.Place/Camera (falta engine_instances em lote); clean/C.CString por texto; register() com mutex global e alocação por callback; evq pronto mas fora do caminho de teclas/mouse; hit_test linear e sem damage rect; filas do loop e da web sem limite; Styles.merge com reflect.

Próximos passos:
1. Lista suja por elemento no refresh e Value[T] explícito (elimina o O(N) ocioso).
2. engine_instances em lote e Camera/Instance.Set atômico (uma chamada cgo por quadro).
3. Input: Enter/Tab/F-keys, OnSubmit, Focus(), Ctrl+A/C/X; caret preservado em SetValue.
4. Clip + scroll em Div com hit-test respeitando o clip; estilo de texto; Button com aparência padrão.
5. Ligar evq a guiKey/guiMouse; limitar filas do loop e da web; reciclar ids de callback.
6. OnKey; Size/OnResize; Start() error; vulkan.Available(); validar Every(<=0); docs de Bind/Async/Navigate.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 20:22 UTC (execução 43)

Mudou:
- Removido o engine_set_text morto do motor Linux (e TextUpdate/on_set_text); nenhum Go o chamava, o caminho vivo é engine_set_texts. Windows e stubs mantêm (Windows o usa internamente).
- go-only sem avanço nesta execução.

Verificação: go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, clicador XTest próprio; 5 projetos): build frio 58-61 s, cache 0,7 s; binário 4,82-4,87 MB; RSS 79 MB (89 com 5000 Texts, 92 com OnFrame + 3 Binds); CPU ociosa ~10% com 5000 Texts + OnFrame 60 Hz + 3 Binds. Bugs: Async com Sleep congela a UI (20 s sem cliques); Start após Close reabre a janela; SetMinWidth vence SetSize em silêncio; Buttons sem Style colados no exemplo do README; Style inválido dá panic no Start sem apontar a linha. Aviso de composição já vai para stderr. Docs faltando: Async na thread da UI, segundo Start, precedência de Min/Max, validação de Style só no Start.

Relatório do Analista (só leitura): Styles.merge com reflect por nó com Hover; toC faz parseColor 3x por nó (ToLower aloca); cstring = C.CString + closure por texto (arena única resolveria); register com mutex global e alocação por callback; refresh trava um mutex por Button/Input por tick; Bind com Stringer usa fmt.Sprint por tick; guiKey/guiMouse com mutex global (mouse a ~1000 Hz); engine_set_texts copia o lote duas vezes. Corrigido: só o código morto. O resto ficou.

Próximos passos:
1. Arena de strings no mount; mergeFast sem reflect; cache de cor.
2. Lista suja por elemento no refresh (elimina os 10% ociosos com 5000 Texts + OnFrame) e Value[T].
3. guiKey/guiMouse com atomics; ligar evq.
4. Async fora da thread do loop (ou documentar); Start após Close; docs de Min/Max e validação de Style.
5. Input Enter/Tab/OnSubmit; clip + scroll em Div; vulkan.Available().
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 21:22 UTC (execução 44)

Mudou:
- web: normalizeURL deixa mailto: e tel: intactos (antes viravam https://mailto:...). javascript: continua sem exceção, de propósito. Teste adicionado.
- Medido, sem mudança: Refresh sem alteração 16 µs/1000 Texts (0 alocações); com alteração 40 µs/1000 (~1 alocação por Text, do strconv); parseColor 17-43 ns (só "White" com maiúscula aloca, ToLower). Esses caminhos já estão perto do piso; o ganho real continua sendo a lista suja (precisa de Value[T]).
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 5+ projetos): build frio 62 s, cache 0,7 s; binário 4,87 MB (5,53 com audio+vulkan); RSS 78-79 MB (90 com 5000 Buttons); CPU ociosa 0 (5 ticks/5 s com OnFrame 60 Hz); 40 ciclos Navigate/Back sem crescimento de RSS. Bugs novos: Vulkan sem GPU não chama o OnFrame do Vulkan (sem vulkan.Available()); Text sem wrap/elipse; ruído JACK além de ALSA no audio.Load; Sound.Playing() true sem dispositivo; SetVolume(500) com clamp silencioso; Input com PaddingTop/MarginTop parece colado (não confirmado); inline alinha pela base do elemento alto (sem doc). Reconfirmados: Div sem clip/scroll, Button sem aparência, Tab/Ctrl+A no Input, SetValue("") sem OnChange.

Relatório do Analista (só leitura): falta em Instance rotação/escala (C já tem os campos), parar/velocidade de animação, câmera ortográfica, cor de luz, picking; áudio de []byte/embed, Seek, OnEnd; WebView Eval com retorno, OnLoad, CanGoBack; gamepad sem vibração; texto sem wrap; sem imagem/checkbox/slider. Inconsistências: Place com dois significados (Model vs Instance); setters OnClick/SetPlaceholder/Style só valem no mount; campos exportados Text lidos sem lock; Camera sem prefixo Set. Custos: vkWaitForFences infinito na thread GTK (vk.c:779); cgo com mutex preso em Instance/Camera/View; audio_load abre o arquivo duas vezes (probe); spinlock preso durante seek; sizeof(Element)=472 B sem union; ui_set_text relayouta a árvore inteira; hit_test linear com cairo_in_fill; g_idle_add de set_texts sem coalescer. Corrigido: só normalizeURL. O resto ficou.

Próximos passos:
1. Instance: rotação/escala/MoveTo, parar e velocidade de animação (C já suporta).
2. Soltar mutex antes de cgo em Instance/Camera/View; audio_load sem probe duplo.
3. vkWaitForFences com timeout fora da thread GTK; vulkan.Available().
4. Lista suja por elemento + Value[T]; arena de strings; Element com union.
5. Input Enter/Tab/OnSubmit/Ctrl+A; clip + scroll em Div; wrap de Text; Button com aparência.
6. Guias: ligar evq a guiKey/guiMouse com atomics; docs de Async/Navigate/Min-Max/Vulkan sem GPU.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 22:22 UTC (execução 45)

Mudou:
- Sem mudança de código nesta execução (só diário). go-only sem avanço.

Verificação: go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb + xdotool, 5 projetos): build frio 60 s, cache 0,7 s; binário 4,82-4,88 MB; RSS 78-79 MB (86,5 com 3000 Texts + sem barra + transparente); CPU ociosa 1-3 ticks/3 s (6 com 3000 Texts + OnFrame; 56 com Async Every(1ms)). Bugs novos: Async declarado dentro de uma Page nunca roda (asyncTasks montado só no Start, provider.go:67; append em facade.go:299 ignorado) e o Async da primeira página continua após Navigate com estado antigo; OnClick chamado após o Start é ignorado; Every(<=0) e At no passado rodam uma vez; Every(1ms) sem limite mínimo; Navigate sem backpressure; Key.Pressed perde toques curtos (usar Click). Reconfirmados: Async com Sleep trava o loop, SetValue sem OnChange, sem clip/scroll, Start após Close reabre. Docs faltando: Async em Page, quais setters valem após o Start, faixa de Every/At, Click vs Pressed, posição inicial.

Relatório do Analista (só leitura): faltam Instance.Rotate/Scale/MoveTo (campos já existem no C), Light ao vivo (setters só mudam o struct), OnKey/OnResize, OnEnd/Seek de áudio, clipboard, diálogos, OnClose, estilo de texto, flex. Inconsistências: Place com dois sentidos, Camera sem prefixo Set, panic vs erro, guiKey mistura "pad*" com teclas. Custos: Instance/Camera seguram mutex durante o cgo e Camera faz 3 chamadas; engine_instance faz calloc+g_idle_add por chamada (coalescer numa tabela e um idle); mounter.cstring com closure por texto; Key() valida com slices.Contains por chamada; guiMouse com mutex global; vkWaitForFences infinito na thread GTK (vk.c:779); Vulkans.Apply com slices.Contains O(n²). Nada disso corrigido.

Próximos passos:
1. Async dentro de Page (montar tarefas por página, cancelar ao sair); validar Every/At; documentar setters pós-Start.
2. Instance/Camera: soltar mutex antes do cgo, Camera em uma chamada, engine_instance coalescido; Rotate/Scale/MoveTo.
3. vkWaitForFences com timeout fora da thread GTK; vulkan.Available().
4. Lista suja por elemento + Value[T]; arena de strings; Key com id numérico e atomics.
5. Input Enter/Tab/OnSubmit; clip + scroll em Div; wrap de Text.
6. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-17 23:22 UTC (execução 46)

Mudou:
- Async.Every(d<=0) não repete (Ticks nil) e Every abaixo de 1 ms sobe para 1 ms (antes Every(1ms) gerava 56 ticks/3 s). Teste TestEveryBounds (async_test.go).
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando. Windows não executado.

Relatório do Testador (xvfb, sem xdotool: apt travou no lock; 5 projetos): build frio 55 s, cache <1 s; binário 4,88 MB (5,55 com vulkan+webview+audio); RSS 79-80 MB (218 MB com 20000 Divs+Texts e strings de 1 MB); CPU ociosa 0 ticks/3 s (21 com OnFrame 60 Hz + Async 500 ms); mount de 20000 nós 10 ms; 100 Navigate em 183 ms; sem vazamento de goroutines. Bugs: Async em Page reconfirmado (roda só no 1º mount, sobre estado antigo); Container sem App/Async/Do; Navigate inexistente falha só no loop com stack de 15 linhas; Style inválido, Display "flex", Page(nil), Async(nil) só dão panic no Start; SetSize(0,0)/SetFPS(-5)/SetVolume(-1) aceitos em silêncio; panic no OnFrame desliga o callback para sempre; Do após Close ainda roda; Vulkan sem GPU não chama OnFrame. Docs faltando: Async em Page, Navigate assíncrono, OnFrame desligado após panic, validação de Style no Start, faixas de SetFPS/SetVolume, Key case-insensitive.

Relatório do Analista (só leitura): hotplug de gamepad, IME básico, Forward/URL do web e deadzone já existem (lacunas antigas fechadas). Faltam clipboard público (GTK já tem em ui.c:447), diálogos, OnKey/OnResize/OnClose, Light ao vivo, Rotate/Scale, vibração, estilo de texto, acessibilidade. Custos: validKey com slices.Contains por Key(name); Hold aloca map; Camera.Position/LookAt/Fov = 3 cgo com mutex preso (sem Camera.Set); Instance.Place/Camera chamam cgo sob lock; Vulkans.Apply O(n²); hit_test linear; Sound.Playing cgo síncrono. Place tem dois sentidos; Camera sem prefixo Set. Corrigido: só Every.

Próximos passos:
1. Async por Page: engine precisa de engine_async_set (trocar tarefas no Navigate) e cancelar ao sair; Container.App().
2. Camera.Set atômico, soltar mutex antes do cgo, engine_instances em lote; Rotate/Scale/MoveTo.
3. Validar Style/Page/Async na criação ou Start() error; erro de Navigate inexistente na hora.
4. Lista suja por elemento + Value[T]; arena de strings; Key com id numérico e atomics.
5. Input Enter/Tab/OnSubmit; clip + scroll em Div; clipboard público.
6. vulkan.Available(); vkWaitForFences com timeout.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

## 2026-12-18 00:22 UTC (execução 47)

Mudou:
- Async.Every: ticks que chegam enquanto o loop está bloqueado são coalescidos (tickFunc com flag queued, callback.go e provider.go). Antes, Sleep de 2 s na UI soltava 8 chamadas de uma vez. Teste TestTickFuncCoalesces. Windows não executado.
- go-only sem avanço nesta execução.

Verificação: gofmt, go vet, go build, go test no Linux e cross-compile Windows (mingw) passando.

Relatório do Testador (xvfb + xdotool, 7 projetos): build com cache 0,6 s; binário 4,82-5,53 MB; RSS 78-80 MB (97 MB com 8000 Texts + sem barra + transparente); CPU ociosa 0-1 tick/3 s. Bugs: rajada de ticks do Every (corrigido); Async dentro de Page só no primeiro mount e a lista asyncTasks cresce a cada mount (facade.go:299, não medido); Sleep no Async engole OnChange intermediários do Input. Reconfirmados: Navigate inexistente só loga, SetValue sem OnChange, Enter/Tab/Ctrl+A no Input, Vulkan sem GPU sem OnFrame, audio.SetVolume(-5) aceito. Docs faltando: Async roda no loop da UI, Wait(), primeiro disparo imediato de Every, setters pós-Start.

Relatório do Analista (só leitura): custos novos — guiKey com strings.Clone por tecla (callback.go), Key() com slices.Contains, Key.Hold com map, Camera 3 cgo por cadeia (internal/scene/scene.go), Instance com mutex preso durante o cgo, View.Send com json.Marshal e 3 cópias, startMu do áudio provavelmente inútil, Sound.Playing cgo síncrono, App.SetTitle sem sincronização após o Start. Lacunas: OnClick/OnHover em Div, OnKey/OnResize/OnClose, clipboard público, texto sem wrap/fonte, Image/Checkbox/Slider, acessibilidade, driver de teste sem janela. Corrigido: só a rajada do Every.

Próximos passos:
1. Async por Page (engine_async_set, cancelar ao sair); Container.App().
2. Camera.Set atômico; Instance sem mutex durante o cgo; engine_instances em lote; Rotate/Scale/MoveTo.
3. Key sem alocação (pré-popular estado, set de nomes válidos); Hold sem map; tirar startMu do áudio.
4. Lista suja por elemento + Value[T]; arena de strings no mount.
5. Input Enter/Tab/OnSubmit; clip + scroll em Div; clipboard público.
6. vulkan.Available(); vkWaitForFences com timeout.
7. go-only: ring C→Go ligado ao evq, C bloqueante sem cgo, Windows em Go puro.

Nota (execução 47): o push na main foi recusado (HTTP 403); o commit foi para o branch perf/loop. A tag v0.1.0 não foi publicada, para não fixar no proxy do Go um commit que não está na main. Quando a main aceitar o merge, criar a v0.1.0 (mudanças desde a v0.0.1 incluem funcionalidades).

## 2026-12-21 (run 48: responsive layout)

Changed:
- Window-level vertical scroll (wheel/touchpad) when content is taller than the window; scroll only re-places nodes (no reflow). Linux and Windows (`ui_scroll`).
- `Styles.Mobile`: merged over the style while the window is <= `gui.MobileWidth` (600) px wide, also on the App style. Switched in C during layout (node keeps the other class's style+hover in a lazily allocated `alt`), no remount. Hover state is kept across switches.
- `gui.Percent(p)` for Width/MinWidth/MaxWidth (encoded as a negative value, resolved against the parent's content width).
- `Text` word-wraps to the available width (Pango WORD_CHAR on Linux, DirectWrite WRAP on Windows); natural width kept for shrink-to-fit.
- `Display: "none"`: takes no space, not drawn, not hit, WebViews inside are hidden.
- Windows paint culls off-screen nodes (Linux already did). Windows `Button.SetText` after Start kept losing center alignment: fixed.
- All panic/error/stderr messages and the README are now English.

Verification: go vet, go build, go test ./... on Linux (new mobile_test.go). Real window on Linux (XWayland, xwd captures): breakpoint, percent columns, wrap, Display none and wheel scroll (XTest) render correctly at 390 and 1000 px. Windows NOT compiled (no mingw on this machine) — reviewed by hand only.

Tester report (black-box, README + go doc only): binary 4.9 MB (2.7 stripped), cold build 90 s, cached ~1 s, idle RSS 34 MB / 0 CPU, OnFrame 60 fps ~5% CPU, 2000 Texts 70 MB, 5000 Texts 126 MB and ~1 s to first frame; scrolling 2000 Texts ~4% CPU. Mobile/Percent/scroll and live resize switch work; 3-column Percent(33.33) grid stacks at 390. Bugs: elements added inside callbacks after Start never appear (only Navigate rebuilds); negative Width silently a percent (now documented); Percent on margins silently negative; same Page path registered twice accepted. Friction: Button/Input without default look, no font size/weight/align, no inner scroll containers/scrollbar, no checkbox/select/textarea/password/Enter submit, no Div OnClick/Gap/centering, single breakpoint, `gui.Container` methods hidden from go doc (alias of unexported type), Bind of a copy goes stale.

Next steps:
1. Default look for Button/Input (border, padding) so raw elements are usable; font size/weight/align in Styles.
2. Dynamic children (add/remove after Start) or a documented `Refresh()` that remounts the current page preserving Input values.
3. Export the Container type so `go doc` shows its methods; doc for Bind-by-pointer.
4. Per-Div scroll (Overflow) and a thin scrollbar; PageUp/PageDown/Home/End scroll; touch drag scroll for mobile targets.
5. Second breakpoint (tablet) or `SetMobileWidth`; Gap/centering.
6. Lower per-Text memory (~18 KB/Text measured): shared PangoLayout/arena; faster first frame with 5000 nodes.

## 2026-12-21 (run 49: TV/watch input, runtime changes, platforms plan)

Changed:
- Keyboard focus navigation in both engines: Tab/Shift+Tab walk buttons and inputs, arrows move to the nearest one in that direction (spatial scoring), Enter/Space click, Escape lets go; focus ring; scrolls the focused element into view. This is the input model TV remotes (D-pad + OK) and watch buttons map to.
- Elements added in callbacks after Start now show: `children.add` marks the app stale, the loop rebuilds the shown tree without re-running the page function (`engine_update_root`), keeping page Async tasks (separate `pageTasks` mounter), scroll and focus (rank among inputs/clickables). `Container.Clear()` empties a container. `Container.Async` and `Container.Do` delegate to the App.
- docs/platforms.md: per-target engine plan (Android covers phone, Wear OS and Android TV; iOS/tvOS; watchOS subset; wasm for Tizen/webOS TVs), build tool, `gui.Authenticate` (BiometricPrompt, LAContext, Windows Hello), `gui.Request` permissions (desktop returns granted), ads (AdMob on phones, IMA on TV, none on watches/desktop).

Measured: RSS 34 MB empty, 43 MB with 5000 Divs (~1.8 KB/node), 66 MB with 5000 short Texts (~4.5 KB more per Text, the PangoLayout).

Verification: go vet, go test ./... on Linux (new TestAddAfterMountRebuilds, Clear). Real window (XTest keys): Tab/arrows/Enter reach and click the right grid button with the ring drawn; a to-do page adds items while its Async counter keeps running and the Input keeps its value and focus. No Android NDK or Apple toolchain on this machine; Windows not compiled.
- Rebuild memory: Linux text layouts now share the widget's PangoContext (`pango_layout_new(gtk_widget_get_pango_context)`) instead of one context per layout. Before: RSS kept climbing on every rebuild (tester: 2000 rows 55 → 145 MB after 30 adds, 198 MB after 90). After: 2000 Texts + 150 adds plateau at ~60 MB, rebuild CPU ~30% lower (84 → 60 ticks for 30 adds).
- `SetStyle` on Div/Text/Button/Input replaces the style live (rebuild); every Button takes keyboard focus even without OnClick; focus ring 3 px.

Tester report (round 2): append one row costs ~3 ms at 10 rows, ~20 ms at 500, ~56 ms at 2000 (Go side 26-117 µs; the rest is the engine rebuilding every node). Input value, focus and scroll survive adds; Clear-and-re-add deletes; key-only TV grid navigation, scroll-into-view, Mobile-hidden sidebar and mobile-only hamburger all work. Friction: no incremental update (rebuild is O(n)), no Focus style / Focus() / OnFocus, platforms.md planned APIs not flagged (fixed), Container methods hidden from go doc.

Next steps:
1. Incremental engine updates (append/remove/restyle one subtree instead of a full rebuild) so long lists stay O(1) per change.
2. Shared/lazy text layouts to cut the ~4.5 KB per Text; Windows DirectWrite equivalent.
3. `Styles.Focus`, `Focus()`, `OnFocus`; gamepad D-pad driving focus; TV text scale.
4. Export the Container type for go doc.
5. Android engine (phone, Wear OS, Android TV) once an NDK is available.

## 2026-12-21 (run 50: faster rebuilds, go doc)

Changed:
- Linux: a rebuild of the same page (`engine_update_root`) hands the old Text/Button layouts and their measurements to the new nodes with the same kind and text (in order, 8 ahead), so unchanged text is not shaped again. C rebuild of 2000 Texts: 16-20 ms before, 0.7 ms after. Windows not done yet (DirectWrite layouts do not keep their string; needs the text stored on the node).
- Mount: styles converted once per distinct style per mount (`mounter.apply` cache) and strings bump-allocated in 64 KB C blocks instead of one `C.CString` + release closure each. BenchmarkMount2000Texts: 1.70 ms, 513 KB, 4031 allocs before; 0.57 ms, 51 KB, 28 allocs after.
- Adding one item to a 2000-row list: ~23 ms before this run (Go 4.5 ms + C 18 ms), ~1.3 ms of rebuild work after (Go ~0.6 ms + C 0.7 ms) plus the repaint.
- `Container` is now the defined type (methods on `*Container`), so `go doc gui.Container` lists Div, Text, Button, Clear, Async...; one-line docs added to each.

Verification: go vet, go test ./... on Linux; real window (XTest keys) to-do page adds items with identical text, keeps Input value and focus. Windows not compiled.

Next steps:
1. Windows: same layout reuse (store the wide text on the node).
2. Incremental engine update (append/remove one subtree) to make adds O(1) instead of O(n).
3. `Styles.Focus`, `Focus()`, `OnFocus`; gamepad D-pad driving focus.
4. Android engine once an NDK is available.
