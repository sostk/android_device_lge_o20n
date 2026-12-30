#!/bin/bash
# Start Android on the TV from a PC in the same network. The TV runs webOS, is rooted with SSH on, and has the USB drive plugged in.
#   ./run-from-pc.sh <TV address> [no-dolby] [skip-setup] [enforcing] [minutes=N] [check]        options: see run.sh
# KEY=<file> for another SSH key.
set -u; TV=${1:-}; [[ $TV =~ ^[A-Za-z0-9][A-Za-z0-9.-]*$ ]] || { sed -n 2,4p "$0"; exit 1; }; shift
for a in "$@"; do [[ $a =~ ^(no-dolby|skip-setup|check|minutes=[1-9][0-9]{0,3})$ ]] || { echo "wrong: $a"; exit 1; }; done
if [[ " $* " != *" check "* ]]; then
  read -rp "Android only starts with somebody next to the TV. Is somebody there? (yes) " a; [ "$a" = yes ] || { echo "nothing was started"; exit 1; }
fi
ssh ${KEY:+-i "$KEY"} -o ConnectTimeout=8 -o ServerAliveInterval=3 -o ServerAliveCountMax=3 "root@$TV" \
  "for d in /tmp/usb/*/*; do [ -f \$d/start-android.sh ] && [ -f \$d/run.sh ] && exec sh \$d/run.sh $*; done; echo 'no Android drive found on the TV'; exit 3" < /dev/null
r=$?
[[ " $* " == *" check "* ]] && exit $r
# the connection breaks off when webOS ends (255)
case $r in 0|255) echo "If it said \"starting\": Android needs about 75 seconds. Nothing on the screen after 3 minutes: pull the TV's plug for 10 seconds, webOS comes back.";; *) echo "not started ($r)"; exit $r;; esac
