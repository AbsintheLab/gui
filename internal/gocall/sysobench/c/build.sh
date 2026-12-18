#!/bin/sh
cd "$(dirname "$0")"
gcc -O2 -ffreestanding -fno-stack-protector -fno-pic -fno-asynchronous-unwind-tables -mno-red-zone -c leaf.c -o ../leaf_linux_amd64.syso
