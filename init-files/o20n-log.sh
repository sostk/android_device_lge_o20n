#!/vendor/bin/sh
# debug builds only: keep the logs of the last 3 starts on the USB drive's FAT partition, readable on any computer
L=/mnt/vendor/boot/logs; mkdir -p $L
rm -rf $L/start-3; mv $L/start-2 $L/start-3; mv $L/start-1 $L/start-2; mkdir $L/start-1; cd $L/start-1 || exit 1
dmesg > kernel.txt; getprop > settings.txt
(while true; do /system/bin/logcat -b all -v threadtime -f android.txt -r 8192 -n 3; sleep 1; done) &
i=0; while [ $i -lt 120 ]; do dmesg > kernel.txt; sync; i=$((i + 1)); sleep 5; done   # the first 10 minutes, the TV may hang
while true; do sleep 60; dmesg > kernel.txt; sync; done
