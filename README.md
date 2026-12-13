# PicoTube - video for the MSX2 with a PicoVerse 2350

A video player for the MSX2, built the PicoAmp/PicoSing way: the work happens
outside the MSX (in PicoAmp for Windows and in the cartridge's RP2350); the
MSX2 only copies finished pictures into the VDP and shows them.

| --- | --- |
|---|---|
| <img width="1780" height="1056" alt="1" src="https://github.com/user-attachments/assets/7ade4c12-485d-4365-a107-7d9428ec6511" /> | <img width="1600" height="900" alt="3 1 menu" src="https://github.com/user-attachments/assets/31f5b419-b3dd-4452-8550-86792dccfba8" /> |

| --- | --- |
|---|---|
| <img width="1600" height="900" alt="3  covers" src="https://github.com/user-attachments/assets/715d60b7-cf1b-4e02-9e9f-b26e5a904378" /> | <img width="1600" height="900" alt="4  list" src="https://github.com/user-attachments/assets/f872b8d9-fbdb-4fc0-91fc-05acfbdf36a1" /> |

| --- | --- |
|---|---|
| <img width="2000" height="1126" alt="3  wifi speed" src="https://github.com/user-attachments/assets/711a47ea-8aa3-4c2a-bf0a-2c8d4f4b5ae6" /> | <img width="2000" height="1126" alt="3  usb speed" src="https://github.com/user-attachments/assets/c3744030-b4c0-4862-84c0-2060ffeb61dd" /> |

| --- | --- |
|---|---|
| <img width="1716" height="1016" alt="4 playing" src="https://github.com/user-attachments/assets/a13bd063-0a1b-41ba-a38c-7ff0e4e7aa80" /> | <img width="1676" height="1011" alt="5 playing" src="https://github.com/user-attachments/assets/0e06c346-bf05-405c-850e-135b57e9c4d6" /> |


**Version 1.14: a player like PicoAmp,** movies from the microSD card and the
network, and the PC's screen.

The combined firmware (`bin/picoamp-picotube*.uf2`) now holds **PicoAmp v1.17** (PicoTube 1.14
unchanged): PicoAmp's **K** page is the game link's whole menu on the MSX, with PicoAmp for Windows
(the game, the machine, the emulator, the extras; the game plays on the PC with the MSX as its
keyboard and joysticks). See [msx-picoplay-picoamp](https://github.com/Jzzy-dev/msx-picoplay-picoamp).

New in 1.14:
- **Bigger pictures.** **V** now has SCREEN 8 at 128 x 106, 140 x 116, 156 x 128 and 172 x 140,
  and SCREEN 5 at 128 x 106, 192 x 144, 212 x 158, 232 x 174 and 252 x 192 (each step 10% wider
  and taller), best over the USB cable. A big picture sits in the middle of the space between the
  progress bar and the spectrum. For the room, the cartridge now has two frame slots instead of
  three, for every movie (as smooth in the tests); one firmware for all sizes.
- **AAC sound.** PicoAmp for Windows can keep YouTube's AAC sound as it is (S: AAC, the default
  over the USB cable) instead of making MP3; the cartridge decodes it (the Helix AAC decoder,
  `pico/lib/helixaac`). **Better sync:** the picture now leads by the time the MSX takes to copy
  it, so sound and picture meet.
- **PicoAmp's big folders:** a folder of PicoAmp on the PC comes 32 at a time (More, Previous
  ones), and **O** sorts it: by name, date added, size, length or the screen (PicoAmp sorts the
  whole folder). The last column shows the date or the screen then.
- **E: made anew.** On a YouTube video, E asks, then the PC makes it again with the choices
  shown (R V L S); its old copy in the PC's History is replaced.
- PicoAmp for Windows 1.14: YouTube sign-in (Firefox cookies or a cookies file), Deno or Node for
  yt-dlp, its movie window sorts by a click on a column's heading. `bin/picoamp-picotube*.uf2`
  hold PicoAmp v1.14, with AAC for music and internet radio.

New in 1.13:
- **YouTube as a preview.** Over the USB cable a YouTube video now plays at MAX and with
  128 kbit/s sound by default. PicoAmp for Windows makes it in `Videos\PicoTube\History`
  and keeps only the last 5 there. **G** keeps the one that plays (or one of History's) for
  good in the movie folder. If it still plays, the move waits until it stops, ends or
  another one starts.
- **The history:** the last 50 played (card, PC, server, YouTube), kept on the card
  (`/PICOTUBE/HISTORY.TXT`), with a KEPT mark. **D** takes one out; clearing it all asks first.
- **Favourites:** `*` or `8` on a movie (in the browser or while it plays) turns it on or
  off; the Favourites list is at the top of the browser (`/PICOTUBE/FAVS.TXT`).
- **The covers:** **C** in YouTube's results shows them as covers in SCREEN 8 (9 a page),
  each with its title in PicoTube's own narrow letters (3 x 6) and its length at the bottom
  right. SPACE, + - and M still work for the movie that plays.
- **The queue and playlists.** **U** on a movie puts it in the queue (up next): at a movie's
  end, or with N, the queue's first plays and leaves the queue. **I** puts it in a playlist
  (I again: the next playlist, or a new one; ENTER: yes). Playlists are M3U files on the card
  (`/PICOTUBE/LISTS`). ENTER in one plays from there on, one after another (H shuffles, R
  repeats); `,` `.` move a movie up or down and D takes it out. A playlist can be renamed or
  deleted, and the queue saved as a playlist. Any `.M3U` / `.M3U8` on the card opens as a
  playlist. The PC's (`Videos\PicoTube\Playlists`) show at the end of the playlists, and
  ENTER copies one onto the card (the movie folder's .PTV movies, YouTube links, servers).
- The help has a third page about the queue and playlists. Card writes no longer freeze
  (FatFs's long names on the stack, no clock).

New in 1.12: **PicoAmp and PicoTube in one firmware.** `bin/picoamp-picotube_wifi.uf2`
(with the ESP-01) and `bin/picoamp-picotube.uf2` hold both: the MSX boots into PicoAmp;
PicoAmp's **Y** restarts the cartridge as PicoTube and PicoTube's **A** (player and browser)
back again. The screen goes dark for about 2 seconds, then the MSX resets into the other one.
Switching the MSX off and on starts PicoAmp; its reset button keeps the one that runs. The PC's
address is kept in a new place there (type it once more). Building: see below. And **a quieter
cartridge:** the high "cricket" tone some MSXes let into their sound (another pitch for every
screen) is gone: the MSX waits for its frame interrupt when there is nothing new instead of
asking the cartridge again and again, and the cartridge's second core rests between its rounds
while nothing plays or loads, as PicoAmp's does.

New in 1.11: **a title film at the start.** The first time the player starts, it plays
"MSX Music Video, BY JZZY & CLAUDE" (WELCOME in the top line): a SCREEN 8 close-up of
eyes that blink quickly and smile, with a short cheerful jingle, about 2 seconds and a
fast fade, half a second after the screen is up (so the blink is not missed); at its
end straight on to the browser. Any key or click goes on at once. It is a normal PTV kept in
the firmware's flash (`assets/TITLE.PTV`, 84 KB; `tools/title2c.py` makes
`pico/title_ptv.c` from it) and played from memory. `assets/title_make.py` (the blink and
smile, from `assets/title_photo.jpg`: a Pexels photo by Vovan Gord, free to use) and
`title_jingle.py` made it; PicoAmp converted it (s8, brightness +1). Another film:
replace TITLE.PTV, run title2c.py, build. The simulator skips it unless SIM_TITLE=1.

New in 1.10.1: 1.10 froze at its first screen on the cartridge: its new buffers left
the heap about 3 KB, too little for the sound's I2S buffers and FatFs's long names, and
the SDK stops the app's core when memory runs out (the MSX's own mouse pointer still
moved). The key-picture list is now 512 (a longer movie keeps every 2nd, 3rd ...: still
seekable all through), which gives the heap 7 KB, and the build reserves 6 KB of it
(PICO_HEAP_SIZE), so a later build that leaves less fails to link instead.

New in 1.10: **the browser's order:** the network always first, then ".." (up),
then the card's other partitions, then the folder's own folders and movies.
**A long pause:** a movie over the network that was paused for long (PicoAmp, or
any server, gives up on a reader that stays quiet; with the ESP-01 after about
10 s) went on only for what was on its way and then stopped; now a stream that
ends before the movie's end is asked for again from where it was (Range), a few
times. **PicoAmp's table** shows, under "Show:", the card's list, a folder on the
PC (into folders, up; a movie into the card's list, into the recycle bin), or the
PicoVerse's card itself over the USB cable (its partitions and folders; a movie
deleted from it): between its requests the cartridge asks PicoAmp ([0xC0]) for a
question about its card and tells the answer ([0xC1]), a few movies at a time,
each with its screen, sound, limit, KB/s and link.

New in 1.9: **the whole card.** Its top lists /MOVIES (and /PICOTUBE) first,
then the card's **other partitions** ("Partition 2: GAMES", its label; the MBR's
partitions 2-4, FAT or exFAT), then its folders; a folder with more than 29 shows
them a page at a time ("More" / "Previous ones"). Folders are hidden only by name
(".", "System Volume Information", "$RECYCLE.BIN") and the system flag: 1.8 also
hid a folder with the hidden flag and stopped reading a big top early, which is
why /MOVIES could be missing. **The USB cable for F too:** a fetch that began
over the WiFi, before the cable greeted, is carried on over the cable from where
it was (its .part); the progress line says USB or WIFI. The cable takes over only
between two requests, never inside one. **Where a movie came from:** a movie made
from a link (YouTube ...) has a 'U' packet after 'N' with that link (older
players skip it). PicoAmp's list for the card is now a table (name, size,
screen, sound, limit, KB/s, state, original) in a window you can make bigger; a
double click on a YouTube one opens it on the PC, a right click copies its link
(or Ctrl+C), shows the file or removes it.

New in 1.8: **a note in each movie** of how it was made (an 'N' packet after
'M': the sound's kbit/s, the limit's KB/s or none, KB a second on average, the
light; older players skip it). The browser's bottom line shows it for the movie
under the cursor (SCREEN 8 128X106, SOUND 96 KBIT/S, WIFI LIMIT 64 KB/S, 52 KB/S
ON AVERAGE), on the card and from PicoAmp on the PC; PicoAmp's list for the card
shows it too. YouTube's **R** has **MAX** (no limit: for the USB cable, where it
starts). PicoAmp's list for the card has **Add...**: movies made before, from
anywhere on the PC.

New in 1.7: **the USB cable.** A USB cable from the PicoVerse to the PC, and
PicoAmp for Windows (1.7's) becomes the cartridge's network: everything PicoTube
does over its WiFi (the movies on the PC, YouTube, the media servers, the PC's
screen) goes through the cable instead, at about 1 MB a second instead of the
ESP-01's 75 KB (its serial line to the ESP, 859 kbaud, is that limit, not the
WiFi). Nothing to set: when PicoAmp runs, the cartridge's USB serial port is
opened (PicoAmp looks for it all the time), they greet each other and the cable
takes over; close PicoAmp or pull the cable and the WiFi is used again. The
browser says so: "THE NETWORK (THROUGH THE USB CABLE)", and the WiFi test is then
the cable's speed test. Over the cable the PC's address can be PicoAmp's own:
127.0.0.1 and its port. **Power:** the MSX powers the cartridge, and USB brings
the PC's 5 V too; check that your PicoVerse can take both at once (a diode on its
USB power) before you plug a cable in while it is in a running MSX.

New in 1.6: the whole card (".." above /MOVIES, its folders); **D** deletes a
movie (on the card, or into the PC's recycle bin); a **KB/S** column (green fits
the WiFi, orange stutters); YouTube's list: **R** the WiFi's limit (64/48/32),
**V** the screen, **L** the light, **S** the sound for the movie the PC makes, and
pages of 15 (**N** / **P**); ESC in the player opens the browser; the help has a
second page (the quality); the menu always in PicoAmp's colours. PicoAmp for
Windows: a tick to put each new movie in the card's list without asking.

New in 1.5.1 (PicoAmp for Windows and the tools): **a limit for the WiFi.** A movie
needs its size over its length (a busy SCREEN 8 one 90-120 KB/s, more than the
cartridge's WiFi gives, about 75). The movie window's **For** (and `ptv_convert.py
--wifi`, `ptvenc -r`) keeps a movie at most 64 KB a second (or 48, or no limit for
the card): in busy scenes the picture before stays a moment instead of a new one.
On by default (64); the movies PicoTube asks for from YouTube always have it.

New in 1.5: **the WiFi test** (the browser: Network, WiFi test): how long the PC
takes to answer, and 20 seconds of downloading from PicoAmp for Windows, a bar a
second (KB/s now, the average, the lowest and highest), against what the last movie
the cursor was on needs (its size over its length: a yellow line). In the network's
lists the status line says what the movie under the cursor needs. (The ESP-01's
firmware does not tell the signal's strength, so the speed is the measure.)

New in 1.4: **YouTube from the MSX.** In the browser, Network, **YouTube**: type
words or a link (or nothing: the link on the PC's clipboard); PicoAmp for Windows
searches with yt-dlp and lists the videos with their length. Choose one: the PC
fetches it and makes its movie (the sound at 96 kbit/s), and PicoTube starts it
as soon as the PC is safely ahead, while the rest is still being made (no seeking
until it is done; the movie stays in the PC's movie folder). Also there: **The
PC's screen** (the menu's W, without going through the menu). PicoAmp for Windows
needs this version's patch (its Y window's sound is 96 kbit/s by default now too).

New in 1.3: the mouse, as in PicoAmp (either port: the bottom row, SHF / REP /
EQ / VOL, the volume blocks, the seek bar, the time, the title, the picture, the
spectrum; the browser's entries: click to choose, again to open; the right button:
the browser, back). PicoAmp's **?** and **X** boxes at the top right: **?** the help
page (all the keys and the mouse), **X** the menu. ESC no longer leaves the player.
At a movie's end the next one plays (SHF: at random; REP: the list again), also when
the browser has gone elsewhere meanwhile; SPACE at the end plays it again.

New in 1.2: the browser in PicoAmp's colours (SCREEN 7, 85 columns, drawn by
the cartridge): navy, folders in yellow, movies in white, their length and size
in green, the one that plays marked green, a cyan cursor bar, what plays at the
bottom. The player sends two of its rows again each frame, round and round, so
a byte that went wrong on the way (a loose cartridge contact) does not stay.

New in 1.1: the player is the start screen (O opens the movies, ESC the
menu), it writes in the MSX's own font as PicoAmp does (the MSX hands it to
the cartridge at the start), with PicoAmp's big digits and control icons; and
no stray pixels any more (the frame interrupt's page flip could land in the
middle of a copy and send its next bytes elsewhere).

New in 1.0: the movies play in a player screen after PicoAmp (its colours, its
bottom row and keys, a spectrum or scope of the movie's sound below the
picture, a dark mode), and are chosen in a browser of their own in 80 (or 40)
columns, with each movie's length and size.

New in 0.9: a movie has its sound inside (one `NAME.PTV`; a separate MP3 only
when asked). **F** also plays movies over the WiFi, without copying them:
PicoAmp for Windows' movie folder and media servers (UPnP / DLNA) in the house.

New in 0.8: PicoAmp for Windows makes the movies (its movie window, **Y**: a
video file or a YouTube link) and sends them: on **F** the cartridge first
fetches what PicoAmp has for it over the WiFi to `/MOVIES`, then lists the card.

New in 0.7: **F** plays movies from the cartridge's microSD card, picture and
sound, with no WiFi or PC needed. A converter on the PC (`tools/`) makes them
from any video ffmpeg reads. Still is 0 by default again (S still changes it).

PicoTube shows the PC's screen, or one of
its windows (VLC, Media Player, YouTube in the browser ...), on the MSX,
through PicoAmp for Windows and the PicoVerse's WiFi. The sound stays on the
PC. The MSX's keys control the PC's player.

New in 0.6: PicoAmp keeps a pixel's colour while it is close enough ("still",
S, 1 by default: noise and the video file's compression no longer change
pixels); the MSX copies only the runs of bytes that changed (and of the text,
the characters), so calm video is much faster, above all in SCREEN 8.

New in 0.5: the MSX copies only the rows of the picture that differ from what
the VRAM page it writes shows (the cartridge keeps what each page shows), and
the top line shows where the time goes.

New in 0.4: PicoAmp takes the screen with Windows' Desktop Duplication (once a
picture, instead of GDI's slower read-back up to twice), and the top line shows
the PC's time a picture.

New in 0.3: only the part of a window that moves (the video, without the page
or the player's buttons around it); a contrast stretch per scene, with dark
scenes lifted, and keys for lighter / darker; SCREEN 5 large (192 x 144) and
SCREEN 8; the frame rate coming in and shown; a faster row copy on the MSX.

## Watching the PC

1. On the PC: PicoAmp for Windows with the PicoTube additions (`/video`), its
   MSX link on (**K**). It shows the PC's address there, e.g.
   `http://192.168.1.20:8765/`.
2. Flash `bin/picotube.uf2` on the PicoVerse 2350. The WiFi is the ESP-01's,
   with the settings it already has (as for PicoAmp and PicoSing).
3. On the MSX: **A** and type the PC's address (`192.168.1.20`, or as PicoAmp
   shows it). The cartridge keeps it.
4. **W**: the PC's screens and windows. Choose one with its number or letter.
   - Windows must be visible on the PC's screen; a covered part shows what
     covers it. For a video in the browser, its full screen with "the whole
     screen" works best.
5. While watching:
   - SPACE pause / play, left / right 10 seconds back / on, up / down the
     volume, N / P next / previous: on the PC's player, as PicoAmp follows it.
   - M: SCREEN 5 small, SCREEN 5 large, SCREEN 8 (in turn).
   - Z: the whole window, or only the part that moves (the start: after a few
     seconds of video PicoAmp finds the video in the window and zooms to it).
   - B / D: lighter / darker (-2 to +3, on top of the automatic contrast).
   - S: still, 0-3 in turn (0 at the start): how much a pixel may change before
     it gets a new colour. Higher sends fewer bytes (faster), but smears
     motion; 0 sends every change.
   - ESC: back to the menu.
   - The top line: IN (pictures a second from the PC), OUT (frames the MSX
     took), LOST (frames replaced before the MSX could take them) and MSX (its
     time to copy a frame), PC (its milliseconds a picture: taking the
     screen and making it). Below the picture what plays and its time. The
     bottom line: the mode and options, and BYTES (how much of the picture the
     MSX copied lately: what did not change is not copied again).
   - What limits it: IN well below 25 with PC near 40 ms or more: the PC.
     IN below 25 with PC low: the WiFi. OUT below IN with LOST: the MSX (its
     copy time says how much).

| Mode | Box | Colours | Bytes a picture |
|---|---|---|---|
| SCREEN 5 | 128 x 106 (16:9: 128 x 72) | 16 of 512, chosen per scene | 6.8 KB at most |
| SCREEN 5 large | 192 x 144 (16:9: 192 x 108) | the same | 13.8 KB at most |
| SCREEN 8 | 128 x 106 | the 256 fixed ones (3-3-2) | 13.5 KB at most |

SCREEN 5's 16 colours always include black and white (for the text). All
modes are dithered with a fixed 4 x 4 pattern, so still parts stay still.

## Movies: the browser and the player

PicoTube starts in the player (below). **O** there opens the browser
(SCREEN 7, PicoAmp's colours, 85 columns): where it is and how many movies at
the top, then the folders (`[name]`, yellow) and the movies (white) with their
length and size (green); the one that plays is green with a `>`; below, what
plays (or what is being fetched, or why something failed).

| Key | In the browser |
|-----|----------------|
| Up / Down, Left / Right | the cursor, a page |
| Enter | open the folder, play the movie |
| BS | the folder above |
| ESC | back to the player (a movie goes on meanwhile) |
| F | fetch what PicoAmp's movie window has for the card now (else only the first time) |
| ? | the help page |
| Space + - M | as in the player |

Leftover pixels that stay on real hardware: try the menu's **1** (? then T in the player) (speed test,
each run read back: OK or WRONG DATA). WRONG DATA there points at the cartridge's
contact: take it out, clean the edge, put it back.

The player (SCREEN 8, after PicoAmp): the title bar (PLAYING 2/5), the time
big in red, the name beside it (a long one stands still, then scrolls by
once), what plays (SD or NET, the pictures a second read / shown, for the
network how full its buffer is), the seek bar, the picture, the spectrum (24
bars, 60 Hz - 16 kHz, with peaks; or the scope) and the L / R levels, and
PicoAmp's bottom row: the controls, SHF, REP, EQ and its preset, VOL.

| Key | In the player |
|-----|---------------|
| Space | pause / play (stopped: play again) |
| S | stop |
| N / P | the next / previous movie of its list (SHF: at random; REP: from the start again at the end) |
| , / . (or Left / Right) | 10 seconds back / on (to the key picture before) |
| + or = / - (or Up / Down) | the volume |
| M | mute (the volume bar turns red) |
| H / R | shuffle / repeat |
| E | the equalizer's next preset (Flat, Rock, Pop, Jazz, Classic, Voice, Bass, Loud: PicoAmp's) |
| V | spectrum / scope / none |
| X | dark: only the picture (and the spectrum or scope, if on), on black |
| B | the background: PicoAmp's navy, black, blue, grey, green, red |
| K | the time counting down to the end (and back) |
| O | the browser (the movie plays on) |
| A | PicoAmp (only in `PICOAMP-PICOTUBE.UF2`, the firmware with both; also in the browser): the cartridge starts again as PicoAmp and the MSX resets after about 2 seconds |
| ? | the help page (the keys, the mouse; there **T**: the menu, ESC / ? / X: close) |
| X (the box, by mouse) | the menu: the PC's screen, its address, the speed test, the test videos (the movie stops; F or ESC: the player again) |

The letters for PicoTube's own keys (V aside) are ones PicoAmp does not use,
with putting PicoTube into PicoAmp in mind. At a movie's end the next one of
its list plays (shuffled, and from the start again with repeat). A movie
made for SCREEN 5 still plays in 0.9's screen.

## Movies: the card and the network

A movie is one file, `NAME.PTV`: the pictures, made for the MSX beforehand,
and the sound (MP3, played by the cartridge's audio as in PicoSing). Movies
of 0.7 and 0.8 have their sound beside them (`NAME.MP3`): they still play
from the card. On the card they go in `/MOVIES` (or `/PICOTUBE`, or the root).

On the MSX: **F**: the card's movies, and the last entry, **> Network**:

- **PicoAmp on the PC** (with the PC's address set, A, and PicoAmp's MSX link
  on, K): its movie folder (`Videos\PicoTube`, where the movie window saves),
  its folders too.
- **YouTube** (with the PC's address set, and PicoAmp's MSX link on): the search
  box (the line above the keys): words or a link, ENTER (nothing: the link on
  the PC's clipboard), ESC. The results: ENTER makes it on the PC (the status
  line says how far: fetching, its sound, the movie) and it plays as soon as it
  can. Only fetch videos you may download.
- **WiFi test**: the speed to the PC (see above). Below the average: the movie
  stutters. Low everywhere: the signal (nearer the router, another 2.4 GHz
  channel); steady but below a movie's need: a lighter movie (PicoAmp's Y: Light,
  a window, 64 kbit/s) or the movie on the card.
- **The PC's screen**: as the menu's W (its windows, then watching; ESC: the menu).
- **Media servers** (UPnP / DLNA) found in the network (a NAS, Windows Media
  Player's sharing, Plex, Jellyfin, MiniDLNA ...), with their own folders.
  Most servers only list the kinds of files they know: a `.PTV` shows only on
  a server set up to serve it (by its name, or a type of its own). PicoAmp on
  the PC always shows them.
- `[ ]` marks a folder; `[..]` (or BS) goes back. A movie over the network starts after
  a moment (its index first, then the start). The top line says NET and BUF
  (how full the cartridge's buffer is).
- The WiFi carries about 60-80 KB a second: a SCREEN 8 movie with 128 kbit/s
  sound needs about 50, more in busy scenes. If it stutters: 96 kbit/s sound
  (the movie window's Sound, the script's `--kbps 96`).

- SPACE pause / play, left / right 10 seconds back / on, up / down the
  volume, ESC back to the menu.
- The top line: IN (pictures a second read from the card), OUT, LOST and MSX
  as for the PC. Then the title, the time, and the bottom line with the mode,
  the size and BYTES.
- The pictures follow the sound's clock: when the MSX is slower than the
  movie, pictures are left out (LOST), the sound stays right.

### Making movies with PicoAmp for Windows

1. In PicoAmp: **Y**. The window shows whether it found ffmpeg (needed) and
   yt-dlp (for links); its buttons install them (winget, or pip for yt-dlp).
2. Choose a video file (or drop it on the window), or paste a link (YouTube
   ...). The mode (SCREEN 8 looks best) and how light. **Convert**.
3. The movie is saved on the PC (`Videos\PicoTube`). PicoAmp asks whether to
   send it to the card: **Yes** puts it in its outbox (the list at the bottom).
4. On the MSX: **F**. With the PC's address set (A) and PicoAmp's MSX link on
   (K), the cartridge asks PicoAmp first and fetches its movies to `/MOVIES`
   (the line shows the name, how far and the KB a second: about 60). Then the
   list, with the new ones. ESC stops a fetch; the next F goes on from there.
   Without PicoAmp (off, or no address) F lists the card after a few seconds
   at most.

A 40 s film in SCREEN 8 is about 2 MB (pictures and sound): about half a
minute over the WiFi. Long films: copy them with a card reader instead.

Only fetch videos you may download (yours, or ones their makers allow).

### Making movies with the script (on the PC)

The sound goes inside the movie; `--mp3` also keeps `NAME.MP3`, the sound alone.
You need Python 3 and ffmpeg (`ffmpeg.exe` and `ffprobe.exe` on the PATH, or
give their folder with `--ffmpeg`). `ptvenc.exe` must be next to the script.

```
python ptv_convert.py "My film.mp4"
python ptv_convert.py --mode s8 --fps 25 --out E:\MOVIES "My film.mp4" "Other.mkv"
python ptv_convert.py --start 60 --length 30 "Long film.mp4"      (a part)
```

- `--mode s8` (default), `s5` or `s5l`: as on the PC's screen (S8 looks best).
- `--fps` pictures a second (25 default; the MSX shows what it can).
- `--bright -2..3` lighter / darker, `--still 0..3` as S (0 default).
- The size is 128 wide (S5 large: 192), the height from the film's aspect.
- A key picture every 5 seconds, so seeking lands within 5 seconds.
- `--kbps 128` (default), `96` or `64`: the sound.
- About 2 KB a picture in S8 with the sound at 128 kbit/s (a 40 s test film:
  2 MB).

## The tests (from 0.1)

- **1** speed test: 256 KB to VRAM in SCREEN 5 (display on and off) and
  SCREEN 8, with OTIR and unrolled OUTI, from the cartridge and from MSX RAM;
  each run read back and checked.
- **2-5** a moving test picture: SCREEN 5 full screen and window, SCREEN 8
  window and full screen.

Measured on an NMS 8245 (0.1): OUTI from the cartridge 168 KB/s (3448 bytes a
frame), from MSX RAM 177 KB/s, OTIR 136 KB/s; the same in SCREEN 5 and 8, with
the display on or off. So the Z80 is the limit, not the cartridge or the VDP.

## How it works

```
PicoAmp for Windows                 PicoVerse 2350 (RP2350)                     MSX2 (picotube.asm)
  the screen or a window              core 1: the ESP-01 (UART, UNAPI)            menu, address, list
  -> 128 x 106 at most,      WiFi     /video stream -> decoder -> picture         takes the newest frame,
     16 colours, dithered   ----->    + text lines -> a frame: rectangles  ---->  OUTI to a hidden page,
  -> the bytes that changed           in one of 3 slots (64 KB each)              shown at the next frame
  /cmd <- the keys          <-----    core 0: the MSX bus (PIO), 4000h-BFFFh      interrupt (H.TIMI)
```

- **The stream** (`pico/vstream.h`, the same file in PicoAmp for Windows):
  packets for the palette, a picture (only the bytes that changed: skip,
  literal and run codes) and the info lines. At most 25 pictures a second; the
  PC sends a new one when the last one has gone (a small send buffer), so the
  picture stays close to the sound.
- **Frames** are lists of rectangles (`pico/proto.h`): copies of the Pico's
  memory to VRAM, and HMMV fills. Each frame carries the picture; a text line
  or the black box around the picture only when it changed, until the MSX has
  taken five frames since (so all three pages have it).
- **Slots:** three frame slots of 64 KB. The Pico draws into one that the MSX
  is not reading and that is not waiting; "take" is handled on core 0 between
  two bus reads, so the MSX always gets a whole frame.
- **The part that moves:** PicoAmp looks at a small picture of the whole
  window every other picture: cells that keep changing
  (slowly forgotten) give the video's rectangle, taken once it has stayed put
  for a while and has a video's shape.
- **Contrast:** the darkest and lightest half percent of the picture's
  channels become 0 and 255 (at most twice the contrast, smoothly from
  picture to picture), dark pictures get a gamma lift, B / D bend it more.
- **Options** change by starting the stream again with them (`mode=`,
  `crop=`, `bri=`); for SCREEN 8 the cartridge tells the MSX (status 7F0Dh)
  and the MSX switches its screen.
- **Only what changed:** the MSX says which VRAM page it takes a frame for;
  the cartridge keeps a copy of what each page shows (the picture and the
  text), and each frame has a list for each page with the runs of bytes that
  differ from it: each run the VDP's address (4 bytes, sent with OUTI), the
  entry into the MSX's 128 OUTIs for its length, and the bytes. Short gaps
  are joined (a run costs about 11 bytes' time); when runs would be more work
  than the whole picture, the whole picture goes. The text goes as the
  character cells that changed. A take between making a frame and publishing
  it makes it again. The simulator checks after every copy that the page
  holds the picture and the text.
- **Pages:** SCREEN 5 has three (SCREEN 8 two). The MSX writes a frame to a page that is not
  shown and not waiting to be shown; its frame interrupt hook (H.TIMI) shows
  the waiting page (R#2) and sets its palette. No tearing, and the next frame
  can be written while one waits.
- **Copying:** 128 unrolled OUTIs in MSX RAM (an OTIR, or code running from the
  cartridge, would fetch its opcodes through the Pico too). Rows narrower than
  the screen get their VRAM address from registers (no 24-bit sums in memory).
- **The PC's address** is kept in the cartridge's flash (at 1 MB). Core 0 runs
  from RAM only, so the MSX bus goes on while the flash is written.
- A movie (`tools/ptvwrite.h`): "PTV1", an `M` packet (screen, box, length,
  title, sound inside), perhaps `N` (how it was made) and `U` (the link it was
  made from), then PicoAmp's picture packets with `A` packets of MP3
  frames (about 100 ms each) 600 ms ahead of the pictures of their time, so a
  player reading the file in order always has the sound ready. At the end `K`
  (each key picture's time and where to start reading for it, its sound
  first) and `Z` (where `K` is, the file's last 7 bytes): a seek over the
  network asks the server for the bytes from there (Range). The cartridge
  feeds the `A` frames to PicoAmp's MP3 decoder as a stream; the pictures
  follow its clock.
- The network (`media.c`, from PicoAmp's engine): PicoAmp for Windows'
  `/movies/list` and `/movies/file`; media servers by an SSDP search over the
  ESP-01's UDP, their description, and ContentDirectory Browse.
  `netsrc.c` reads a movie into a 24 KB ring and holds the request while the
  ring is full.

## Building

Needs Pico SDK 2.3.1, pico-extras (`PICO_EXTRAS_PATH`, for the I2S sound),
Arm GCC 14.2.1 (xPack), sjasmplus and Python 3. In `pico/lib/` (not in this
repository): carlk3's no-OS-FatFS-SD-SDIO-SPI-RPi-Pico (tested at d5e4534) and
ikjordan's picomp3lib (7267309), as in PicoSing, unchanged: PicoTube's FatFs settings
are its own `pico/fatfs/ffconf.h`. The Helix AAC decoder is in this repository
(`pico/lib/helixaac`, RealNetworks RPSL; see its README).

```sh
git clone https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico pico/lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
git clone https://github.com/ikjordan/picomp3lib pico/lib/picomp3lib
```

```sh
cd msx && sjasmplus picotube.asm && cd ..            # msx/PICOTUBE.ROM
python3 tools/bin2h.py msx/PICOTUBE.ROM pico/msx_rom.h
cmake -S pico -B build -G Ninja && ninja -C build    # build/picotube.uf2
cc -O2 -Ipico -Itools -o tools/ptvenc tools/ptvenc.c tools/ptvwrite.c pico/vstream.c -lm   # the converter's encoder
```

One firmware with PicoAmp and PicoTube: PicoAmp's LoadROM firmware (engine 0.23 or newer)
starts PicoTube when PicoAmp's Y asks for it; PicoTube is then built to sit 8 MB into the flash
(its PC address at 9 MB), and the two `.uf2` files are put together:

```sh
cmake -S pico -B build-dual -G Ninja -DPICOTUBE_DUAL=ON && ninja -C build-dual
loadrom -pa -w -o picoamp_wifi.uf2                   # PicoAmp's (msx-picoplay-picoamp)
python3 tools/dual_uf2.py picoamp_wifi.uf2 build-dual/picotube.uf2 PICOAMP-PICOTUBE.UF2
```

PicoAmp leaves a mark in the RP2350's watchdog scratch registers and restarts the chip; the
firmware's first start-up step finds it and starts PicoTube's own code at 8 MB. Meanwhile the
MSX waits in its RAM for about 2 seconds, then resets and finds the other ROM. PicoTube's A
restarts the chip without the mark: PicoAmp again.

## Simulator (on a PC)

```sh
Z=<superzazu/z80>
gcc -O2 -Wno-format-truncation -Ipico -Itests/hostinc -I$Z -Itests -o sim tests/sim.c tests/fake_esp.c \
    tests/usb_sim.c tests/host_ff.c tests/sound_sim.c pico/proto.c pico/render.c pico/app.c pico/pcview.c \
    pico/pclink.c pico/movie.c pico/fetch.c pico/yt.c pico/wifitest.c pico/netsrc.c pico/media.c \
    pico/vstream.c pico/pva/pva_viz.c pico/pva/pva_eq.c pico/net/esp.c pico/net/web.c pico/net/link.c \
    pico/title_ptv.c $Z/z80.c -lm
./sim msx/PICOTUBE.ROM out [frames.rgb]          # (128 x 72 RGB frames, e.g. from ffmpeg)
SIM_SCRIPT=yt|card|mouse|end ./sim ...           # other walks: YouTube, the card, the mouse, a movie's end
tests/usb_e2e.sh PICOAMP_TEST_BIN A.PTV B.PTV    # the USB cable: the simulator on a pty to PicoAmp's test build
tests/usb_card_e2e.sh PICOAMP_TEST_BIN           # PicoAmp asks about the card over the cable (partitions, pages, delete)
SIM_STALL_CLOSE=1 SIM_SCRIPT=wifilong ...        # a server that gives up on a long pause: the movie goes on
SIM_SCRIPT=amp ./sim ...                         # (built with -DPICOTUBE_DUAL) A: back to PicoAmp, the MSX's reset
```

Runs the ROM on a simulated MSX2 (superzazu/z80 with the MSX's M1 wait, a
V9938 model, the BIOS calls it uses, frame interrupts through H.TIMI) with the
real cartridge code, and a simulated ESP-01 (from PicoSing, at the UART's
speed) connected to a pretend PicoAmp for Windows that runs the real encoder
on a test picture (a player window with still parts around a 16:9 video, the
whole screen, a dark film), or on raw RGB frames. It types the PC's address,
chooses a window, presses the keys, goes through the modes, the whole window
and the part that moves, lighter, plays the test video, saves the screen of
each in `out/` and prints the frame rates and the keys the PC got. The simulated cartridge has no wait states.

## Credits

- Cristiano Goncalves: the MSX bus PIO programs and pin setup (PicoVerse,
  CC BY-NC-SA 4.0).
- PicoSing / PicoAmp (Jzzy): the ESP-01 link and the HTTP client, the
  simulated ESP-01.
- Daniel Hepper: the 8x8 font (public domain).

Licensed under CC BY-NC-SA 4.0, like the PicoVerse code it uses.
