#!/bin/bash
# A stand-in for apt's progress bar, for live_reflow_test.py: drawn the way apt draws it (apt-pkg/install-progress.cc),
# on the bottom row kept out of the scroll region, in full width between save and restore cursor, and again after each
# resize, without clearing the bars drawn before. Through Windows' own pseudoconsole those were joined and re-wrapped
# into bars across the screen. Ctrl+C ends it.
draw() {
  read -r rows cols < <(stty size)
  printf '\n\0337\033[0;%dr\0338\033[1A' $((rows - 1))
  w=$((cols - 20)); f=$((w * 78 / 100))
  bar=$(printf '%*s' "$f" '' | tr ' ' '#')$(printf '%*s' $((w - f)) '' | tr ' ' '.')
  printf '\0337\033[%d;0f\033[42m\033[30mProgress: [ 78%%]\033[49m\033[39m [%s] \0338' "$rows" "$bar"
}
trap draw WINCH
# As apt does when it finishes: the scroll region back to the whole screen and the bar cleared.
trap 'read -r rows cols < <(stty size); printf "\0337\033[r\033[%d;0f\033[J\0338" "$rows"; exit' INT
for i in $(seq 1 60); do echo "Unpacking package $i ..."; done
draw
while true; do sleep 0.2; done
