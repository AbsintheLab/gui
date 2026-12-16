# Caminho só com Go

Estado: nada implementado ainda (execução 1 só registrou o plano).

Direções, em ordem de custo/benefício:
1. Windows: camada de plataforma em Go puro com syscall.SyscallN e NewLazyDLL. Sem gcc.
2. Callbacks C→Go por fila plana em memória compartilhada (engine_wait uma vez, lê o lote), removendo //export.
3. Motor C folha (rasterização, layout) pré-compilado em .syso por GOOS/GOARCH, chamado por trampolins em assembly Go.
4. Linux: X11/Wayland direto em Go por socket com MIT-SHM/wl_shm e rasterização em software; cgo como fallback.

Medidas de referência (cgo atual, execução 1): janela vazia RSS ~78 MB, binário ~4,8 MB, ~2,3 KB por elemento.
Próxima prova de conceito: medir ns por chamada cgo vs trampolim assembly em internal/.
