#!/vendor/bin/sh
# debug builds, for tests: androidboot.o20n.skip_setup=1 goes straight to the home screen, as if the setup had been finished.
# It stays that way on the USB drive, also without the option. androidboot.o20n.skip_setup=0 brings the setup back.
export PATH=/system/bin:$PATH   # pm, settings and am are scripts that look for "cmd"
W=org.lineageos.setupwizard/.SetupWizardActivity
case $(getprop ro.boot.o20n.skip_setup) in 1) v=1; pm=disable;; 0) v=0; pm=enable;; *) exit 0;; esac
n=0; until /system/bin/pm path org.lineageos.setupwizard > /dev/null 2>&1 && /system/bin/settings put global device_provisioned $v 2> /dev/null; do
  n=$((n + 1)); [ $n -gt 150 ] && { log -t o20n-setup "Android's services never came up"; exit 1; }; sleep 2
done
/system/bin/settings put secure user_setup_complete $v
/system/bin/settings put secure tv_user_setup_complete $v
/system/bin/pm $pm --user 0 $W > /dev/null 2>&1; r=$?
# with the Google apps there is Google's setup as well
G=com.google.android.tungsten.setupwraith
/system/bin/pm path $G > /dev/null 2>&1 && { /system/bin/pm $pm --user 0 $G/.MainActivity > /dev/null 2>&1; r="$r, Google's: $?"; } || G=
# whatever was already on the screen goes away
[ $v = 1 ] && { /system/bin/am force-stop org.lineageos.setupwizard; [ -n "$G" ] && /system/bin/am force-stop $G; /system/bin/input keyevent HOME; }
log -t o20n-setup "skip_setup=$v: $pm $W: $r, after $n tries"
