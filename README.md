<p align="center"><img src="assets/logo.svg" width="140" alt="SDR Pro logo"></p>

# SDR Pro

Explore the radio spectrum on the M5Stack Cardputer Zero with a USB RTL-SDR stick. It shows what is on the air,
finds signals by itself, says what they probably are, and lets you listen.

| | |
|---|---|
| ![DMR](docs/screenshots/dmr.png) | ![A radio station](docs/screenshots/radio.png) |
| ![The log of one frequency](docs/screenshots/log.png) | ![Sensors](docs/screenshots/sensors.png) |
| ![Waterfall](docs/screenshots/explore.png) | ![Identify](docs/screenshots/identify.png) |
| ![The live map](docs/screenshots/map.png) | ![Finding a source](docs/screenshots/find.png) |
| ![TETRA](docs/screenshots/tetra.png) | ![TETRA in Learn](docs/screenshots/tetra_learn.png) |
| ![Your place, by street](docs/screenshots/streets.png) | ![Discover](docs/screenshots/discover.png) |
| ![Learn](docs/screenshots/learn.png) | ![The Morse school](docs/screenshots/morse.png) |
| ![NXDN](docs/screenshots/nxdn.png) | ![Ships](docs/screenshots/ships.png) |
| ![The last hours](docs/screenshots/past.png) | ![Statistics](docs/screenshots/stats.png) |
| ![Places](docs/screenshots/places.png) | ![Places in the welcome guide](docs/screenshots/places_guide.png) |
| ![Two frequencies](docs/screenshots/dual.png) | ![The welcome guide](docs/screenshots/welcome.png) |
| ![The scanner](docs/screenshots/scanner.png) | ![An alert](docs/screenshots/alert.png) |
| ![Groups, radios and callsigns](docs/screenshots/alerts.png) | ![Bookmarks with labels](docs/screenshots/bookmarks.png) |
| ![Choosing what to scan](docs/screenshots/what_to_scan.png) | ![A deep scan](docs/screenshots/deep.png) |
| ![Friends](docs/screenshots/friends.png) | ![Bookmarks from a friend](docs/screenshots/friends_gift.png) |
| ![Following a TETRA call](docs/screenshots/follow.png) | ![Bands for the deep scan](docs/screenshots/deep_where.png) |

Screenshots are from the built-in simulator; the callsigns and stations in them are made up.

## What it does

- **Explore**: live spectrum and waterfall, with markers over the signals in view.
- **Discover**: sweeps one band, or 50 to 948 MHz in about a minute, and lists what it finds. New signals are marked,
  and each shows how often it was on the air.
- **Identify**: measures width, modulation, symbol rate and tones, then names the likely signal and says why,
  and marks it as open, coded or encrypted.
- **Reads what is open**: weather, soil, air and tyre sensors and remotes on 433 and 868 MHz, amateur positions and
  weather (APRS), ships (AIS), pager text (POCSAG), weather balloons (RS41, DFM, M10 and M20), aircraft text (ACARS), utility meters on 868.95
  (wireless M-Bus: who the meter is, and the reading when it isn't encrypted), DMR channel details and Morse
  identifiers. They collect in the log by frequency, on the J key; Enter there shows a message whole.
- **Pictures**: SSTV from radio amateurs and from the space station on 145.800 (Robot, Martin, Scottie and PD
  modes), drawn as they come in and saved in the app's pictures folder.
- **Airband**: aircraft and towers in AM, with the sound trimmed to the voice band so there is less hiss. Type
  a channel as charts print it (118.010) and the app tunes the frequency it means (118.0083).
- **DMR speech**: unencrypted DMR calls are played as speech from the first burst received, also when the signal is
  weak or a little off frequency. Each channel's colour code, tuning and openness are remembered. *Identify*, then I,
  explains what the channel says about itself. Calls are played with the caller's callsign, name and town from the
  public RadioID.net list. Encrypted calls stay silent. The DMR screen comes up by itself and shows who is
  talking in each time slot. Tab, then Z, plays the raw buzz instead.
- **TETRA**: base stations between 380 and 470 MHz are recognised by themselves. The screen shows the network, its four
  time slots, who talks to which group, and where on its other frequencies calls are going on. Unencrypted calls are
  played as speech. Texts, status numbers, positions and sign-ins sent openly go to the messages and the map.
  Encrypted calls stay silent and are marked.
- **NXDN and dPMR**: two narrow digital radio systems, recognised by themselves. The screen shows who calls whom, and
  unencrypted calls are played as speech. Encrypted ones stay silent and are marked.
- **Ships**: both AIS channels at once, on a round chart with names, courses and speeds, and on the live map.
- **Balloons**: a weather balloon's path on the map, with a guess at where it will land.
- **Voice cleaner**: takes hiss, clicks and steady whistles out of narrow FM, AM and SSB voices. C changes how much.
- **A screen for each kind of signal**: radio stations, two-way voice, airband, DMR, TETRA, NXDN and dPMR, ships, pagers,
  sensors, balloons and position reports each show what matters there. Y switches to the waterfall.
- **Live map**: everybody who sends a position, with their track, and DMR callers at the town they are registered in.
  Whoever is on the air pulses. The map comes with the app, down to
  streets and houses in Bosnia and Herzegovina. Your own place can be typed in as a street, and it stays on the device.
- **Places**: each town or spot you listen from has its own bookmarks, scan list, history, busy hours, Discover list and
  log, because the same frequency is something else elsewhere. Tab, then P, adds one by street or town, or goes to
  another; what belongs to it comes back as you left it, also what you were tuned to. Options, Learn and Morse are shared.
- **Screen and sound**: in Options, choose whether the screen stays on, goes dim or turns off while no key is pressed, and
  whether the radio plays on when the screen is off or another app is open.
- **Friends**: Tab, then 6. With an SPKG account you can send bookmarks, a label, a scan list or a whole place to a friend, who
  looks through them before adding any. You can also let friends see what you are tuned to, and tune to what they hear.
  That is off until you turn it on, and a SHARED mark shows while it is on. It needs internet and an SPKG Store that has
  friends; everything else works without either.
- **Last hours**: Tab, then T, shows the waterfall of the last four hours, so you can see what was on the air while you
  weren't looking, and tune to it. It is kept in memory and gone when the app closes.
- **Statistics**: Tab, then B (busy), shows the busiest channels, the busiest hours and who talks most.
- **Learn**: 79 short animated lessons with questions, and a Morse school for listening and sending. The tile Learn SDR Pro
  explains the app itself, and has the tour and all the keys.
- **Welcome guide**: a short tour the first time the app opens: the main keys, the screens, Learn, and your street or town.
  Esc skips it. Learn SDR Pro and the last row of Options open it again.
- **Two frequencies**: notices when only half of a conversation is heard, finds the frequency that answers and
  remembers it. On repeaters it says that both sides are heard already.
- **Transmission log**: keeps what is said while you are away, sorted by frequency. It is off until you turn it on with
  Tab, then X, and a red LOG mark shows whenever it is on.
- **Tells speech from music**: a VOICE or MUSIC tag on what you are listening to, and on signals in the list.
- **Backup**: with App backups on in SPKG Store, settings, your places with their names, bookmarks, scan
  lists, history and busy hours, the alert list, and your progress in Learn and the Morse school are kept in your SPKG account and come
  back after a reinstall. Where the places are on the map, messages and recordings are not part of it.
- **Remembers** what a sweep found between sessions. It sweeps only while Discover is open, never while you listen.
- **Bands**: what lives where in Europe, in plain words.
- **Listen**: FM stereo with station names (RDS), narrow FM with CTCSS tones, AM, USB, LSB and CW. Record to WAV.
- **Bookmarks with labels**: T gives a bookmark labels of your own, such as Air or Work, and each label is a list of its own at
  the top of Bookmarks. Next to them is the history of everything the app found.
- **Deep scan**: Tab, then D. Say how long it may run (5 minutes to 12 hours) and where: tick the bands you want, or let it go round
  your bookmarks, one label or a scan list. What you have saved is left out unless you say otherwise, and S in the results
  leaves a signal out for good. It sweeps, goes to each signal, works
  out what it is, and comes back to what it could not tell. K saves a find as a bookmark, A saves all it recognised, with a
  label for each kind. It can also keep what it hears: decoded messages, or messages and voices, go into the log and are listed
  with each signal in the results. That is off until you choose it. Esc leaves it running behind the other screens. There is
  one receiver, so it waits while you listen, play a recording or use Discover, and closing the app ends it.
- **Alerts**: put a talkgroup, a radio number or a callsign on a list (Tab, then A), and the app plays two notes and shows
  who it is when it comes on the air on a channel being received. Callsigns work for APRS, ships, aircraft and DMR.
  A on a bookmark does the same for a frequency.
- **Scanner**: Tab, then S goes round your bookmarks and stops wherever someone talks. W chooses what it goes round:
  all bookmarks, one label, or a scan list put together from labels and single bookmarks. It passes over DMR and
  TETRA stations that send only filler, data or encrypted calls, can stop for the groups and radios on your list alone,
  and follows a TETRA call from the main channel to its own frequency. In Bookmarks, P makes
  one the priority channel, checked every second or so between the others; S leaves one out.
- **Follows TETRA calls**: on a main channel the app goes along when an open call is announced on another channel, says so, and
  comes back when it is over. Esc goes back sooner, and Tab, then E, switches it off.
- **Weather pictures** from the Meteor-M satellites on 137 MHz: W in Bands opens a screen that waits for a pass and
  builds the picture line by line, then saves it as a PNG in `pictures`. It needs a 137 MHz antenna outdoors.
- **Busy hours**: B on a bookmark, a found signal or a history entry shows a 24-hour picture of when that channel is
  on the air, filled in by sweeps, watching, the scan and listening.
- **Stays on frequency by itself**: it measures the receiver's crystal error on a GSM phone mast when it opens and
  now and then after, never while something plays, so narrow channels stay centred as the stick warms up.
- **Find a transmitter**: I opens a finder with one big reading, the best so far, the last 12 seconds, and beeps
  that climb in pitch as you get closer. S on the map takes directions instead: turn round once in two or three places,
  with the Cardputer against your chest, and the app marks where the directions cross. M there
  measures only the strength where you stand; a few of those narrow it down to a street or so. Walls and hills reflect
  signals, so take more readings where the area stays large. One receiver can't place a signal without moving.

## Keys

| Key | Does | Key | Does |
|---|---|---|---|
| ◀ ▶ | Tune | M | Mode |
| ▲ ▼ | Seek the next signal | A | Filter width |
| 0-9 | Type a frequency in MHz | S | Tuning step |
| Enter | Identify this signal | W E | Zoom |
| D | Discover | V B | Volume |
| N | Bands | Space | Mute |
| L | Bookmarks and history | Q | Squelch |
| K | Save a bookmark | P | Peak hold |
| O | Options | T | Waterfall colours |
| H | Learn about what is heard | R | Record |
| J | Log of this frequency | U U | Dual watch on and off |
| Y | Waterfall, or the listening screen | U | Move between the two |
| I | Find where a signal comes from | M | Watch for traffic (Discover) |
| Tab | All keys, and the sections 1 to 6 | Tab Z | Raw buzz of digital calls |
| Tab C | Voice cleaner | Tab X | Log on or off here |
| Tab S | Scanner | Tab A | Alerts, and your list of groups |
| Tab F | Find where a signal comes from | G | Live map |
| Tab T | The last hours as a waterfall | Tab B | Busy times (statistics) |
| Tab P | Places, each with its own lists | Tab D | Deep scan |
| Tab E | Follow TETRA calls, on or off | Tab 6 | Friends |

In Bookmarks: Left and Right go from label to label, T sets the labels, A the alert, M scans the list that is open, W chooses what to scan, P sets the priority channel, S leaves one out of the scan, B shows its busy hours, and G opens the places.
B shows busy hours in Discover and History too.

Dual watch: tap U twice to turn it on, once to move between the two frequencies. On a repeater or
duplex channel the other half is filled in for you; elsewhere the app tries the likely ones in the pauses until one
answers. G picks the next guess, Y shows both spectra, and K offers to save both under one bookmark.

Dual watch and Discover's watch stay silent on DMR and TETRA, because their stations send idle filler and data most of the time.
Options has a switch, *Digital while watching*, to include it.

Esc goes back. Holding it closes the app.

## Receiver

Built for and tested with a Realtek RTL2832U stick with a Fitipower FC0012 tuner (`0bda:2832`). The app reads it
through the Linux driver (`/dev/swradio0`), so nothing has to be installed on the Cardputer.

- It only receives.
- The app covers 50 to 948 MHz and shows 2 MHz at a time. Shortwave, 1090 MHz aircraft data, Wi-Fi and Bluetooth are out of reach.
- The driver sets the gain by itself.
- Its crystal is a little off and drifts as it warms. The app measures that on GSM 900 phone masts (935 to 948 MHz)
  and corrects for it. Where there are none, Options can take the correction from a strong FM station.
- The stick makes some false lines of its own. The app hides the known ones and shows **NOISY** when nearby
  electronics fill the view. Moving the antenna away from the Cardputer helps.
- Only openly coded signals are decoded. Anything encrypted, such as phone networks, encrypted DMR or encrypted TETRA,
  is labelled as such and left alone: without the key it cannot be read, by this app or any other.
- Callsigns come from a copy of the RadioID.net list made when the app is built. To use a newer one, put
  RadioID.net's `user.csv` or a Pi-Star `DMRIds.dat` in the app's data folder.
- Rules on what you may listen to and pass on differ by country.

## Building

```bash
./build.sh test     # tests, on this computer
./build.sh native   # the app with a simulated receiver: build/sdr_pro --sim
spkg build --docker # the .spkg package for the Cardputer
```

It is plain C++17 (and mbelib and RNNoise, in C) with no other libraries, in one static program. The design is described in [docs/DESIGN.md](docs/DESIGN.md).

The Meteor-M picture decoding is dbdexter-dev's meteor_demod and meteor_decode (MIT), in [src/meteor](src/meteor).

The map is made by [tools/map_data.py](tools/map_data.py) from Natural Earth (public domain) and
[GeoNames](https://www.geonames.org) towns ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), names reduced to plain letters).

The street map is © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, available under the
[Open Database License](https://opendatacommons.org/licenses/odbl/), taken from [Overture Maps](https://overturemaps.org) by
[tools/street_data.py](tools/street_data.py). The same tool makes one for another country. Put its `streets_XX.bin` in
`assets/map` before a build, or in the app's data folder.

Fonts: Montserrat and DejaVu Sans Mono, with licences in [assets/fonts](assets/fonts).

The voice cleaner uses [RNNoise](https://github.com/xiph/rnnoise) (BSD licence, in [third_party/rnnoise](third_party/rnnoise)).

DMR, NXDN and dPMR speech is decoded with [mbelib](https://github.com/szechyjs/mbelib) (ISC licence, in [src/mbelib](src/mbelib)).
AMBE+2, the codec they use, was patented by DVSI. The European patents have lapsed; in the United States one runs
until 2028. Check the rules where you are.

The TETRA decoder and its speech codec were written for this app from ETSI's public standards EN 300 392-2, EN 300 395-2
and TS 100 392-18-1. The codec's tables of numbers come from the standard.
