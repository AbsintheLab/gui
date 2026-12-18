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
