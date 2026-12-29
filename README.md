<p align="center">
  <img src="docs/logo.png" alt="Bloodify's logo" width="96" />
</p>

<h1 align="center">Bloodify</h1>

<p align="center">
  <b>A Spotify player for the Mac and Windows. It plays your Spotify library and the songs on your computer,<br />
  and turns into a full-window visualizer.</b>
</p>

<p align="center">
  <a href="https://github.com/awesamarth/bloodify/stargazers"><img src="https://img.shields.io/github/stars/awesamarth/bloodify?style=flat-square&color=crimson" alt="GitHub stars" /></a>
  <a href="https://github.com/awesamarth/bloodify/releases/latest"><img src="https://img.shields.io/github/v/release/awesamarth/bloodify?style=flat-square" alt="Latest release" /></a>
  <img src="https://img.shields.io/badge/platform-macOS%20%7C%20Windows%2011-blue?style=flat-square" alt="macOS and Windows 11" />
  <a href="https://blood-lang.org"><img src="https://img.shields.io/badge/written%20in-Blood-8a0a1e?style=flat-square" alt="Written in Blood" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-green?style=flat-square" alt="MIT license" /></a>
</p>

<p align="center">
  <a href="#on-a-mac"><img src="https://img.shields.io/badge/Click%20here%20for-Mac-e0122f?style=for-the-badge&labelColor=1a1012" alt="Click here for Mac" height="40" /></a>
  &nbsp;
  <a href="#on-windows"><img src="https://img.shields.io/badge/Click%20here%20for-Windows-e0122f?style=for-the-badge&labelColor=1a1012" alt="Click here for Windows" height="40" /></a>
</p>

<p align="center">
  <img src="docs/home.jpg" alt="Home" width="900" />
</p>

> **Unofficial.** Bloodify is not made by, for or with Spotify. It talks to Spotify the way its own apps do, not through a public interface for players. That may break Spotify's terms, it can stop working any day, and what Spotify does with an account that uses it is up to them. Use it at your own risk.

## Contents

- [What it does](#what-it-does)
- [On a Mac](#on-a-mac): [install](#install), [build](#build-it-on-a-mac)
- [On Windows](#on-windows): [build](#build-it-on-windows), [tests](#tests-on-windows)
- [Skipping fast](#skipping-fast)
- [Which accounts can play](#which-accounts-can-play): [Spotify's player](#spotifys-player)
- [Keys](#keys)
- [Privacy](#privacy)
- [How it is put together](#how-it-is-put-together)
- [Licence and thanks](#licence-and-thanks)

## What it does

| A playlist | The visualizer | Lyrics |
| :---: | :---: | :---: |
| <img src="docs/playlist.jpg" alt="A playlist" width="290" /> | <img src="docs/visualizer.jpg" alt="The visualizer" width="290" /> | <img src="docs/lyrics.jpg" alt="Lyrics" width="290" /> |

- Your playlists and folders, Liked Songs, albums, artists and podcasts; Made for you
- Search from every page
- Make, rename, reorder and delete playlists; add and remove songs; drag and drop; undo with ⌘Z
- Sort a list by its column titles, and find in it
- A queue you can reorder, shuffle, repeat, song radio
- Lyrics that follow the song, when Spotify has them; scroll through them, click a line to go there
- A ten-band equalizer with presets
- Artist pages with the verified badge, monthly listeners, play counts, and an About page with followers, top cities, the whole biography and links
- Home with All, Music and Podcasts, stations, mixes and shows
- Smart Shuffle, which mixes in songs like the one you hear; Autoplay when a list ends; "Don't play this artist"
- BloodDJ: a mix from your liked songs or your folders that changes its direction every four songs
- Karaoke, mono and reverb, with Soloist too when Bloodify may hear it; crossfade, loudness and speed from 0.75× to 2× on Bloodify's own player only
- A sleep timer, an A-B loop, a Private Session and an offline mode for your own files
- Songs from folders on your computer: MP3, AAC, ALAC, FLAC, WAV; AIFF on the Mac
- Media keys, and what plays in Control Center or in Windows' own panel
- Five visuals that follow the music, and your own: each is one small text file. They contain fast, flashing light

It does not control or play on other devices, and it has no offline downloads. Songs you heard are kept on the disk as Spotify sent them, at most 500 MB, but playing them still needs a connection.

<sub>The library in these pictures is made up. The ones under [On Windows](#on-windows) show a real one.</sub>

## On a Mac

- A Mac with Apple silicon (M1 or later). It does not run on Intel Macs.
- macOS 15 or later. It has only been tried on macOS 27.
- Spotify Premium for Spotify's songs. Songs on your Mac play without an account.

### Install

1. Download [`Bloodify-0.2.2-arm64.dmg`](https://github.com/awesamarth/bloodify/releases/latest), open it and drag Bloodify to Applications. (There is a zip too.)
2. Open it. macOS says that it could not verify the app: it is not notarized by Apple. Click **Done**.
3. Open **System Settings › Privacy & Security**, scroll down to Security, and click **Open Anyway** next to Bloodify. Confirm with your password or Touch ID.
4. Open Bloodify again and click **Sign in with Spotify**. The sign-in happens in your browser, on Spotify's own page.

From then on it opens like any other app. After an update, macOS will ask for step 3 again, and once whether Bloodify may use its entry in your Keychain. Choose **Always Allow**.

To check the download: `shasum -a 256 -c Bloodify-0.2.2-arm64.dmg.sha256`

### What is kept, and where

- The sign-in is in your Keychain, as "Bloodify". Your password never reaches the app.
- Settings and your library's last state: `~/Library/Application Support/Bloodify`
- Covers and heard songs: `~/Library/Caches/Bloodify`

To remove everything: sign out in Settings, delete the app and those two folders.

### Numbers

Measured on a MacBook Air with an M4 and macOS 27, in a real window that lay hidden behind the desktop, against a pretended Spotify on the same Mac.

| | |
| --- | --- |
| Start until the window is there | 0.1 to 0.2 s |
| Processor while playing, without the visualizer | about 1 % of one core |
| Scrolling 10,000 songs at 120 pictures a second | about a third of one core |
| Sorting 10,000 songs | under 5 ms |
| Memory, window of 1662 × 961 on a screen with one pixel to a point | 83 to 93 MB with up to 800 songs seen |
| Memory on a Retina screen, window of 1470 × 860 | about 175 MB |
| Size of the app | 7 MB |

The visualizer needs more of everything; how much depends on the visual and the size of the window.

### Build it on a Mac

You need Xcode and Blood 0.0.23 ([how to install Blood](https://blood-lang.org)).

    app/bloodify/build.sh          # makes out/Bloodify.app
    app/bloodify/release.sh        # packs it into out/release

## On Windows

<p align="center">
  <img src="docs/windows-liked.webp" alt="Liked Songs on Windows, with the queue on the right" width="900" />
</p>

| An artist's page | Albums, singles and what you liked |
| :---: | :---: |
| <img src="docs/windows-artist.webp" alt="An artist's page with the verified badge, monthly listeners and play counts" width="440" /> | <img src="docs/windows-albums.webp" alt="An artist's albums, singles and liked songs" width="440" /> |
| **About the artist** | **Now playing, with credits** |
| <img src="docs/windows-about.png" alt="Followers, monthly listeners, top cities, links and biography" width="440" /> | <img src="docs/windows-now.png" alt="The Now playing panel with lyrics, the artist, credits and the queue" width="300" /> |

There is no download for Windows yet, so you build it yourself.

### Build it on Windows

You need Windows 11 on an x86-64 processor with AVX2 (nobody has tried Windows 10), Blood 0.0.23, LLVM's `clang` and `lld-link`, and the C++ build tools of Visual Studio.

    git clone -b windows https://github.com/awesamarth/bloodify
    cd bloodify
    powershell -ExecutionPolicy Bypass -File app\bloodify\build.ps1      # makes out\Bloodify\Bloodify.exe

Start `out\Bloodify\Bloodify.exe`. Keep the folder together: the fonts and the icon beside it belong to it. If the compiler stops with `arena_out_of_memory`, Windows has too little memory left: close a few programs and run it again.

### What is different

It does what it does on the Mac, with Ctrl for ⌘ and F11 for full screen. Some things differ:

- The sign-in and Soloist's key are in `%LOCALAPPDATA%\Bloodify`, enciphered for your Windows account; so is everything else it keeps.
- Songs from folders: MP3, AAC and ALAC (`.m4a`), FLAC and WAV; not `.aac`, AIFF and CAF.
- Soloist needs no permission to be heard. While Bloodify plays its sound, Windows' volume mixer has it at nearly nothing: that is meant so.
- On battery the visualizer is drawn by the graphics chip of the screen it is on, so that a laptop's strong one can sleep.

Only on Windows:

- A small player that stays on top, buttons and progress on the taskbar, and an icon beside the clock
- Folders dropped on the window are added to your songs
- Keys that work in any program, with Ctrl Alt: → and ← for the next song and the one before, Space to play, ↑ ↓ for the volume, L to like, V for the visualizer, T to stay on top
- The visualizer rests while a game has the full screen
- WASAPI exclusive mode, off at first; an output that refuses it plays in the usual way
- `now_playing.txt` and `now_playing.json` in `%LOCALAPPDATA%\Bloodify`, for OBS and Rainmeter
- Discord Rich Presence, with the ID of a Discord application of your own in `%LOCALAPPDATA%\Bloodify\discord_id.txt`

Measured on a laptop with an i7-12700H and an RTX 3060, in a real window: about 1 % of one core while playing, 5 % with the visualizer at 1904 × 1041, and 92 and 194 MB of memory.

### Tests on Windows

Please run these before you send a change. `blood`, `clang` and `lld-link` have to be on the PATH.

    blood test sound
    blood test librespot
    blood test soloist
    blood test visuals/d3d
    blood test app/wire
    blood test app/bloodify

GitHub runs the same ones, and builds the program, for each pull request against `windows`.

## Skipping fast

You can press Next as often and as quickly as you like: Bloodify plays the song you stop on.

Every song of Spotify's is locked, and Spotify gives out the key for each. Ask for too many at once and it gives none for a while, to any player built this way. Bloodify used to ask for every song you passed, so skipping quickly could stop the music. Now it asks for few:

- While you skip, only the picture and the name change. The song is asked for when you stop for a third of a second.
- Songs you passed are taken out of the line. Only the one you stopped on and the one after it are opened.
- Keys are half a second apart, and those it has are remembered until you close Bloodify, never on the disk.
- If Spotify still wants a pause, only the new song waits. Your library, search and lyrics go on.

This does not lift Spotify's limit; it stays below it.

## Which accounts can play

| Your account | Spotify's songs | Songs from your folders |
| --- | --- | --- |
| Premium | Yes | Yes |
| Premium, but closed by Spotify for players like this one | With Spotify's player, see below | Yes |
| Free | No | Yes, without signing in |

Spotify is closing the way Bloodify gets songs, account by account. Every player built on librespot has [the same problem](https://github.com/librespot-org/librespot/issues/1649). On an account it has reached, you can sign in and see your library, but Spotify gives no keys, even with Premium. It isn't a ban, and Spotify's own apps keep working. Most people never need what follows: if your songs play, you are done.

When Spotify refuses a song, Bloodify tries these by itself, in this order:

1. The same song from your own folders.
2. Spotify's player, if you have set it up.
3. A short preview from iTunes or Deezer. That is an excerpt, not the whole song.

### Spotify's player

For whole songs on a closed account there is **Settings › Spotify's player**. Songs then play through [Spotify Soloist](https://developer.spotify.com/documentation/soloist), Spotify's own small player, beside Bloodify. You set it up once:

1. Make a free key on [Spotify's page](https://developer.spotify.com/dashboard/soloist) and copy it. Bloodify takes it from the clipboard as you come back, or you paste it. It stays in your Keychain; on Windows it is enciphered for your account.
2. Bloodify downloads Soloist from Spotify.
3. Choose "Bloodify" once among the devices in Spotify's app, on the same network.
4. On a Mac, allow System Audio Recording, if you want the visualizers and the equalizer. Only Soloist is heard, and nothing is recorded. Windows doesn't ask.

It needs Premium, takes some more memory, and Spotify may refuse single accounts there too.

## Keys

On Windows it is Ctrl for ⌘, and F11 for full screen.

| | |
| --- | --- |
| Space | play and pause |
| ⌘ ← ⌘ → | the song before, the next song |
| ← → | 5 seconds back, 5 on |
| ⌘ ↑ ⌘ ↓ | louder, quieter |
| ⌘ K | every command, every playlist |
| ⌘ L or / | search |
| ⌘ F | find in this list |
| V | the visualizer, and back |
| L Q E P | lyrics, queue, equalizer, now playing |
| S R M | shuffle, repeat, mute |
| A | add the song to a playlist |
| ⌘ N | new playlist |
| ⌘ [ ⌘ ] | back, forward; the side buttons of a mouse too |
| ⌘ Z ⇧ ⌘ Z | undo, redo |
| ⌘ 1 ⌘ 3 ⌘ 4 | Home, Liked Songs, On This Mac |
| ⌘ + ⌘ − ⌘ 0 | larger, smaller, as it was |
| ⌃ ⌘ F | full screen |
| ? | all keys |

## Privacy

There are no trackers. How many songs you played, and for how long, is counted on your computer only; a Private Session stops that.

The app talks to Spotify's servers, with one exception: when Spotify refuses a song's key and there is neither a copy in your folders nor Soloist, it looks for a preview by sending the song's title and artist to Apple's iTunes search, and then to Deezer's.

## How it is put together

It is written in [Blood](https://blood-lang.org), including the Spotify connection and the Ogg Vorbis decoder. The parts only the system offers (sound output, the safe place for the sign-in, media keys) are C, and Objective-C on the Mac.

[app/bloodify](app/bloodify/README.md) tells how the app is put together. The parts are packages of their own: [librespot](librespot/README.md) (Spotify), [vorbis](vorbis/README.md) (the decoder), [sound](sound/README.md) (speaker, equalizer, files on the Mac) and [visuals](visuals/README.md).

## Licence and thanks

MIT, see [LICENSE](LICENSE). The Spotify part is a rewrite of [librespot](https://github.com/librespot-org/librespot) and learned from [Spotifast](https://github.com/crmne/spotifast), [Psst](https://github.com/jpochyla/psst) and [SpotifyScraper](https://github.com/AliAkhtari78/SpotifyScraper). [NOTICE](NOTICE) names everything it is built from.

Spotify is a trademark of Spotify AB.
