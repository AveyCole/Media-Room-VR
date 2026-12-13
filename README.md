# Media Room VR

[Support on Ko-fi](https://ko-fi.com/aveycole) | [Buy Me a Coffee](https://buymeacoffee.com/aveycole)

Walk into a wood-paneled video room or switch to a private theater on Meta Quest. Browse your Plex library as VHS tapes, load one in the deck, or use VRTunarr to browse live channels on the same screen.

[**Download MediaRoom.apk**](https://github.com/AveyCole/Media-Room-VR/releases/latest/download/MediaRoom.apk) · [**Watch the walkthrough**](https://github.com/AveyCole/Media-Room-VR/releases/latest/download/Media-Room-VR.mp4) · [**Settings template**](media-room.example.properties)

[![Media Room VR demo](media/room.jpg)](media/Media-Room-VR.mp4)

The cassette slides out of its sleeve before it enters the VCR. The empty case stays on top until you eject or load another movie.

The video uses a fictional catalog and simulated guide listings. The app starts with your own services. No films, accounts, live channels or server credentials are included.

## Install

Enable Developer Mode and USB debugging on a Quest. Install [Android SDK Platform Tools](https://developer.android.com/tools/releases/platform-tools) on your computer. With one headset connected, approve the debugging prompt and run these commands from the APK download folder.

```sh
adb devices
adb install -r MediaRoom.apk
adb shell am start -n com.mediaroom.vr/.MediaRoomActivity
```

After installation, find **Media Room** in Unknown Sources. This is a locally signed sideload build.

## Connect Plex

For automatic setup, open Media Room and enter the code shown on the virtual TV at [plex.tv/link](https://plex.tv/link) using your own account. The app looks for a reachable server associated with that account. It prefers owned and local servers. If you have several servers, specify the exact friendly name in the settings below. Plex supplies its connection addresses after sign-in.

The app stores the linked session in its private Android preferences. Do not put tokens, passwords or a Plex login in the settings file. To remove the linked account, clear the app's storage in Quest settings. Back up your settings file first.

## Connect Tunarr or select a Plex server

1. Launch the app once. Download [media-room.example.properties](https://raw.githubusercontent.com/AveyCole/Media-Room-VR/main/media-room.example.properties) and save a copy named **media-room.properties** in UTF-8 without a byte order mark.
2. Edit the copy. Replace the example server name and IP with values for your network. Use a Tunarr base address reachable from the headset. Do not append `/api` or a playlist path. On the Quest, localhost points to the headset itself.

```properties
plexEnabled=true
plexServerName=My Library
allowLocalPlexHttp=false
tunarrUrl=http://192.168.1.20:8000
```

3. Open a terminal in the folder containing your edited file. Stop the app, transfer the file and relaunch.

```sh
adb shell am force-stop com.mediaroom.vr
adb shell mkdir -p /sdcard/Android/data/com.mediaroom.vr/files
adb push media-room.properties /sdcard/Android/data/com.mediaroom.vr/files/media-room.properties
adb shell am start -n com.mediaroom.vr/.MediaRoomActivity
```

Repeat step 3 whenever you change the file.

| Setting | Behavior |
| --- | --- |
| `plexEnabled` | Set to `false` to skip Plex login and use only Tunarr. |
| `plexServerName` | Leave blank to select automatically. A name restricts discovery to matching servers, ignoring case. |
| `allowLocalPlexHttp` | Defaults to `false`. Enable only on a trusted network if your Plex server advertises a local HTTP connection and HTTPS is unavailable. HTTP traffic is unencrypted. |
| `tunarrUrl` | Leave blank for Plex alone. Use an HTTP or HTTPS base URL without embedded credentials, query or fragment. |

## Controls

| Input | Action |
| --- | --- |
| Aim at a shelf and squeeze | Pick up a tape |
| Release at the VCR or aim at the deck and release | Load the tape |
| Aim at LIGHTS to the right of the screen | Pull the trigger to set brightness or hold and drag vertically. Tap AUTO to follow playback again. |
| Click left thumbstick | Toggle standing height while seated |
| A / B | Play or pause / eject |
| Y | Switch rooms |
| Left stick horizontally | Browse shelf pages |
| Right stick horizontally | Seek during tape playback or turn when idle |
| Trigger on the VRTunarr key or left stick up | Open the guide |
| Stick up or down / left or right | Select a channel / change guide pages |
| A in the guide | Tune the channel and return any inserted tape |
| X during live TV | Reopen the guide |
| B in the guide / B during live TV | Close guide / exit live TV |

## Troubleshooting

- **No reachable Plex server** — Check access in Plex Web, the friendly name and the network. For HTTPS, Android must trust the certificate. Some shared servers and codecs may require additional setup.
- **Guide offline** — Check the server address, Wi-Fi and firewall. Press A in the empty guide to retry. Tunarr must serve its channel guide and HLS streams to the headset.
- **Empty shelves** — Link a Plex account with movie or TV libraries. The current native catalog supports up to 1,024 combined movie and season entries.

## Build and test

On Windows with JDK 17, Android platform 35, build tools 35.0.0 and NDK r27, set `JAVA_HOME` and `ANDROID_HOME`. Run `.\build.ps1`. Keep your signing key for subsequent updates. The debug keystore in build/ is excluded from Git.

```sh
javac --release 11 -d build/checks java/com/mediaroom/vr/RoomSettings.java tools/SettingsTest.java
java -ea -cp build/checks com.mediaroom.vr.SettingsTest
```

The demo renderer in tools/walk.c is separate from the APK. See the [OpenXR license](third_party/openxr/LICENSE) and [Terminus font notice](notices/Terminus.txt). This is an independent project.
