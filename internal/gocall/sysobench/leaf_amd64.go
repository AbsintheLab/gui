//go:build amd64 && linux

package sysobench

func cadd(a, b int) int
func cfill(p *uint32, n int, v uint32)

func sysadd(a, b int) (r int)
