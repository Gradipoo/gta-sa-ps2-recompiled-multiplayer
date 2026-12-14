"""The mobile app's identity, in one place for the tools: the Android application id, the iOS bundle id prefix and the
file names of the packages. Gradle gets the application id from tools/android.py (-PsaAppId); the Java package
(android/app/build.gradle namespace, the sources, src/android/*.h) is a separate thing and is not read from here."""
import os

ANDROID_APP_ID = "io.github.batinium.sarecomp"
IOS_BUNDLE_PREFIX = "io.github.batinium.sarecomp"   # + ".<your team id>" (tools/ios.py)
APK_DEBUG = "GTASARecompiled-debug.apk"


def release_name(suffix):
    """The release package's file name, like the desktop files': the game, the version, the system and the processor in it, so that
    people and the sites that pick a file by its name find it."""
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "VERSION"), encoding="utf-8") as f:
        return "GTA-SA-PS2-Recompiled-%s-Android-arm64.%s" % (f.read().strip(), suffix)


APK_RELEASE = release_name("apk")
AAB_RELEASE = release_name("aab")
PACK_NAME = "GTASARecompiled-pack.sapack"
