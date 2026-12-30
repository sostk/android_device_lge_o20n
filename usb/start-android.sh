#!/bin/sh
# Start Android on the C1 from this USB drive. Nothing is written to the TV's own flash: after a restart webOS is back.
#   sh start-android.sh check            is everything there? changes nothing
#   sh start-android.sh cmdline          show the boot settings
#   sh start-android.sh load | unload    put the kernel in memory (does not start it) | take it out again
#   sh start-android.sh go AT-THE-TV     start it. webOS ends here, like a restart
# Only with someone next to the TV. If the TV hangs: unplug it. EXTRA="..." adds boot settings.
HERE=$(cd "$(dirname "$0")" && pwd); cd "$HERE" || exit 1
SYS=${SYS:-/sys}
# Of webOS's boot settings only the memory layout, clock and console are taken over. Not the ones that write crash logs to the
# TV's flash (mmcoops=, wdtlog=), LG's fast start (snapshot, resume=) or its root file system.
kept() { for w in $(cat "${CMDLINE:-/proc/cmdline}"); do case "$w" in hma=*|hma.*|lg1k.*|use_vmap=*|chip=*|ace=*|rev=*|modelopt=*|hwopt=*|ToolOpt=*|ethaddr=*|cma_on|cma_on=*|cma_dev=*|mem=*|memmap=*|coherent_pool=*|lpj=*|console=*|earlycon=*) printf '%s ' "$w";; esac; done; }
# c1boot: answer the control chip at once and show the kernel messages on the screen for the first 2 minutes
# nouserinit: LG starts USB only when webOS asks for it. panic=15: back to webOS after a crash
# the TV's full name for Android's "About" page, e.g. OLED65C1PTB
model() { for w in $(cat "${CMDLINE:-/proc/cmdline}"); do case "$w" in modelName=*[!A-Za-z0-9=-]*) ;; modelName=?*) printf 'androidboot.o20n.model=%s ' "${w#*=}";; esac; done; }
# SELinux only writes down what it would forbid, unless SE=enforcing or a file "enforcing" is on this drive. If such a start doesn't
# get to the home screen, logs/enforcing.try stays (init-files/o20n-log.sh deletes it) and the next starts are permissive again
selinux() { { [ "${SE:-}" = enforcing ] || [ -e "$HERE/enforcing" ]; } && [ ! -e "$HERE/logs/enforcing.try" ] && echo enforcing || echo permissive; }
line() { echo "$(kept)$(model)noresume c1boot nouserinit panic=15 loglevel=7 androidboot.hardware=o20n androidboot.boot_devices=any androidboot.selinux=$(selinux) lg1k.de_keep=1 ${EXTRA:-}"; }
DEV=$(df "$HERE" | tail -1 | awk '{print $1}'); DISK=$(echo "${DEV##*/}" | sed 's/[0-9]*$//')
# webOS's own kernel leaves the name out of uevent, but webOS makes links with the names
LINKS=${LINKS:-/dev/disk/by-partlabel}
name() {
  n1=$(sed -n 's/^PARTNAME=//p' "$SYS/class/block/$1/uevent" 2>/dev/null); [ -n "$n1" ] && { echo "$n1"; return; }
  for l in "$LINKS"/*; do t=$(readlink "$l") && [ "${t##*/}" = "$1" ] && { echo "${l##*/}"; return; }; done
}
check() {
  case "$DEV" in /dev/*) ;; *) echo "run this from the USB drive"; return 1;; esac
  for f in Image ramdisk.img kexec md5sums; do [ -s $f ] || { echo "missing: $f"; return 1; }; done
  md5sum -c md5sums > /tmp/android-md5 2>&1 || { cat /tmp/android-md5; echo "a file is damaged, write the drive again"; return 1; }
  grep -q "flash protection: refused" Image || { echo "this kernel has no flash protection, stopping"; return 1; }
  n=""; for p in "$SYS"/class/block/"$DISK"[0-9]*; do n="$n $(name "${p##*/}")"; done
  for w in c1_system c1_vendor c1_userdata; do case "$n " in *" $w "*) ;; *) echo "partition $w not found on /dev/$DISK (found:$n)"; return 1;; esac; done
  [ "$(cat /proc/sys/kernel/kexec_load_disabled 2>/dev/null)" = 0 ] || { echo "kexec is switched off on this TV"; return 1; }
  case " $(line) " in *mmcoops=*|*snapshot*|*wdtlog*|*" resume="*|*" root="*|*" init="*) echo "unsafe boot line, stopping"; return 1;; esac
  [ "$(line | wc -c)" -lt 2000 ] || { echo "boot line too long"; return 1; }
  echo "everything is there (/dev/$DISK:$n)"
}
case "$1" in
check) check;;
cmdline) line;;
load)
  check || exit 1
  ./kexec -c -l Image --initrd="${RD:-ramdisk.img}" --command-line="$(line)" || { echo "load failed"; exit 1; }
  echo "loaded: $(cat $SYS/kernel/kexec_loaded), SELinux $(selinux)"
  [ "$(selinux)" = enforcing ] && : > /tmp/android-enforcing || rm -f /tmp/android-enforcing;;
unload) ./kexec -c -u; echo "loaded: $(cat $SYS/kernel/kexec_loaded)";;
go)
  [ "$2" = AT-THE-TV ] || { echo "only with someone next to the TV: sh start-android.sh go AT-THE-TV"; exit 1; }
  [ "$(cat $SYS/kernel/kexec_loaded)" = 1 ] || { echo "nothing loaded"; exit 1; }
  cp kexec /tmp/kexec || exit 1; cd /tmp || exit 1
  echo "starting. A connection over Wi-Fi ends here"; trap '' HUP PIPE; exec > /tmp/android-go.log 2>&1 < /dev/null
  if timeout -t 1 true 2>/dev/null; then T="timeout -t"; else T=timeout; fi   # the TV's old BusyBox wants -t
  # webOS may have opened Android's partitions
  for p in "$SYS"/class/block/"$DISK"[0-9]*; do p=/dev/${p##*/}; [ "$p" = "$DEV" ] && continue
    grep "^$p " /proc/mounts | cut -d' ' -f2 | while read -r m; do umount "$m"; echo "umount $m: $?"; done; done
  # webOS has to let go of the Wi-Fi/Bluetooth chip, or it does not answer the new kernel. Stopped only until the next start.
  U="webos-connman-adapter connman wpa-supplicant webos-bluetooth-service"
  $T 30 systemctl stop $U; echo "services stopped: $?"
  left() { cut -d' ' -f1 "${MODULES:-/proc/modules}" | grep -E '^(wlan_mt|btmtk|btmt7921)'; }
  for m in $(left); do
    case $m in wlan*) ifconfig wlan0 down; ifconfig p2p0 down;; esac
    $T 15 rmmod $m; echo "rmmod $m: $?"
  done
  if left | grep wlan; then echo "Wi-Fi is still loaded, not starting"; systemctl start $U; cp /tmp/android-go.log "$HERE/logs/go.log"; exit 1; fi
  mkdir -p "$HERE/logs"; [ -e /tmp/android-enforcing ] && : > "$HERE/logs/enforcing.try"
  cp /tmp/android-go.log "$HERE/logs/go.log"
  sync; echo s > /proc/sysrq-trigger; sleep 2; echo u > /proc/sysrq-trigger; sleep 3   # all file systems to read-only
  exec /tmp/kexec -e;;
*) sed -n 2,7p "$0"; exit 1;;
esac
