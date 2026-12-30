# Installing and running

Android runs from a USB drive. webOS stays on the TV as it is: nothing is written to the TV's own storage, and after a restart webOS is back.

## What you need

- An LG C1 with chip O20. Made and tested on the OLED65C1. On other sizes the speaker values are wrong, use a soundbar there
- webOS rooted, with SSH on: [Homebrew Channel](https://www.webosbrew.org) has a switch for it in its settings. An LG update can take
  root away, so keep automatic updates off
- A USB drive of 16 GB or more. Android runs from it all the time, a slow one makes everything slow
- A Linux PC in the same network
- The TV's address: in webOS under Settings > General > Network

## 1. Unpack

    sudo apt install unzip mtools gdisk dosfstools e2fsprogs openssh-client
    unzip android-c1-*.zip
    cd android-c1-*/

This takes about 4 GB on the PC.

## 2. Make the USB drive

1. Plug the drive into the PC and look for its name:

       sudo ./make-usb.sh

2. If the desktop has opened the drive, unmount it there, but leave it plugged in.
3. Write it. **This erases everything on the drive.** Put the right name in place of `sdX`, without a number at the end:

       sudo ./make-usb.sh new /dev/sdX

4. It shows the drive and asks for its name once more. Everything is read back and compared at the end, wait for "Done".

It takes only USB drives, never the PC's own disks.

## 3. First start

1. Turn the TV on, wait for webOS and plug the drive into the TV. If webOS offers to format it, say no.
2. Turn the volume down.
3. Look if everything is there. This starts nothing:

       ./run-from-pc.sh <TV address> check

4. Start it, with somebody next to the TV. With `minutes=15` webOS comes back by itself, good for the first time:

       ./run-from-pc.sh <TV address> minutes=15

With `enforcing` SELinux really forbids what the rules don't allow, else it only writes it to the log. Not tried on the TV yet. If such a start
doesn't get to the home screen, the next ones are without it again until you ask for `enforcing` once more. For every start: an empty
file `enforcing` next to `run.sh`.

The screen goes black, then come the kernel's messages and the boot animation. The home screen is there after about 75 seconds, the very first start takes longer.

If SSH uses a key: `KEY=~/.ssh/<file> ./run-from-pc.sh ...`. Without a PC, as root on the TV: `sh /tmp/usb/sda/sda1/run.sh`, with the same options.

| Option | What it does |
|---|---|
| none | Android stays on until you restart the TV |
| `minutes=15` | back to webOS after that time, also when Android hangs |
| `skip-setup` | straight to the home screen, without Google's setup |
| `no-dolby` | HDMI devices don't send Dolby Vision |
| `check` | only looks if everything is there |

## 4. In Android

1. **Remote:** arrows and OK work at once. For the pointer, pair the Magic Remote: Settings > Remotes & accessories > Add accessory, then
   hold Home and Back on the remote for about 5 seconds. webOS may want it paired again later: point it at the TV and hold the wheel.
2. **Wi-Fi:** in the setup, or in Settings > Network & Internet.
3. **Google account:** Google doesn't know this TV. If signing in is refused, register it once at google.com/android/uncertified.
4. **Picture and sound:** the settings button opens the panel, holding it opens Android's settings. The sound modes work only for the TV's speakers.
5. **HDMI:** the inputs are a row on the home screen, and the first line in the panel.
6. **Build 16 and older, videos stutter:** turn on Developer options > USB debugging, then once from the PC:

       adb connect <TV address>:5555
       adb shell settings put system min_refresh_rate 60

## Back to webOS

Open the "webOS" app in Android, or restart from Android's power menu. Android only comes back when you start it again from webOS
(step 3, or with the app below).

### Start Android with an app in webOS

`switch/webos` is an app for webOS that does step 3 with one button. It needs the Homebrew Channel with root access and is the only
part that is stored on the TV itself, as a normal app of a few KB that can be removed like any other. It isn't started by itself.
Pack it with `ares-package switch/webos`.

## A newer build

Unpack the new zip and write it over the old one. Apps and settings stay:

    sudo ./make-usb.sh update /dev/sdX

## When something goes wrong

| What | Do this |
|---|---|
| The TV hangs or stays black for 3 minutes | Pull the TV's plug for 10 seconds. webOS comes back |
| "no Android drive found on the TV" | Try the other USB socket, wait 20 seconds, run `check` again |
| "Permission denied" from SSH | SSH is off, or the key is missing: `KEY=...` |
| "kexec is switched off on this TV" | This webOS doesn't allow it, Android can't start |
| "a file is damaged" | On the PC: unpack the zip again. On the TV: write the drive again with `update` |
| `make-usb.sh` says the drive is in use | Unmount it in the file manager, don't unplug it |
| Netflix from an HDMI device is not in 4K | HDCP 2.2 works with a PlayStation 5, others haven't been tried |

The logs of the last starts are in `logs/` on the drive. They can hold serial numbers and Wi-Fi names, look through them before you share them.

## Don't pass the zip on

It holds files from LG and Google, and the white balance of one single TV.
