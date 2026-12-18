#include <stdint.h>
void fill(uint32_t *p, long n, uint32_t v) {
	for (long i = 0; i < n; i++) p[i] = v;
}
long add(long a, long b) { return a + b; }
struct addargs { long a, b, r; };
void sysadd(struct addargs *x) { x->r = x->a + x->b; }
