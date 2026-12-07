# Test media

A small, freely licensed pack for testing the speaker, the display and the
decoders on the S7 port. It is **not** Apple's content and is safe to keep in
this repository.

## Music (`music/`, AAC/M4A, 44.1 kHz stereo)

| File | Track | Artist | Length | License |
| --- | --- | --- | --- | --- |
| `01-true-feelings.m4a` | True Feelings | Radio Hummingbird | 15 s | CC0 |
| `02-joyeux-anniversaire.m4a` | Joyeux Anniversaire | Comme Jospin | 30 s | CC0 |
| `03-gran-vals.m4a` | Gran Vals | Francisco Tárrega, played by Joni Ikäläinen | 3:02 | Public domain |

Sources (Wikimedia Commons):

- <https://commons.wikimedia.org/wiki/File:RADIO_HUMMINGBIRD_-_161_-_true_feelings.ogg>
- <https://commons.wikimedia.org/wiki/File:Comme_Jospin_-_09_-_Joyeux_Anniversaire.ogg>
- <https://commons.wikimedia.org/wiki/File:Francisco_T%C3%A1rrega_-_Gran_Vals.ogg>

The originals were Ogg Vorbis; they were transcoded to AAC so iOS and Safari
can play them without an extra codec.

## Photos (`photos/`, JPEG, sRGB)

| File | Subject | Photographer | Source |
| --- | --- | --- | --- |
| `01-canoe.jpg` | canoe at sunset | Michael Quinn | <https://unsplash.com/photos/scwYrU5hCSM> |
| `02-mountain.jpg` | mountain lake | Paul E. Harrer | <https://unsplash.com/photos/TI-B-TNYJMU> |
| `03-beach.jpg` | beach and cliffs | Rob Bye | <https://unsplash.com/photos/Kc7xqFTtcc4> |
| `04-woman-portrait.jpg` | portrait at sunset (1200×1600) | Julia Caesar | <https://unsplash.com/photos/3-3k_sYEJ1s> |

Downloaded through [Lorem Picsum](https://picsum.photos/) (Unsplash License:
free to use, no attribution required; credited here anyway).

## Playing them

The reliable path on this port is **Safari over the LAN**:

```sh
./tools/serve-test-media.sh
# Open the printed http://<PC-IP>:8080/ address in Safari on the S7.
```

`index.html` is a small gallery with an audio player per track and the photos.
The speaker and the GPU/display are the same paths Music.app and Photos.app
use, so this tests the hardware even if those apps cannot import loose files.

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
