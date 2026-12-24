#!/usr/bin/env bash
# gate.sh TAG [BASE]: is the build's output the same as BASE's? For every speed change, before it is committed.
# Plays GATE_ROOMS a minute each and STORY from no save, all at once, unpaced on a fixed clock, and sums what the GPU
# is given for each frame (picture) and every sample (sound). With BASE it compares, and exits 1 on a difference.
# The same build doesn't always give the same run: the last frame may be missing (ignored here), and now and then a
# whole run differs. So what differs is run again, up to twice, and only a difference that stays counts.
# BASE itself can be such a run: make it twice under two tags and see that they agree.
. "$(dirname "$0")/lib.sh"
TAG=${1:?tag}; BASE=${2:-}; D=/tmp/gate; docker exec "$CONTAINER" mkdir -p $D
P=$(room_presses 3600)
one() { # NAME: a room as a_b_c, or story
  local n=$1 f=3660 s=$SAVE p=$P e="$ROOM_VAR=${1//_/:}$ROOM_TAIL"
  [ "$n" = story ] && { f=$STORY_FRAMES s= p=$STORY e=DOS_STORY=1; }
  docker exec "$CONTAINER" rm -f "$D/$TAG-$n.sum" "$D/$TAG-$n.raw"
  host_run "$D/run-$TAG-$n" "$f" 900 "$s" "$p" $SOFT DOS_NSP_FAKE_DISPLAY=gpu DOS_GPU_SUM="$D/$TAG-$n.sum" \
    NITROSDK_PC_AUDIO_DUMP="$D/$TAG-$n.raw" "$e"
}
check() { # NAME: 0 same or no BASE, 1 differs, 2 no output
  docker exec "$CONTAINER" bash -c '
    d=$1 t=$2 b=$3 n=$4; cd $d
    [ -s $t-$n.sum ] && [ -s $t-$n.raw ] || { echo "$n: NO OUTPUT (status $(cat run-$t-$n/status))"; tail -3 run-$t-$n/run.txt; exit 2; }
    l=$(wc -l < $t-$n.sum)
    line="$n: $l frames, picture $(md5sum < $t-$n.sum | cut -c1-8), sound $(md5sum < $t-$n.raw | cut -c1-8)"
    [ -z "$b" ] && { echo "$line"; exit 0; }
    [ -s $b-$n.sum ] || { echo "$n: no $b to compare with"; exit 2; }
    bl=$(wc -l < $b-$n.sum); m=$((l < bl ? l : bl)); p=same s=same
    [ $((l > bl ? l - bl : bl - l)) -le 2 ] && cmp -s <(head -n $m $t-$n.sum) <(head -n $m $b-$n.sum) || p=DIFFERS
    x=$(stat -c %s $t-$n.raw) y=$(stat -c %s $b-$n.raw); k=$((x < y ? x : y))
    [ $((x > y ? x - y : y - x)) -le 65536 ] && cmp -s -n $k $t-$n.raw $b-$n.raw || s=DIFFERS
    [ $p$s = samesame ] && { echo "$line  same as $b"; exit 0; }
    echo "$line  against $b: picture $p, sound $s"; exit 1' _ $D "$TAG" "$BASE" "$1"
}
LEFT="${GATE_ROOMS//:/_} ${STORY:+story}"
for try in 1 2 3; do
  for n in $LEFT; do one "$n" & done; wait
  AGAIN=; for n in $LEFT; do check "$n" || AGAIN+=" $n"; done
  [ -z "$AGAIN" ] && { echo "gate: ok"; exit 0; }
  LEFT=$AGAIN; [ $try -lt 3 ] && echo "gate: again:$LEFT"
done
echo "gate: FAILED:$LEFT"; exit 1
