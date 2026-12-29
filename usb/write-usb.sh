#!/bin/bash
# Put Android for the C1 on a USB drive.
#   sudo usb/write-usb.sh new /dev/sdX      new drive: ERASES EVERYTHING on it
#   sudo usb/write-usb.sh update /dev/sdX   newer build on a drive made with "new": apps, settings and logs stay
# Only accepts whole USB drives, never the PC's own disks. A plain file instead of /dev/sdX also works, for tests.
# Partitions: c1_boot (FAT, webOS reads it: kernel, start script, logs), c1_system, c1_vendor, c1_userdata.
set -euo pipefail
die() { echo "STOP: $*" >&2; exit 1; }
HERE=$(cd "$(dirname "$0")" && pwd); TOP=${TOP:-$(cd "$HERE/../../../.." && pwd)}
OUT=${OUT:-$TOP/out/target/product/o20n}; KERNEL=${KERNEL:-$TOP/../out-tv/arch/arm64/boot/Image}; KEXEC=${KEXEC:-/home/sostk/Desktop/firmware/tools/kexec/out/kexec}
TC=${TC:-/home/sostk/Desktop/firmware/lg-source/tc/root}
MODE=${1:-}; D=${2:-}; { [ "$MODE" = new ] || [ "$MODE" = update ]; } && [ -n "$D" ] || { sed -n 2,7p "$0"; exit 1; }
mt() { local t; t=$(command -v "$1" || true); if [ -n "$t" ]; then MTOOLS_SKIP_CHECK=1 "$@"; else MTOOLS_SKIP_CHECK=1 LD_LIBRARY_PATH=$TC/usr/lib/x86_64-linux-gnu "$TC/usr/bin/$1" "${@:2}"; fi; }
for t in sgdisk mkfs.vfat mke2fs python3 lsblk cmp; do PATH=$PATH:/usr/sbin:/sbin command -v $t > /dev/null || die "$t is missing. Debian or Ubuntu: sudo apt install gdisk dosfstools e2fsprogs mtools"; done
command -v mcopy > /dev/null || [ -x "$TC/usr/bin/mcopy" ] || die "mtools is missing. Debian or Ubuntu: sudo apt install mtools"
BOOT_MB=256; SYS_MB=4096; VND_MB=1024; MIN=$((14 * 1000 * 1000 * 1000))

# what gets written
SYS=$OUT/system.img; VND=$OUT/vendor.img; RD=$OUT/ramdisk.img
for f in "$SYS" "$VND" "$RD" "$KERNEL" "$KEXEC" "$HERE/start-android.sh" "$HERE/run.sh"; do [ -s "$f" ] || die "missing: $f"; done
grep -qa "flash protection: refused" "$KERNEL" || die "this kernel can write to the TV's flash: $KERNEL"
for f in "$SYS" "$VND"; do
  [ "$(od -An -tx4 -N4 "$f" | tr -d ' ')" != ed26ff3a ] || die "$f is a sparse image, unpack it with simg2img first"
  [ "$(od -An -tx2 -j1080 -N2 "$f" | tr -d ' ')" = ef53 ] || die "$f is not an ext4 image"
done
[ "$(stat -Lc %s "$SYS")" -le $((SYS_MB << 20)) ] && [ "$(stat -Lc %s "$VND")" -le $((VND_MB << 20)) ] || die "an image is larger than its partition"

# where to
if [ -b "$D" ]; then
  D=$(readlink -f "$D")
  [ "$(lsblk -dno TYPE "$D")" = disk ] || die "$D is not a whole drive (use /dev/sdX, without a number)"
  [ "$(lsblk -dno TRAN "$D")" = usb ] || die "$D is not a USB drive"
  M=$(lsblk -nro MOUNTPOINTS "$D" | sed '/^$/d'); [ -z "$M" ] || die "$D is in use at: $M. Unmount it first (don't unplug it)"
  [ "$(id -u)" = 0 ] || die "run it with sudo"
  SIZE=$(blockdev --getsize64 "$D")
  echo "Drive: $(lsblk -dno NAME,SIZE,VENDOR,MODEL "$D")"; lsblk -o NAME,SIZE,FSTYPE,LABEL,PARTLABEL "$D"
  [ "$MODE" = new ] && echo "EVERYTHING on this drive will be erased." || echo "Android on this drive will be replaced, apps and settings stay."
  read -rp "Type $(basename "$D") to continue: " a; [ "$a" = "$(basename "$D")" ] || die "nothing was changed"
  # O_EXCL: fails if something started to use the drive in the meantime
  python3 -c 'import os,sys; os.close(os.open(sys.argv[1], os.O_RDWR | os.O_EXCL))' "$D" || die "$D is in use"
elif [ -f "$D" ]; then SIZE=$(stat -Lc %s "$D"); else die "no such drive: $D"; fi
[ "$SIZE" -ge "$MIN" ] || die "the drive is too small, 16 GB or more is needed"

W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
table() { sgdisk -Z "$1" > /dev/null 2>&1 || true; sgdisk -a 2048 -n 1:0:+${BOOT_MB}M -t 1:0700 -c 1:c1_boot -n 2:0:+${SYS_MB}M -t 2:8300 -c 2:c1_system -n 3:0:+${VND_MB}M -t 3:8300 -c 3:c1_vendor -n 4:0:0 -t 4:8300 -c 4:c1_userdata "$1" > /dev/null; }
[ "$MODE" = new ] && { truncate -s "$SIZE" "$W/t"; table "$W/t"; T=$W/t; } || T=$D
part() { sgdisk -i "$1" "$T" | awk -v w="$2" -v n="$3" -F': ' 'BEGIN{ok=0}/^Partition name/{ok=($2=="'"'"'" n "'"'"'")}/^First sector/{split($2,a," ");s=a[1]}/^Last sector/{split($2,a," ");e=a[1]}END{if(!ok)exit 1; print w=="off"?s*512:(e-s+1)*512}' || die "partition $1 is not $3, this drive was not made with \"new\""; }
O1=$(part 1 off c1_boot); O2=$(part 2 off c1_system); O3=$(part 3 off c1_vendor); O4=$(part 4 off c1_userdata); S1=$(part 1 size c1_boot); S2=$(part 2 size c1_system); S3=$(part 3 size c1_vendor); S4=$(part 4 size c1_userdata)
[ "$(stat -Lc %s "$SYS")" -le "$S2" ] && [ "$(stat -Lc %s "$VND")" -le "$S3" ] || die "an image is larger than its partition on the drive"

put() { echo "writing $3 ($(($(stat -Lc %s "$1") >> 20)) MB)"; dd if="$1" of="$D" bs=4M seek="$2" oflag=seek_bytes conv=notrunc,fsync status=none; }
same() { cmp -n "$(stat -Lc %s "$1")" "$1" "$D" 0 "$2" > /dev/null || die "$3 reads back wrong, the drive may be faulty"; }

B=$W/boot; truncate -s "$S1" "$B"
if [ "$MODE" = new ]; then
  mkfs.vfat -F 32 -n C1BOOT "$B" > /dev/null; mt mmd -i "$B" ::logs
  # the old table goes first and the new one comes last, so the desktop doesn't open half-written partitions
  [ -b "$D" ] && { sgdisk -Z "$D" > /dev/null 2>&1 || true; }
else dd if="$D" of="$B" bs=4M skip="$O1" count="$S1" iflag=skip_bytes,count_bytes conv=notrunc status=none; fi
mt mcopy -o -i "$B" "$KERNEL" ::Image; mt mcopy -o -i "$B" "$RD" ::ramdisk.img; mt mcopy -o -i "$B" "$KEXEC" ::kexec; mt mcopy -o -i "$B" "$HERE/start-android.sh" ::start-android.sh; mt mcopy -o -i "$B" "$HERE/run.sh" ::run.sh
if [ -f "$OUT/options" ]; then mt mcopy -o -i "$B" "$OUT/options" ::options; else mt mdel -i "$B" ::options 2> /dev/null || true; fi
(cd "$W" && cp -L "$KERNEL" Image && cp -L "$RD" ramdisk.img && cp -L "$KEXEC" kexec && md5sum Image ramdisk.img kexec > md5sums); mt mcopy -o -i "$B" "$W/md5sums" ::md5sums

put "$B" "$O1" "kernel and start files"; put "$SYS" "$O2" system; put "$VND" "$O3" vendor
if [ "$MODE" = new ]; then
  echo "making an empty data partition ($((S4 >> 30)) GB)"   # only features the TV's 4.4 kernel knows
  mke2fs -q -F -t ext4 -b 4096 -I 256 -m 0 -L data -O none,has_journal,ext_attr,resize_inode,dir_index,filetype,extent,flex_bg,sparse_super,large_file,huge_file,uninit_bg,dir_nlink,extra_isize -E "offset=$O4" "$D" "$((S4 / 1024))k"
  table "$D"
fi
sync; [ -b "$D" ] && blockdev --flushbufs "$D"
echo "checking"; same "$B" "$O1" "the boot partition"; same "$SYS" "$O2" system; same "$VND" "$O3" vendor
[ -b "$D" ] && { partprobe "$D" 2>/dev/null || true; }
echo "Done. On the TV, from the c1_boot partition: sh run.sh"
