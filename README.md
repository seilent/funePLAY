# funePLAY

Launcher and music player for Android DAPs, built on the [funeOS](https://github.com/seilent/funeos) audio engine. Set
it as home, or use it only as a player.

Android 7.0 and up, arm64-v8a and armeabi-v7a.

[Download](https://github.com/seilent/funePLAY/releases/latest) |
[Release notes](https://github.com/seilent/funePLAY/releases) |
[Support me on Ko-fi](https://ko-fi.com/seilent)

<table>
<tr><td align="center"><img src="media/staticmv.gif" width="240"><br>STATIC MV</td><td align="center"><img src="media/saver.gif" width="240"><br>Saver</td><td align="center"><img src="media/quickplay.gif" width="240"><br>Quickplay</td></tr>
</table>

## Home

Home lists music, playlists, history, apps and settings. Quickplay, the tile panel left of home, holds the song
playing, your pins, history and new albums.

- Quickplay: Settings > SCREENS > QUICKPLAY
- App list with letter headers: swipe left from home
- Letter jump: drag along the right edge of the app list or a music list
- App menu: hold an app to pin it, add it to home, rename it, pick its icon or hide it
- Lockscreen: Settings > SCREENS > LOCKSCREEN. On Android 10 and up, set funePLAY as your home app to use it

## Library

<table>
<tr><td align="center"><img src="media/albums.gif" width="270"><br>Albums</td><td align="center"><img src="media/album.gif" width="270"><br>Album</td></tr>
</table>

Albums, artists, playlists, songs, genres, folders and search, from the music folders you pick.

- Favorites, and history with recent and new
- .m3u and .m3u8 playlists from the music folders
- PLAY THROUGH and RESUME: Settings > LIBRARY
- Sleep timer: Settings > POWER > SLEEP TIMER

### Books

Audiobooks get their own Books entry on home, with chapters, resume and speeds from 0.75x to 2x. A book is an .m4b
file, a file tagged as an audiobook, or a file in a folder named audiobooks or audio books.

## Now Playing

<table>
<tr><td align="center"><img src="media/nowplaying.png" width="240"><br>Now Playing</td><td align="center"><img src="media/lyrics.gif" width="240"><br>Lyrics</td><td align="center"><img src="media/queue.png" width="240"><br>Queue</td></tr>
</table>

Swipe the cover for the next or previous song, and swipe up from the bottom for the queue.

- Synced lyrics with an offset, from LRCLIB and NetEase: Settings > SYSTEM > LYRICS ONLINE
- STATIC MV, the album art moving under synced lyrics: Settings > SCREENS > LYRICS STYLE. Not finished yet
- Artist photos behind now playing, from Wikimedia Commons, Deezer, fanart.tv (with your own key) and YouTube:
  Settings > SCREENS > ARTIST PHOTO

## Screen Saver

<table>
<tr><td align="center"><img src="media/wake.gif" width="240"><br>Wake</td></tr>
</table>

- Saver over now playing: Settings > SCREENS > SAVER
- LYRICS SCENE, the lyrics as the saver text: Settings > SCREENS > LYRICS SCENE
- SAVER BLUR, the artist photo blurred behind the saver: Settings > SCREENS > SAVER BLUR
- Android's screen saver, shown while charging and playing: Settings > SCREENS > ANDROID SCREEN SAVER
- Now playing after 20 s with no touch or key: Settings > SCREENS > NOW PLAYING WHEN IDLE. On by default

## Audio

<table>
<tr><td align="center"><img src="media/settings.png" width="240"><br>Settings</td></tr>
</table>

- FLAC, ALAC, AAC, MP3, WAV, AIFF, APE, WavPack, Ogg Vorbis, Opus, DSF and DFF, and CUE sheets
- Output at the track's own sample rate
- USB DAC output through the app's own USB driver: Settings > OUTPUT > OUTPUT > usb direct
- DSD over USB as DoP, per DAC: Settings > OUTPUT > DSD OUTPUT
- PRIORITY, the output that plays when a USB DAC and Bluetooth headphones both connect: Settings > OUTPUT > PRIORITY
- VOLUME STEP, MAX VOLUME, POWER ON VOLUME and BALANCE: Settings > OUTPUT
- CORRECTION EQ and EQ, with AutoEq ParametricEQ and GraphicEQ import: Settings > EFFECTS
- CROSSFEED, TUBE, STEREO WIDTH, REPLAYGAIN and CROSSFADE: Settings > EFFECTS

So far the usb direct output has played on one DAC. DoP is not tried on a DAC yet.

## Scrobbling

- Last.fm and ListenBrainz: Settings > SYSTEM

## Layouts

- Landscape layout on devices with a landscape screen, such as the Retroid Pocket Classic, and on phones turned
  sideways
- Full width pages on square screens and screens a little taller than wide
- Flip phones: a now playing widget on the cover screen (Android 12 and up), and now playing split at the fold when
  half folded

## Install

1. Download `funeplayer-<version>.apk` from the [latest release](https://github.com/seilent/funePLAY/releases/latest)
   and install it.
2. On a new install: Settings > LIBRARY > LIBRARY FOLDERS > ADD FOLDER, and pick a music folder.
3. To use funePLAY as home: Settings > SYSTEM > DEFAULT HOME.

## Update

funePLAY checks its GitHub releases in the background and shows a newer version in Settings > SYSTEM > ABOUT >
UPDATE APP. UPDATE APP downloads it and opens Android's install prompt.

## Build from Source

Clone with `git clone --recurse-submodules`: the UI kit is the `kit/` submodule ([funeKIT](https://github.com/seilent/funeKIT)).

```
git clone --recurse-submodules https://github.com/seilent/funePLAY
cd funePLAY
./gradlew assembleFdroidRelease -PnoLastFm
```

The build needs JDK 17 and the Android SDK with NDK 29.0.14206865 and CMake 4.1.2.

The release APK is unsigned. Sign it with your own key before you install it.

`-PnoLastFm` builds without a Last.fm app key. To build with one, put `lastfm.key` and `lastfm.secret` in
`app/keystores/lastfm.properties` and leave the flag out.

## Music in the Screenshots

[HARMONICS vol.2 夢](https://open.spotify.com/album/2xauMFJ19RRdEXx0pOArg9), and other albums from my library.

## License

GPL-3.0-or-later (`LICENSE`). Third party parts and their licenses:
[THIRD_PARTY_NOTICES.txt](app/src/main/assets/THIRD_PARTY_NOTICES.txt), also inside the APK.

## Support

- Bug reports: [GitHub issues](https://github.com/seilent/funePLAY/issues)
- Known issues: each release's notes on the [releases page](https://github.com/seilent/funePLAY/releases)

## Support Me

fune is a hobby project that I work on in my free time. Any support is greatly appreciated! Every donation goes toward
buying more DAPs for my GAS, I mean more device support.

[Support me on Ko-fi](https://ko-fi.com/seilent)
