#!/vendor/bin/sh
# debug builds only: keep the logs of the last 3 starts on the USB drive's FAT partition, readable on any computer.
# With androidboot.o20n.shots=1 also pictures: shot-*.png is what Android draws, screen-*.gz the TV's real picture memory.
# Never "sync" here: that waits for all of Android's data too, for minutes on a slow drive.
L=/mnt/vendor/boot/logs; mkdir -p $L
rm -rf $L/start-3; mv $L/start-2 $L/start-3; mv $L/start-1 $L/start-2; mkdir $L/start-1; cd $L/start-1 || exit 1
# the home screen came with SELinux enforcing: the next start may do that again, see usb/start-android.sh
[ -e $L/enforcing.try ] && [ "$(getprop ro.boot.selinux)" = enforcing ] && (
  while [ "$(getprop sys.boot_completed)" != 1 ]; do sleep 2; done; rm $L/enforcing.try; fsync $L ) &
up() { read u rest < /proc/uptime; echo ${u%%.*}; }
# how long to wait: $1 seconds in the first 3 minutes, then $2. Each write makes the reads of the apps wait, on a USB stick sometimes for seconds
pause() { [ $(up) -lt 180 ] && echo $1 || echo $2; }
keep() { fsync $1.new && mv $1.new $1 && fsync $1; }   # the old one stays until the new one is complete
(while true; do /system/bin/logcat -b all -v threadtime -f android.txt -r 8192 -n 3; sleep 1; done) &
(while true; do for f in android.txt*; do fsync $f; done; sleep $(pause 2 15); done) &
[ "$(getprop ro.boot.o20n.shots)" = 1 ] && (
  n=0; while [ $n -lt 60 ]; do
    t=$(up); /system/bin/screencap -p shot.new 2>> shots.txt && [ -s shot.new ] && fsync shot.new && mv shot.new shot-$t.png && fsync shot-$t.png
    if [ $((n % 3)) = 0 ]; then gzip -1 < /dev/graphics/fb0 > screen.new 2>> shots.txt; fsync screen.new; mv screen.new screen-$t.gz; fsync screen-$t.gz; cat /proc/lg/fbdev/status > screen-$t.txt 2>/dev/null; fi
    echo "picture $n at $t s, done at $(up) s" >> shots.txt; fsync shots.txt; n=$((n + 1)); sleep 10
  done ) &
# androidboot.o20n.measure=1: which threads are busy, and the GPU's scheduler with 10 instead of 100 ms from second 48 on
[ "$(getprop ro.boot.o20n.measure)" = 1 ] && (
  P=/sys/devices/platform/mali.0/js_scheduling_period; say() { echo "== $(up) s: $*" >> measure.txt; }
  while [ $(up) -lt 37 ]; do sleep 1; done; say "GPU scheduler $(cat $P)"; top -H -b -n 2 -d 5 -m 14 >> measure.txt 2>&1; fsync measure.txt
  while [ $(up) -lt 48 ]; do sleep 1; done; echo 10 > $P 2>> measure.txt; say "GPU scheduler $(cat $P)"; log -t o20n "measure: GPU scheduler $(cat $P)"
  top -H -b -n 2 -d 5 -m 14 >> measure.txt 2>&1; fsync measure.txt
  while true; do sleep 20; say "cores $(cat /sys/devices/system/cpu/online)"; top -H -b -n 2 -d 5 -m 10 >> measure.txt 2>&1; fsync measure.txt; done ) &
while true; do
  dmesg > kernel.txt.new; keep kernel.txt; getprop > settings.txt.new; keep settings.txt
  { up; ps -A -o PID,ETIME,TIME,RSS,NAME; cat /proc/meminfo; } > programs.txt.new; keep programs.txt
  sleep $(pause 5 60)
done
