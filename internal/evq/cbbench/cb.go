package cbbench

/*
#include <stdint.h>
extern void cbEvent(uint32_t kind, uint64_t id, float a, float b);
static void fire(int n) { for (int i = 0; i < n; i++) cbEvent(2, 1, 2, 3); }
*/
import "C"

var Sum uint64

//export cbEvent
func cbEvent(kind C.uint32_t, id C.uint64_t, a, b C.float) { Sum += uint64(id) }

func Fire(n int) { C.fire(C.int(n)) }
