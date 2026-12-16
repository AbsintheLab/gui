# Caminho só com Go

Direções, em ordem de custo/benefício:
1. Windows: camada de plataforma em Go puro com syscall.SyscallN e NewLazyDLL. Sem gcc.
2. Callbacks C→Go por fila plana em memória compartilhada (engine_wait uma vez, lê o lote), removendo //export.
3. Motor C folha (rasterização, layout) pré-compilado em .syso por GOOS/GOARCH, chamado por trampolins em assembly Go.
4. Linux: X11/Wayland direto em Go por socket com MIT-SHM/wl_shm e rasterização em software; cgo como fallback.

## Medidas

Referência do cgo atual: janela vazia RSS ~78 MB, binário ~4,8 MB, ~2,3 KB por elemento.

Chamada Go→C (internal/gocall, amd64, `go test -bench . -benchmem ./internal/gocall/...`):
- cgo, função C trivial: 53,5 ns/chamada, 0 alocações.
- trampolim assembly Go (função folha trivial, pilha da goroutine): 1,5 ns/chamada, 0 alocações.

Limites do PoC: o assembly aqui só soma dois inteiros; um trampolim real para C em .syso soma salto, alinhamento de pilha e frame declarado (poucos ns). Pacote com cgo não pode ter .s, por isso são dois subpacotes (cgobench, asmbench).

Trampolim real (internal/gocall/sysobench, linux/amd64, CGO_ENABLED=0): C freestanding (c/leaf.c, script c/build.sh) compilado para leaf_linux_amd64.syso, linkado pelo linker interno e chamado de assembly Go na pilha da goroutine (frame de 256 B declarado, SP alinhado em 16, R12 guarda o SP). Medido: função add 2,1 ns/chamada; fill de 1024 uint32 = 192 ns (~0,19 ns/elemento), 0 alocações. Funciona também com cgo ligado. Limite: o C folha usa só a pilha declarada no TEXT; C que chama o SO precisa de runtime.cgocall/pilha do sistema (não testado).

Pilha do sistema (execução 13, linux/amd64, CGO_ENABLED=0): assembly Go chama `runtime·asmcgocall(SB)` direto (referência de assembly, sem linkname) com uma função C do .syso (sysadd, struct de args). Funciona e mede 5,7 ns/chamada, 0 alocações (vs 1,7 ns na pilha da goroutine e 53 ns do cgo). Limite: asmcgocall não faz entersyscall; serve para C curto e sem bloqueio. C que bloqueia (engine_wait) precisa de runtime.cgocall, que lança "cgocall unavailable" sem iscgo; não resolvido.

Fila plana de eventos (execução 18, internal/evq, linux/amd64): Push+Drain de registros de 20 bytes em buffer Go = 7,5 ns/evento, 0 alocações. Callback C→Go via //export (internal/evq/cbbench, dentro de uma única chamada cgo, então é o melhor caso) = 73,8 ns/evento, sem contar o lock+map de lookup. ~10x mais barato e sem exigir cgo. Limite: falta a parte C que escreve na memória compartilhada de outra thread (ring SPSC) e o engine_wait bloqueante.

## Próximos passos
1. C que bloqueia sem cgo (cgocall exige iscgo); C que chama o SO (libc) no .syso freestanding; .syso windows/amd64 e arm64.
2. Protótipo de fila plana de eventos (substitui guiInvoke/guiKey/guiMouse).
3. Windows em Go puro (janela vazia com SyscallN) e medir RSS.
