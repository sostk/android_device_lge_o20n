#!/system/bin/sh
# record-use.sh prepare|home|settings|tv|system|save: runs in the emulator; which code of our own apps is really used
APPS="com.android.systemui com.google.android.tvlauncher com.google.android.tvrecommendations com.android.tv.settings com.android.tv com.google.android.tv.remote.service"
k() { for c in "$@"; do input keyevent $c; sleep 0.7; done; }
case $1 in
prepare) # fully compiled code isn't counted, so only checked code while recording
    for p in $APPS; do echo "$p $(cmd package compile -m verify -f $p 2>&1 | tail -1)"; done
    setprop dalvik.vm.usejitprofiles true;;
home) k 3; sleep 4; k 20 20 22 22 22 20 20 19 21 21 19 19 19 22 22; sleep 3; k 21 21 3;;
settings)
    am start -W -a android.settings.SETTINGS | grep TotalTime; sleep 3
    for i in 1 2 3 4 5 6; do k 23; sleep 1; k 20 20 19 4; k 20; done; k 3;;
tv) am start -W -n com.android.tv/.MainActivity | grep TotalTime; sleep 5; k 23 20 22 22 4 172 20 20 22 4 3;;
system) k 24 24 25 25 164 164; cmd statusbar expand-notifications; sleep 3; k 20 23 4; cmd statusbar collapse; k 3;;
save)
    rm -f /data/misc/profman/*.prof
    # a frozen background app only answers once it is thawed
    for p in $APPS; do am unfreeze $p > /dev/null 2>&1; kill -10 $(pidof $p) 2>/dev/null; done; sleep 6
    for p in $APPS; do pm snapshot-profile $p; done; ls -l /data/misc/profman;;
esac
