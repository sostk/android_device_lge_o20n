#!/bin/sh
# Start Android on the TV with the usual options. As root on the TV, with somebody next to it:
#   sh run.sh [no-dolby] [skip-setup] [enforcing] [minutes=N] [check]
# no-dolby     HDMI devices don't get to know that the TV can do Dolby Vision
# skip-setup   without Android's first setup, straight to the home screen
# enforcing    SELinux really forbids what the rules don't allow. If Android doesn't get to the home screen, start it again without
# minutes=N    back to webOS by itself after N minutes, also if Android hangs
# check        only look if everything is there, start nothing
# webOS ends here like in a restart. Back to webOS: restart from Android's power menu, or pull the TV's plug for 10 seconds.
cd "$(dirname "$0")" || exit 1
# DEMOD_Init: without the antenna's driver, or HDMI doesn't work
O="panic=5 loglevel=4 rcupdate.rcu_cpu_stall_timeout=4 lg1k.kdrv_skip=DEMOD_Init"; D=1; C=
[ -f options ] && O="$O $(head -1 options)"      # what this build needs, comes with it
for a in "$@"; do case "$a" in
  no-dolby) D=0;;
  enforcing) SE=enforcing; export SE; rm -f logs/enforcing.try;;
  skip-setup) O="$O androidboot.o20n.skip_setup=1";;
  minutes=*) n=${a#*=}; case "$n" in ''|*[!0-9]*|0*|?????*) echo "wrong: $a"; exit 1;; esac
    O="$O androidboot.o20n.limit=$((n * 60)) c1_boot.limit_s=$((n * 60 + 75))";;
  check) C=1;;
  *) sed -n 2,9p run.sh; exit 1;; esac; done
EXTRA="$O androidboot.o20n.dolby_vision=$D"; export EXTRA
[ -z "$C" ] || { sh start-android.sh check; exit; }
sh start-android.sh load && exec sh start-android.sh go AT-THE-TV
