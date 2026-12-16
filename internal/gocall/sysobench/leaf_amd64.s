#include "textflag.h"

TEXT ·cadd(SB), NOSPLIT, $256-24
	MOVQ a+0(FP), DI
	MOVQ b+8(FP), SI
	MOVQ SP, R12
	ANDQ $~15, SP
	CALL add(SB)
	MOVQ R12, SP
	MOVQ AX, ret+16(FP)
	RET

TEXT ·cfill(SB), NOSPLIT, $256-20
	MOVQ p+0(FP), DI
	MOVQ n+8(FP), SI
	MOVL v+16(FP), DX
	MOVQ SP, R12
	ANDQ $~15, SP
	CALL fill(SB)
	MOVQ R12, SP
	RET

TEXT ·sysadd(SB), $32-24
	LEAQ a+0(FP), AX
	MOVQ $sysadd(SB), BX
	MOVQ BX, 0(SP)
	MOVQ AX, 8(SP)
	CALL runtime·asmcgocall(SB)
	RET
