# InkFollowPoint firmware

This is the firmware of [InkFollowPoint](../../../InkFollowPoint): the reader follows an audiobook that plays
on a phone, turns the pages by itself and marks the sentence that is being spoken.

![The reader next to the phone: a frame on the reader follows the words the audiobook speaks, and the page turns by itself](../../../InkFollowPoint/raw/main/docs/media/demo-follow.gif)

It is a fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader): CrossPoint with
its full history, plus one feature, **follow mode**. This page says what was changed in CrossPoint to get
there. Everything else about the firmware is CrossPoint's, and its own README is kept unchanged as
[README-CROSSPOINT.md](README-CROSSPOINT.md).

The downloads, the companion app for the phone, the converter for the books and the setup guide are in the
[InkFollowPoint](../../../InkFollowPoint) repository. This firmware alone does nothing new; it needs the app
and a converted book.

## In short

- The fork is based on CrossPoint 2.1.0-rc, commit `a2b0d48`. Its work is on the branch `inkfollowpoint`;
  [this comparison](../../compare/a2b0d48b0...inkfollowpoint) shows every commit and every changed line.
- It touches 26 of about 1,200 files, adds 2,612 lines and removes 25. (Not counted: this page, and
  CrossPoint's README under its new name.)
- 1,983 of the added lines are in 14 new files; 629 are additions to 12 existing files.
- About a third of the added lines, 904, are tests that run on a computer and never reach the reader.
- Everything the fork adds is inside `#if INKFOLLOWPOINT`. Only the three X4 Pro build environments set that
  flag. For every other device, and without the flag, the source builds plain CrossPoint.
- It is built and tested for the Xteink X4 Pro only, and it is early work: tested by one person on one
  device.

## What you notice on the reader

- A book that carries a time table (made by the InkFollowPoint converter) has one more entry in the reader
  menu, **Follow Audiobook**. Every other book has the menu it always had.
- While follow mode is off, the reader behaves like CrossPoint. The added code does nothing until follow
  mode is switched on, apart from checking, when a book is opened, whether it has a time table.
- The settings have no "Check for Updates". "SD Card Firmware Update" is where it was.
- The firmware version the reader shows carries `ifp` and the commit that was built, for example
  `2.1.0-rc+ifp-3b5543e`.

## What was added

1. **A small library, `lib/FollowAlong`,** with three parts that know nothing about the rest of the firmware:
   reading and searching the time table inside the book, decoding the 16-byte message the phone sends, and
   the Bluetooth link to the phone (the reader scans, connects, subscribes; it never advertises).
2. **Follow mode for one open book** (`src/activities/reader/FollowMode.cpp`): it puts the time table and
   the link together and answers "where is the voice now".
3. **The reader screen** (`EpubReaderActivity.cpp`) asks follow mode several times a second, turns to the
   page that holds the spoken sentence, draws the mark, and lays out the start of the next chapter ahead of
   time so the change of chapter does not wait.
4. **The menu entry** "Follow Audiobook" with its on and off state, and seven new texts in English and German.
5. **One new drawing function** in `GfxRenderer` that writes part of the page into the panel's gray planes,
   for the gray mark.
6. **A few lines in `main.cpp`** that keep CrossPoint's Bluetooth page turner, Wi-Fi, sleep and CPU scaling
   away from the radio while follow mode has it.
7. **Two tests that run on a computer:** one checks that CrossPoint's chapter parser counts text exactly
   like the converter does, the other feeds the time table reader and the message decoder valid and damaged
   input.

## What was taken away

One thing. CrossPoint's settings have an entry "Check for Updates" that downloads and installs CrossPoint's
newest release. In this fork that would replace InkFollowPoint with plain CrossPoint without saying so. The
entry is left out (four lines in `SettingsActivity.cpp`); the update code itself is untouched and unused.
Updates, and the way back to CrossPoint, go through the SD card.

The 25 removed lines are lines that had to change shape, for example function signatures that got a
parameter.

## What was not touched

- The start of the firmware, the partition layout and the update from the SD card. That is why going back
  to CrossPoint works the same way as getting here.
- Settings and their file, the book cache, reading positions, and every file format on the SD card. Follow
  mode keeps no setting and writes no file of its own, with one exception: it appends its measurements to
  `inkfollowpoint-log.txt` if you put a file of that name on the card.
- The display driver, the fonts, the layout of pages. The mark is drawn with CrossPoint's ordinary drawing
  functions, plus the one new function for the gray planes.
- CrossPoint's Bluetooth page turner. Follow mode has its own small Bluetooth code and only makes sure the
  two never use the radio at the same time.
- Wi-Fi, sync, the web server, plugins, all other screens.

## Every file

| File | New or changed | Lines added / removed | What |
| --- | --- | --- | --- |
| `lib/FollowAlong/src/FollowLink.cpp` | new | 311 / 0 | The Bluetooth link to the phone |
| `lib/FollowAlong/include/FollowLink.h` | new | 92 / 0 | |
| `lib/FollowAlong/src/FollowState.cpp` | new | 42 / 0 | Decoding the phone's 16-byte message |
| `lib/FollowAlong/include/FollowState.h` | new | 33 / 0 | |
| `lib/FollowAlong/src/FollowTimeTable.cpp` | new | 128 / 0 | Reading and searching the time table |
| `lib/FollowAlong/include/FollowTimeTable.h` | new | 72 / 0 | |
| `lib/FollowAlong/library.json` | new | 11 / 0 | Declares the library to the build |
| `src/activities/reader/FollowMode.cpp` | new | 289 / 0 | Follow mode for one open book, and its figures for the measurement file |
| `src/activities/reader/FollowMode.h` | new | 103 / 0 | |
| `test/follow_offsets/FollowOffsetsTest.cpp` | new | 165 / 0 | Host test against the converter |
| `test/follow_offsets/CMakeLists.txt` | new | 51 / 0 | |
| `test/follow_table/FollowTableTest.cpp` | new | 650 / 0 | Host test: time table and message, also with broken input |
| `test/follow_table/CMakeLists.txt` | new | 31 / 0 | |
| `test/follow_table/stubs/Logging.h` | new | 5 / 0 | Empty log macros for the host test |
| `src/activities/reader/EpubReaderActivity.cpp` | changed | 450 / 17 | The reader screen: asking follow mode, turning to the page, drawing the mark, laying out the next chapter ahead, stopping before sleep and Wi-Fi |
| `src/activities/reader/EpubReaderActivity.h` | changed | 48 / 0 | |
| `src/activities/reader/EpubReaderMenuActivity.cpp` | changed | 20 / 3 | The menu entry "Follow Audiobook" |
| `src/activities/reader/EpubReaderMenuActivity.h` | changed | 11 / 3 | |
| `src/activities/settings/SettingsActivity.cpp` | changed | 4 / 0 | Leaves the online update out of the settings |
| `lib/GfxRenderer/GfxRenderer.cpp` | changed | 38 / 0 | One new drawing function for the gray mark |
| `lib/GfxRenderer/GfxRenderer.h` | changed | 6 / 0 | |
| `src/main.cpp` | changed | 31 / 2 | Keeps page turner, Wi-Fi, sleep and CPU scaling off the radio while follow mode has it |
| `lib/I18n/translations/english.yaml` | changed | 8 / 0 | Seven new texts |
| `lib/I18n/translations/german.yaml` | changed | 8 / 0 | The same in German |
| `platformio.ini` | changed | 3 / 0 | The build flag, in the three X4 Pro environments |
| `test/CMakeLists.txt` | changed | 2 / 0 | Registers the two host tests |

## Building

The fork builds like CrossPoint, with PlatformIO:

```sh
git clone --recursive <this repository>
CROSSPOINT_RC_HASH="ifp-$(git rev-parse --short=7 HEAD)" pio run -e x4pro-gh_release_rc
# result: .pio/build/x4pro-gh_release_rc/firmware.bin
```

`CROSSPOINT_RC_HASH` ends up in the version the reader shows, so the reader itself says which build it runs.
Ready-made builds are on the [Releases](../../../InkFollowPoint/releases) page of the InkFollowPoint
repository. Install the file from the SD card: Settings, General, "SD Card Firmware Update".

The two host tests:

```sh
cmake -S test -B build/test -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/test --target FollowOffsetsTest FollowTableTest
build/test/follow_offsets/FollowOffsetsTest
build/test/follow_table/FollowTableTest
```

## Going deeper

How follow mode works inside (the radio, the timing, finding the page, drawing the mark, the two grays) is
described in [docs/firmware.md](../../../InkFollowPoint/blob/main/docs/firmware.md) of the InkFollowPoint
repository, together with the [message format](../../../InkFollowPoint/blob/main/docs/protocol.md) and the
[time table format](../../../InkFollowPoint/blob/main/docs/timetable-format.md).

## Licenses

The additions carry the same licenses as the rest of this repository: see `LICENSE` and the folder
`licenses`. As with CrossPoint's own builds, a firmware build is GPLv3 as a whole. CrossPoint is not
affiliated with InkFollowPoint.
