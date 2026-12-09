# Test media

A small, freely licensed pack for testing the speaker, the display and the
decoders on the S7 port. It is **not** Apple's content and is safe to keep in
this repository.

## Music (`music/`, AAC-LC / MP3, **48 kHz** stereo)

| File | Track | Artist | Length | License |
| --- | --- | --- | --- | --- |
| `00-speaker-test.wav` | 440 Hz tone (PCM WAV) | generated with `ffmpeg` | 5 s | CC0 |
| `01-true-feelings.m4a` / `.mp3` | True Feelings | Radio Hummingbird | 15 s | CC0 |
| `02-joyeux-anniversaire.m4a` / `.mp3` | Joyeux Anniversaire | Comme Jospin | 30 s | CC0 |
| `03-gran-vals.m4a` / `.mp3` | Gran Vals | Francisco Tárrega, played by Joni Ikäläinen | 3:02 | Public domain |

Sources (Wikimedia Commons):

- <https://commons.wikimedia.org/wiki/File:RADIO_HUMMINGBIRD_-_161_-_true_feelings.ogg>
- <https://commons.wikimedia.org/wiki/File:Comme_Jospin_-_09_-_Joyeux_Anniversaire.ogg>
- <https://commons.wikimedia.org/wiki/File:Francisco_T%C3%A1rrega_-_Gran_Vals.ogg>

The originals were Ogg Vorbis. They are shipped as **AAC-LC in M4A with
`+faststart`** and as an **MP3 fallback**. Both are 48 kHz, 16-bit stereo
because `gpu/hakios-audio/hakios.audio.h` advertises exactly
`HAKIOS_AUDIO_RATE` = 48000 Hz for the speaker, and keeping the file at the
device rate removes one resampling step from the path. The M4A files are also
`+faststart` so Safari can start before the whole file arrives.

The 5-second WAV tone is the first thing to try when the speaker is silent: it
needs no AAC/MP3 decoder at all.

## Photos (`photos/`, baseline JPEG, sRGB)

| File | Subject | Photographer | Source |
| --- | --- | --- | --- |
| `01-canoe.jpg` | canoe at sunset (1400×1050) | Michael Quinn | <https://unsplash.com/photos/scwYrU5hCSM> |
| `02-mountain.jpg` | mountain lake (1400×1050) | Paul E. Harrer | <https://unsplash.com/photos/TI-B-TNYJMU> |
| `03-beach.jpg` | beach and cliffs (1400×1050) | Rob Bye | <https://unsplash.com/photos/Kc7xqFTtcc4> |
| `04-woman-portrait.jpg` | portrait at sunset (1050×1400) | Julia Caesar | <https://unsplash.com/photos/3-3k_sYEJ1s> |

Downloaded through [Lorem Picsum](https://picsum.photos/) (Unsplash License:
free to use, no attribution required; credited here anyway).

The files are **baseline** (non-progressive) JPEGs, stripped of EXIF, with
4:2:0 chroma. `photos/thumbs/` holds 700 px versions for the gallery grid.
Baseline JPEG avoids Safari's progressive-image path, which was crashing on the
port when a photo was opened as a raw image document.

The gallery no longer navigates to the `.jpg` (and no longer navigates at all):
tapping a thumbnail opens an overlay in `index.html` and loads the **700 px
thumbnail**, the exact size that already renders in the grid. The 1400 px file
is only loaded when the "full size" link or the in-overlay zoom is used.
`viewer.html?p=photos/...` still exists for direct links and does the same
thing (thumbnail first, full file on tap). This keeps every photo path away
from both a document navigation and a larger decode, the two things that were
failing on the device.

## Audio and photo pages are separate

`index.html` contains **no `<audio>` element** on purpose. On 2026-12-08 the
device loaded the old combined page, thumbnails appeared, and nothing played;
individual photos then did not open. `mediaserverd` on this port crashes with
`no EAGLContext given`, and a crashing audio server must not be able to take
the photo gallery down with it. Audio now lives in `audio.html` (one player,
one track, explicit `error.code` reporting, a PCM WAV first) and the gallery
has no media element at all.

`diag.html` is a one-tap self-test: it reports the user agent, does `Range:
bytes=0-1` fetches for each format, decodes the thumbnail and the full JPEG,
prints `canPlayType` for `audio/mp4`, `audio/mpeg`, `audio/wav` and
`audio/x-wav`, and probes the on-device installer on
`http://127.0.0.1:8081/health`. If something still fails on the phone, that
page says which layer failed without needing a PC. The installer probe matters
because the daemon logged `ready` on 2026-12-08 but no request ever arrived:
if the probe succeeds, Safari can reach loopback and the address bar was the
problem; if it fails, the request never leaves the browser process.

On 2026-12-09 that page reported `installer 127.0.0.1:8081: reached`, and
`audio.html` still failed with `MEDIA_ERR_SRC_NOT_SUPPORTED` (code 4) for the
WAV, AAC and MP3 while the server log showed a `206` for each. The ring shows
why: `mediaserverd` allocates a 1024x768 `'420f'` surface for the media
element and then crashes at `pc 0x0` after four `no EAGLContext given` lines
(`SWEET SURF` returns success; the GL call is the null one). `audio.html`
therefore has a second, independent path: **WebAudio** (`fetch` +
`decodeAudioData` + `AudioBufferSourceNode`) plus a 440 Hz oscillator. Neither
uses the media element's video surface. If WebAudio plays, the file and the
HAL are fine and the `<audio>`/`mediaserverd` video path is the blocker.

## Playing them

The reliable path on this port is **Safari over the LAN**:

```sh
./tools/serve-test-media.sh
# Open the printed http://<PC-IP>:8080/ address in Safari on the S7.
```

`tools/serve_media.py` answers **Range** requests (`206 Partial Content`),
which iOS Safari needs before it will open an `<audio>` element; Python's stock
`http.server` does not, and the player reported "error" with files that were
perfectly valid. The server also sets `audio/mp4`, `audio/mpeg`, `audio/wav` and
`image/jpeg`, keeps HTTP/1.1 alive, and disables directory listings. Check it
without the phone:

```sh
curl -sI -H 'Range: bytes=0-1023' http://127.0.0.1:8080/music/01-true-feelings.m4a
# HTTP/1.1 206 Partial Content, Content-Range: bytes 0-1023/262799
```

The same files can be copied into the drop zone (they land in
`/private/var/herolte/media/`):

```sh
python3 tools/herolte-drop.py adb ... media/index.html=media/index.html \
  media/music/01-true-feelings.m4a=media/music/01-true-feelings.m4a
```

iOS's Music and Photos apps keep their own databases
(`MediaLibrary.sqlite`, `Photos.sqlite`); files copied next to them are not
imported automatically. The drop copy is for iSH, a future file manager, or
for a later import hook.
