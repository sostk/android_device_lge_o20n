# Google apps

Not in this repository and not in the ROM unless `vendor/gapps_tv` is there. MindTheGapps' TV version for Android 15 (their GitLab, branch `vic`) goes there, with Play services and `privapp-permissions-google-product.xml` from the `baklava` branch: the older Play services crash at every start when the storage isn't encrypted. Google's home screen and setup are used then. Google doesn't know this TV, so a new device has to be registered once at google.com/android/uncertified before signing in works.

`python3 device/lge/o20n/gapps/compile-in-build.py vendor/gapps_tv` lets the ROM build compile them, otherwise the TV does it at the first start
of every new build. Play services, the Play Store and voice search are compiled by the speed profile inside each app, that is 43 MB instead of
several hundred. Google's files and the profiles made from them don't belong in a public repository.
