#!/bin/zsh
# build.sh MODEL TRIANGLES: model, reduce, pack, and draw it as ref/<model>-mine.png
cd "$(dirname "$0")/.."; mkdir -p out ref
./sculpt/sculpt $1 mesh out/sc-$1.bin 2>&1 | tail -20 && CAP=1 EDGE=.0045 ./reduce out/sc-$1.bin out/sc-$1-r.bin $2 2>&1 | tail -1 && ./sculpt/sculpt $1 pack out/sc-$1-r.bin out $1 out/sc-$1-s.bin out/sc-$1.png && ./view out/sc-$1-s.bin ref/$1-mine.png out/sc-$1.png
