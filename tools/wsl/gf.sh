# gf.sh: the GPU frames against the recorded software ones, all recordings and layouts at once
F=~/dos-mister/src/frames; O=~/dos-mister/gf; mkdir -p $O; cd $O
rm -f $O/*/*.ppm
for n in ${NAMES:-street demo}; do for l in ${LAYOUTS:-1x big}; do
  mkdir -p $O/$n-$l; (DOS_LAYOUT=$l timeout 200 ~/dos-mister/gpuframe-x64 $F/$n.dosf $O/$n-$l > $O/$n-$l.txt 2>&1; echo "exit $?" >> $O/$n-$l.txt) &
done; done; wait
for f in $O/*.txt; do echo "== $f"; tail -8 $f; done
