#!/bin/sh
# Regenerates the SPIR-V headers. Needs glslangValidator (Debian/Ubuntu: glslang-tools).
set -e
cd "$(dirname "$0")"
glslangValidator -V model.vert --vn model_vert -o model_vert.h
glslangValidator -V model.frag --vn model_frag -o model_frag.h
