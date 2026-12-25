# SDR Pro design

## Look

The waterfall is the subject, so the interface takes its colours from it: dark ink background, ember spectrum, amber
for the thing you are tuned to, mint for good news (a strong signal, NEW, stereo), rose for trouble. The logo is the
same picture: an amber peak over ember waterfall bars.

The screen is 320x170. Frequencies use DejaVu Sans Mono so digits do not jump; everything else is Montserrat.

## Rules

1. The listening screen leads with who or what is heard; the frequency is always in the top line. Each kind of signal
   has a face of its own, and the waterfall is one key away.
2. The bottom bar always shows the keys that work right now.
3. Say what a signal *is* before its numbers, and say what the guess is based on.
4. Colour never carries meaning alone: there is a word or a number next to it.

## How it works

- `engine` owns the receiver in its own thread and does one job at a time: listen, sweep, seek or capture. The screen
  only reads snapshots from it.
- A sweep moves in 2 MHz steps. The tuner leaves spikes at the middle of each step, so these are ignored, and every
  other sweep is shifted by 100 kHz to look there properly.
- `analysis` finds signals by comparing each channel with the noise floor. Weak narrow hits are stored in the history
  only after a second sweep sees them. Eight or more bare lines in one view are treated as local interference.
- `identify` scores a capture against the band plan, width, modulation, symbol rate and tones.
- `bandplan` holds the European bands.
- In a dual watch the second chain keeps its own narrow spectrum, so each frequency has a
  picture of its own. Received together both are live; taking turns, the engine keeps the
  last picture from each side and hands both to the screen.
- The levelling follows the loudest recent moment rather than the average, so bursty
  digital traffic cannot creep the volume up through its own gaps, and the limiter works
  1.3 ms ahead of what is heard so a burst is brought down before it arrives.
- `audio` also levels and limits what leaves for the speaker: a slow stage evens out how loud
  stations are and a fast one catches peaks in about a millisecond, so a data channel buzzing
  at full strength cannot arrive as a bang.
- `cleaner` works on the finished sound, after the decoders and the speech detector have had the original. Notches
  take out tones that hold still for about a second, then RNNoise takes out the hiss. It gets the sound at a fifteenth
  of full level: louder, it takes strong hiss for speech. It adds 20 ms of delay, and while nobody speaks it tells the
  levelling not to turn up what is left of the noise.
- `cliplog` is fed by the radio thread and writes from a thread of its own, since a memory card can stall for a
  second. A clip starts a moment before the signal was noticed and ends where it stopped. Clips are kept as they were
  received and cleaned when played. While one plays, the radio goes on receiving and logging.
- The log is off until it is switched on, for a frequency or for all, and says so on screen the whole time. With it off
  nothing is written; messages can still be read until the app closes. `cliplog` splits recordings when the talker
  changes; `msglog` keeps the messages.
- `lessons` holds the words of Learn, `scenes` its moving pictures, `samples` its sounds and `morse` the school. A lesson
  step is three lines at most, and a test checks that each fits and moves.
- `friends` talks with the account service of SPKG over a socket, on a thread of its own, since an answer can take 20
  seconds; `friends_ui` draws what it last knew. SPKG is asked nothing until the person has opened Friends once, and then only
  while Friends is on the screen, apart from one look for things sent at the start. What is being listened to is told only while
  sharing is on, after ten seconds on one frequency, never while anything searches, and it is taken back when the app rests
  or closes. The choice is kept in `friends.ini`, which is left out of the backup, and it ends when the account changes.
- Whatever a friend's app sends is checked like any stranger's file: frequencies, modes, lengths and letters. It is taken off
  SPKG only once it is saved here, and it never changes a bookmark that is there already.
- `pairs` looks for the other half of a conversation: it listens to likely partners only while the first is silent, and
  calls it a pair once they have answered each other three times.
- `geo` reads positions out of messages and draws the offline map from one file that is mapped into memory, so only the
  part on screen costs anything. `stations` keeps who is where; `map_ui` draws it. The land is drawn again only when
  the view moves. A dot is a place that was sent, a dashed ring a home town: the two never look alike.
- Finding a source fits one wave through eight strengths taken while turning, and crosses such directions on a grid.
  It says how large the likely area is and refuses to answer when the strengths show no clear side.
- The arrows sit on F, X, Z and C, so letters printed there are reached through Tab, never alone.
- `welcome` is the guide of the first start. Whether it was seen is kept with the settings; a settings file from before
  the guide existed counts as seen. It borrows the map's screens to set the place, and the radio is silent meanwhile.
- `listen` decides which face suits what is heard and remembers who talked when; `faces` draws them, `logs` draws the
  log. A face follows what is really received, so DMR and TETRA bring up their own wherever they turn up.
- One tuner does one thing: it never sweeps while something is playing.
- `audio` hands finished sound to a ring buffer and pours it into the player from its own
  thread. It keeps a fixed reserve of a fifth of a second. A retune uses some up and the silence around the retune
  puts it back; if it ever runs out, silence goes out until it is whole again. PipeWire answers a short pipe with
  a 43 ms hole, so it is never allowed to run short. A tiny resampling keeps the receiver's clock and the sound
  card's in step.
- The spectrum and the second half of a dual watch run on helper threads, since one core can't do a dual watch in
  real time.
  The radio thread measures how much of real time it is managing to process and drops picture
  work before it falls behind, because sound that arrives slower than it is played drags in
  pitch.
- `sound` listens to the demodulated audio and decides between speech, music, data and a plain tone, from pauses,
  loudness swing, pitch movement and the rhythm of the syllables. Each clue is capped, so one odd measurement
  cannot decide it alone.
- `decode` holds the decoders for openly coded signals, and picks the ones that suit where the receiver is tuned.
  Everything encrypted is labelled, never attacked.
- TETRA is written from ETSI's standards. `tetra_phy` finds the slots by their training sequences, follows timing and
  tuning, undoes echoes with a filter that learns from the constant strength of the symbols, and corrects errors.
  `tetra` reads what the network says: who it is, its calls, messages and positions. `tetra_voice` is the speech
  decoder (EN 300 395-2), and `tetra_sim` a made-up base station for the simulator and the tests. Speech is played only
  when the network says the call is open, or, tuned in too late to hear that, when the speech itself fits together.
- NXDN and dPMR share `fdma`: four levels at 2400 or 4800 symbols a second, found by their sync words, with the tuning
  and the levels followed from frame to frame. A call counts only after enough frames passed their checksums, and speech
  waits until the call is known to be open.
- `ships`, `pagers`, `sondes` and `sensors` read the other open signals. Each checks what it reads by checksum, and
  sensors whose sum is weak must be heard twice. `ships` runs once for each of the two AIS channels. `sondes` guesses the
  landing from the wind the balloon met on its way up. `data_sim` makes such signals for the simulator and the tests.
- `history` keeps the spectrum of the last four hours in memory, a line every two seconds. `stats` adds up the busy
  hours and the logs that are there anyway; neither writes a file.
- DMR and TETRA are looked for by themselves. Once one is found the other rests. A TETRA channel that was heard before is
  kept in `tetra.tsv`, so its next call is read from the first moment.
- `calibrate` measures the receiver's error on GSM phone masts. A mast's main channel sends a pure tone
  67.708 kHz above itself for half a millisecond every 46 ms; the masts keep very exact time, so where that tone
  lands says how far off the receiver is. Bursts are found by how alike the phase steps are, measured roughly
  sample to sample and then precisely across 64 samples, and the median of about ten is used. The engine does this
  as a job of its own: at start, while Discover sweeps, or after a quiet minute, never while something plays.
- The signal finder replaces the sound with beeps whose pitch and pace follow the signal's strength, and turns
  the levelling off for them so only the pitch carries the news.
- Busy hours keep, for each channel, looks and busy looks in 24 hourly bins (`activity.csv`). A look is a finished
  sweep, one stop of the watch or the scan, or a minute of listening.
- The bookmark scan stops on speech and stays 2.6 s after it. The priority channel gets every fourth hop and the
  first hop after a transmission, never a hop away from one. Bookmarks inside the 2 MHz being received are passed over
  without a visit when the spectrum shows nothing there.
- `wanted` holds the list of groups, radios and callsigns, and with it three things that have no screen or radio in them:
  `CallFilter` judges whether a digital call is wanted, or can't tell yet, `ScanStay` decides how long the scan sits on
  a channel, and `AlertBook` tells once per conversation. An entry for a radio counts for more than one for its group.
  The decoders get the same filter while the scan runs, so of two calls at once the wanted one is played.
- A TETRA main channel announces calls on other frequencies. The scan goes to a wanted one, and alerts tell of it.
  Without a scan, auto-follow in `scan_ui` does the same: it leaves the main channel only for an open call, and only while the
  main channel is quiet, and goes back when the call has ended. Channels belong together when they send the same network
  number and colour code and name the same main channel, never because they are close.
- Labels are plain words on a bookmark, not folders, so one bookmark can be in several lists. A scan list keeps the names of
  labels rather than their bookmarks, so whatever gets a label later is in the list too.
- `deep` plans a deep scan and says what an answer is worth, without touching the receiver; `deep_ui` moves it and gathers what
  the decoders say. What a decoder has read outweighs any guess from the shape. Only kinds and names are kept in
  `deepscan.tsv`, never what was said or who sent it, because the file is backed up. What the person chose to keep goes into the
  ordinary log, and the results find it there by frequency and time. Then signals already known are visited as well, those
  gone to least first, and each gives at most 5 recordings and 20 messages, so a busy one leaves room for the others.
- The deep scan runs on while other screens are open, and with the screen off. `deep_on()` says that it
  has the receiver. Whatever needs the receiver pauses it, and its clock with it; playing a recording only holds it. While it
  runs, `mine()` is the frequency the person had tuned to, since `set_.freq` is where the scan is. When it ends by itself the
  radio stays quiet until the person goes back to listening. The bands left out are saved by name, so a new band is swept.
- `scan_ui` draws the scanner, the list and the alert that comes up over other screens.
- `meteor` feeds the 240 kS/s channel to dbdexter's meteor_demod and meteor_decode (src/meteor, MIT) on a thread
  of their own: offset QPSK at 72k (or 80k interleaved), differential decoding, Viterbi, Reed-Solomon and the
  satellite's JPEG-like coding. A frame counts only when the next frame number follows it, so a stray frame
  that passes error correction in noise is not taken for a satellite.
- `shell` is the line to the launcher (`GH0ST_SHELL_FD`, SPKG Store 0.8.0 and later). The launcher says `pause` when the screen
  turns off or another app opens, and freezes an app that doesn't answer within 100 ms. So it has a thread of its own,
  and `main` only draws or reads keys with a lock that this thread can take. Behind, the radio goes on; with "Sound with screen
  off" at Stops it lets go of the receiver, unless something is being kept or searched for (`Ui::resting`). The line also
  dims the screen. Staying on is asked for in both ways, there and over D-Bus (`keep_awake`), for older launchers.
- The sound goes through PipeWire (`pw-cat`), falling back to `aplay`.

- A place (`Site` in `store`) owns everything learned about frequencies: bookmarks, scan list, history, busy hours, last
  sweep, known pairs, what DMR and TETRA channels said about themselves, messages, recordings, and what was tuned to.
  Going to another place saves all of it, then loads the other's. Options, the alert list, Learn, Morse and directions taken on the map
  are shared. `places_ui` holds the screens. A new kind of finding about a frequency belongs with the place too.

Settings, bookmarks, history and recordings live in `$SPKG_DATA_DIR`. The first place keeps its files at the top, where
they were before there were places; every other has a folder `places/N/`. `places.tsv` has the names and the present one.
SPKG backs up the files listed under `backup` in `spkg.json`, and all of `places/`, so nothing private may go in there:
where a place is, is in `place.ini` and `place-N.ini`, and its messages in `messages.tsv` and `messages-N.tsv`, all left out
on purpose.
