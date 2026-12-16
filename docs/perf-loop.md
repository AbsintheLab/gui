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
