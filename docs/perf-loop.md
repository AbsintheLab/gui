# Diário de desempenho

## 2026-12-16 02:23 UTC (execução 1)

Mudou:
- loop.refresh roda uma vez por lote de callbacks, não após cada função (menos varreduras de Texts por rajada de eventos).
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
