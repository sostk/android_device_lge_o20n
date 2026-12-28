#!/usr/bin/env python3
"""compile-in-build.py <vendor/gapps_tv>: let the ROM build compile the Google apps, not the TV at its first start.

The big ones are compiled by their own speed profile (only the code used at the start and often), all of it would be 100 MB for the
Play Store alone. The small ones in device.mk are compiled whole, the others only checked.
The libraries are the ones Android really gives each app on this TV, in this order. With any other list it throws the code away.
AndroidMediaShell (Google Cast) is left out: one of its classes fails Android's code check and that stops the build."""
import glob, os, re, subprocess, sys

V = sys.argv[1]; HERE = os.path.dirname(os.path.abspath(__file__))
HTTP, WIN = ['org.apache.http.legacy'], ['androidx.window.extensions', 'androidx.window.sidecar']
LIBS = {
    'PrebuiltGmsCorePano': HTTP + ['com.android.location.provider'] + WIN, 'Tubesky': HTTP + WIN, 'Katniss': HTTP + WIN,
    'SetupWraithPrebuilt': HTTP + WIN, 'TVLauncher': WIN, 'TVRecommendations': WIN, 'GoogleTTS': WIN, 'GoogleServicesFramework': HTTP,
    'AtvRemoteService': ['com.android.media.tv.remoteprovider'] + WIN, 'Backdrop': HTTP,
    'GoogleOneTimeInitializer': [], 'GoogleExtShared': [],
}
ONLY32 = ['Katniss', 'SetupWraithPrebuilt']      # their libraries are 32 bit, so Android runs them so and ignores code for 64 bit
PROFILES = ['PrebuiltGmsCorePano', 'Tubesky', 'Katniss', 'SetupWraithPrebuilt']
left = set(LIBS)
for bp in glob.glob(V + '/*/Android.bp'):
    t = open(bp).read(); out = []
    for block in re.split(r'(?<=\n}\n)', t):
        m = re.search(r'\n\tname: "([^"]+)"', block)
        if m and m[1] in LIBS and 'android_app_import' in block:
            block = block.replace('\tdex_preopt: {\n\t\tenabled: false,\n\t},\n', '')
            block = re.sub(r'\tenforce_uses_libs: false,\n|\tcompile_multilib: "32",\n|\toptional_uses_libs: \[.*?\],\n', '', block, flags=re.S)
            new = '\tenforce_uses_libs: false,\n'
            if LIBS[m[1]]: new += '\toptional_uses_libs: [\n' + ''.join('\t\t"%s",\n' % l for l in LIBS[m[1]]) + '\t],\n'
            if m[1] in ONLY32: new += '\tcompile_multilib: "32",\n'
            i = block.rindex('}\n'); block = block[:i] + new + block[i:]; left.discard(m[1])
        out.append(block)
    open(bp, 'w').write(''.join(out))
if left: sys.exit('not found: ' + ', '.join(sorted(left)))
os.makedirs(V + '/profiles', exist_ok=True)
for n in PROFILES:
    apk = glob.glob(V + '/**/%s.apk' % n, recursive=True)[0]
    subprocess.run([sys.executable, HERE + '/convert-profile.py', apk, V + '/profiles/%s.prof' % n], check=True)
