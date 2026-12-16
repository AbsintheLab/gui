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

## Próximos passos
1. Trampolim pela pilha do sistema (runtime.cgocall via linkname) para C que chama o SO; .syso windows/amd64 e arm64.
2. Protótipo de fila plana de eventos (substitui guiInvoke/guiKey/guiMouse).
3. Windows em Go puro (janela vazia com SyscallN) e medir RSS.
