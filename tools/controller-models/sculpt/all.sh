#!/bin/zsh
cd "$(dirname "$0")/.."; mkdir -p out ref
clang++ -std=c++20 -fobjc-arc -O3 -ffast-math -o sculpt/sculpt sculpt/main.mm -framework Foundation -framework CoreText -framework ImageIO -framework CoreGraphics -lz 2>&1 | /usr/bin/grep -A3 'error' | head -30
[[ $# -eq 0 ]] && set -- quest3 questpro quest2 rifts rift index
for n in "$@"; do
  ./sculpt/build.sh $n 66000 | /usr/bin/grep -E 'nothing|v '
done
