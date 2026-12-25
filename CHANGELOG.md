# Changelog

## 0.13.0

- Friends: Tab, then 6. It uses your SPKG account. One of you reads out a code, the other types it, and you see each other in
  the list. You can remove or block a friend there too.
- Send a friend one frequency, a label, a scan list or a whole place. What a friend sends you waits until you have
  looked through it: new ones are marked, and nothing you have already is changed.
- Let friends see what you are tuned to, and tune to what they hear. This is off until you turn it on with H in
  Friends. While it is on, a SHARED mark shows at the top. One friend can be left out. Friends see the
  frequency, the mode and the name you gave it, never where you are or what the app scans.
- Friends needs internet and an SPKG Store that has friends. Everything else in the app works without either, and SPKG is asked
  nothing until you open Friends and press Enter.
- The app now asks for the permission to use your SPKG account.

## 0.12.0

- The sound no longer stops when the screen turns off. The radio plays on, also while you use another app, and your
  recordings, log and deep scan go on with it. To close SDR Pro, hold Esc as before.
- Two new rows in Options, below Volume. "Screen, no key pressed": it stays on, goes dim after 15 seconds, one minute or
  five, or turns off. It starts at one minute; any key makes it bright again.
  "Sound with screen off": it plays on or stops. With Stops the receiver rests too and saves battery, unless it is
  recording, keeping a log or scanning.
- The app now asks for the permission to run in the background. Choosing what happens to the sound, and dimming, need
  SPKG Store 0.8 or later.

## 0.11.0

- Labels for your bookmarks. In Bookmarks, press T on one and give it words of your own, such as Air or Work.
  Each label becomes a list of its own at the top, and one bookmark can have several. When you save with K, Tab
  after the name goes straight to the labels.
- Choose what to scan. In the scanner press W: all bookmarks, one label, or a scan list you put together from
  labels and single bookmarks. M in Bookmarks scans the list that is open.
- Alerts for a frequency. A on a bookmark, and the app plays two notes when something comes on the air there.
- Deep scan: Tab, then D. Say how long it may run and where, and leave it alone. It finds what is on the air,
  works out what each signal is, and can save all of it as bookmarks, each with a label of its kind.
  Under "Where", tick the bands you want, or choose your bookmarks, a label or a scan list. What you have saved
  already is left out unless you say otherwise, and S in the results skips a signal for good.
  Press Esc and it goes on while you use bookmarks, the log, the map or Learn. It waits while you listen yourself.
  Under "Keep in the log" it can also save the messages it reads and record who is talking. In the results, Enter
  on a signal opens what was kept there.
- On a TETRA main channel the app now goes along to where each open call is, tells you, and comes back when it
  is over. Esc goes back sooner. Tab, then E, switches it off.
- Learn SDR Pro, a new tile in Learn: the tour from the first start, all the keys, and six lessons on places,
  labels, scanning, alerts, following calls and the deep scan. 79 lessons in all.
- The card of an alert no longer takes the Enter key away in lists where you are picking something.

## 0.10.0

- Places. Another town has other signals, so each place you listen from now has its own bookmarks,
  scan list, history, busy hours, Discover list and log. Press Tab, then P: N adds a place by street or
  town, Enter goes to one, and everything there comes back as you left it. What you have so far becomes
  your first place, called Home. R gives it another name.
- If you move a place to another town on the map, the app asks whether it should be a new one instead,
  so the lists of two towns don't get mixed.
- The welcome guide has a page about places, and Learn a lesson, "Every town is different".
- A scanner screen: Tab, then S. It goes round your bookmarks, stops where someone talks and lists who it
  stopped for. Enter stays on a channel, Right goes on, S leaves the channel out.
- The scanner understands DMR and TETRA now. It passes over repeaters that only send filler, data or
  encrypted calls. T chooses between every call, only the groups and radios on your list, and none. G leaves out
  the talkgroup you are hearing.
- On TETRA the scanner follows a call from the network's main channel to the frequency it is on.
- Quiet bookmarks close to each other are checked together, so a round takes less time. A signal that goes on for three
  minutes without a pause no longer holds the scan.
- Alerts: Tab, then A. Put a talkgroup, a radio number or a callsign on your list, by typing it or picking it
  from those heard lately. When it comes on the air you hear two notes and see who it is, and Enter takes
  you there. The receiver hears one channel at a time, so let the scanner run to cover several.
- NXDN and dPMR radios. The app recognises both by itself, shows who calls whom, and plays unencrypted
  calls as speech. Encrypted calls stay silent and are marked with a lock.
- Ships have a screen of their own: a round chart with names, courses and speeds. The app now listens to both
  ship channels at once and reads more kinds of report, and the map shows ships by name and direction.
- Pagers have a screen of their own that looks like the display of a pager.
- Weather balloons of three more makes (DFM, M10 and M20) besides RS41. The map draws their path and
  a guess at where they will land.
- Many more sensors on 433 and 868 MHz: weather stations, soil, air quality and tyre pressure.
- Last hours: Tab, then T, shows the waterfall of the last four hours. Pick a trace and tune to it.
- Statistics: Tab, then B (busy), shows the busiest channels, the busiest hours and who talks most.
- 10 new lessons in Learn, about NXDN, dPMR, ships, tyres, balloon landings and more. 73 in all.
- Your settings, your places with their bookmarks, history and busy hours, your
  alert list and your progress in Learn and the Morse school can be backed up to your SPKG account. They
  come back when you reinstall the app, flash the card or get another Cardputer. Turn it on in SPKG Store:
  Settings, App backups. The names of your places are in the backup, but where they are on the map is not.
  That stays on the device, so set it again after a restore. Messages and recordings are not backed up either.

## 0.9.0

- TETRA. The app recognises TETRA base stations by itself and opens a screen for them: which network it
  is, its four time slots, who talks to which group, and on which frequency other calls are going on.
- Unencrypted TETRA calls are played as speech. Encrypted calls stay silent and are marked with a lock.
- Texts, status numbers, positions and sign-ins that a TETRA network sends openly are kept with the
  messages of that frequency, and positions appear on the map.
- Enter, then I explains everything a TETRA station says about itself, in plain words.
- 12 new lessons in Learn about TETRA, with moving pictures and questions.
- "DMR while watching" in Options is now "Digital while watching" and covers TETRA too.
- A welcome guide the first time the app opens. It shows the main keys, the Tab key that lists all the
  others, the screens for each kind of signal with DMR and TETRA among them, and Learn, and helps you
  set your place by street or town. Esc skips it. To see it again, open Options and pick the last row.

## 0.8.0

- A street map. Zoom in on the map (E) and it shows every street with its name, houses, parks,
  rivers, railways, hospitals, schools and radio masts. It works without internet. Bosnia and
  Herzegovina is in the app for now, which makes the download about 30 MB bigger. Elsewhere the map
  stays as it was.
- Set your place by street: P on the map, then T, and type the first letters of the street. Add the
  town if several have one. The map names the street under the cross as you move it.
- Finding a source goes down to the street. Besides directions, M on the map measures how
  strong the signal is where you stand. The app puts directions and strengths together, marks the
  likely area and names the street once the area is small enough.
- Messages no longer pop up over the screen. The latest DMR data message shows on the DMR screen
  itself, and the J mark at the top still counts new ones.

## 0.7.0

- A listening screen for each kind of signal. Radio stations show their name and text on a dial,
  two-way channels show the voice, airband looks ahead to the aircraft messages, and sensors and
  weather balloons get their readings drawn as curves. Y switches to the waterfall and back.
- DMR has a screen of its own, and the app goes to it by itself when it hears DMR. It shows who is
  talking, to which group, and the last three minutes of both time slots with a colour for each
  person.
- Learn is a section of its own: 50 short lessons with moving pictures, from what a frequency is to
  colour codes, talkgroups, time slots and repeaters. Each ends with a question, some play the sound
  they are about, and they show what is on your own channel right now. H while listening opens the
  lesson about what you hear. Type a word to find its lesson.
- A Morse school in Learn: listen and type, starting with two letters and adding one whenever you
  get nine of ten right. Also whole words, sending with a key that reads your hand, and a chart.
- A live map: G, or Tab then 2. It shows everybody who sends a position (APRS, aircraft, balloons,
  ships, DMR) with the way they went, and DMR callers at their home town. Whoever is on the air
  pulses. The map of the world and its towns is in the app, so it works without internet.
- Find where a signal comes from: S on the map. Turn round once in two or three places, and the app
  draws the directions and marks where they cross.
- Two frequencies: when you seem to hear only half of a conversation the app says so, listens in
  the pauses for the frequency that answers, and remembers the pair. On a repeater it tells you
  that you hear both sides already. Dual watch has a new screen that shows who is talking.
- Positions from car and hand radios (Mic-E) are read as well.
- The log is now off until you turn it on, for one frequency or for all of them. While it is on, a
  red LOG mark stays on the screen, and it fills in with a running time while something is being
  written. **If you relied on the log always being on, turn it on again: Tab, then X.**
- Recordings and messages are kept by frequency. Opening the log shows only the frequency you are
  on; A shows all of them. Each DMR call is a recording of its own, with the caller's name.
- Tab opens a helper with every key, and the letters under the arrows now work: Tab then Z, X, C or
  F. Tab then 1 to 5 goes to Listen, Map, Discover, the log and Learn. Bands is on N.
- Hear the raw buzz of a DMR signal: Tab, then Z. The log still keeps the speech.
- Fixed: the receiver could go silent on every frequency until it was unplugged. It happened after
  the app checked its tuning on the phone masts and then went to DMR, APRS and some others. The
  cause is in the system's driver for the FC0012 tuner, and the app now steers around it.
- If the receiver does stop hearing, the app says that it has to be unplugged for 10 seconds,
  instead of listing dozens of FM stations that are not there.
- The tuning correction measures each phone mast twice and only believes results that agree. It
  tries more masts, skips those too strong for the receiver, and remembers one that worked.
- Smoother drawing: rounded shapes and lines without jagged edges, and larger names.

## 0.6.0

- The app keeps itself on frequency. The receiver's crystal is a little off and drifts as it
  warms up, which pushes narrow channels and DMR to one side. The app now measures that on a
  GSM phone mast, whose correction bursts are exact to a fraction of a part per million: when
  it opens, while Discover sweeps, and after a quiet minute. It never steps away while
  something plays. Options has *Correct by itself* to turn it off, and *Correct from a phone
  mast* to measure now.
- Find a transmitter: I opens a finder with one big reading, how it compares with the best so
  far, the last 12 seconds as a graph, and beeps that climb in pitch and come faster as you get
  closer. T swaps the beeps for the signal's own sound, Enter starts the best over.
- Scan your bookmarks: M in Bookmarks goes round them and stops wherever someone talks. P makes
  one the priority channel: the scan looks at it every few channels and first after each
  transmission ends, but never cuts away from someone talking. S leaves a bookmark out.
- Weather pictures from the Meteor-M satellites: W in Bands opens a screen that waits on
  137.9 and 137.1 MHz, builds the picture line by line while a satellite passes, and saves it
  when the pass ends. It needs a 137 MHz antenna outdoors.
- Busy hours: B on a bookmark, a found signal or a history entry shows when that channel is on
  the air across the day. Sweeps, Discover's watch, the scan and listening fill it in as they go.
- DMR voice is far more reliable. The app now cuts out exactly the DMR channel, centres it by
  itself, and repairs more errors. In a test with a weakened recording, 19 of 22 seconds of voice
  came through where there were 4 before.
- DMR voices are drawn more smoothly, stay clear in long calls, and take half the work.
- The first words of a DMR call are no longer lost in a weak signal. They are held back for a
  moment while the next burst confirms the channel, then played, so nothing is thrown away and
  noise is still never played as speech. In the weakened recording, 17 to 21 of 22 seconds now
  come through where the old version got nothing.
- A DMR channel is found even when the tuning is several kHz out, whether because the transmitter
  sits off its nominal frequency or the receiver's crystal is. The app searches half a channel to
  each side until it hears the first burst, then remembers where it was.
- Calls joined in the middle are heard from the first burst received, not a second later, and each
  DMR channel's colour code, tuning and whether its calls are open are remembered.
- DMR explained: press Enter on a DMR signal, then I. Colour code, time slots, talkgroups, who is
  talking, and why a strong signal can be silent, each in plain words.
- A DMR channel you know stays silent between calls instead of hissing or buzzing.
- Recordings of a DMR channel hold the decoded speech only. The buzz of the signal between
  calls is no longer kept, so a saved call plays back as the voice and nothing else.
- The data DMR radios send between calls is now read, when it is sent openly: short texts,
  check-ins, and position reports with the place they give. Each one goes into Messages with the
  radio that sent it, and the latest appears on the Identify screen. That is often all a busy
  channel carries, so a frequency that never speaks now shows what it is doing.
- Fixed: correcting from a phone mast could be fooled by interference and pull every frequency a
  few kHz off, which silenced DMR.
- Voice cleaner. Hiss, clicks and steady whistles are taken out of narrow FM, AM and SSB voices,
  by a small neural network (RNNoise) after narrow notches that find the whistles by themselves.
  C steps through off, light, medium and strong while you listen. It starts at medium; music and
  very weak voices are treated more gently. Radio stations and Morse are never touched.
- Transmission log. Each time someone talks on narrow FM, AM or SSB, or in DMR speech, it is
  kept with the time, frequency and tone. X opens the list: Enter plays, A plays everything new
  in the order it was said, T tunes there, D deletes. It works while listening, in both halves of a
  dual watch and in Discover's watch. Playing one back does not stop new ones being kept. It holds
  300 transmissions or about 100 minutes, then the oldest go. Options turns it off.

## 0.4.1

- The cutouts are fixed. There were three causes, each measured on the Cardputer:
  - Sweeping in the background took the tuner away from what was playing. On a weak station two
    thirds of the sound went missing. The feature and its option are gone: the app sweeps only
    while Discover is open.
  - Each change of frequency used up a little of the sound kept in reserve, and nothing put it
    back. Once it was gone, holes of 43 ms kept coming. The reserve is now refilled during the
    silence of the change itself, and is held at the same size from then on.
  - Dual watch needed more than one processor core could do in time. The work is now shared.
- Dual watch and Discover's watch leave out DMR, the digital voice that can't be turned into speech
  here. "DMR while watching" in Options plays it again. DMR from hand radios is now recognised
  too, not only from repeaters.
- Discover's watch is silent between transmissions, instead of playing scraps of hiss from each
  empty channel, and it keeps what it learned about each channel in the list.
- In a dual watch the second frequency is heard even when the first is quiet, an empty second
  channel no longer adds hiss, and its picture no longer fades to black.
- FM stations a little off frequency no longer push the sound to one side.

## 0.4.0

- Dual watch is yours to set up. Two taps of U turn it on and off, one tap moves the tuning
  between the two frequencies, and everything else works as usual on whichever one you are
  on. A sensible second frequency is offered to start from: the other half of the pair on a
  repeater channel, otherwise the nearest signal the last sweep found.
- Each half gets a picture of its own. The screen splits into two panes, each 240 kHz across
  and centred on its own frequency, so you can see both at once. Received together, both are
  live; taking turns, each pane keeps what the receiver saw on its last visit and says so.
- Saving a bookmark while dual watch is on asks whether to keep both frequencies under the
  one name. Opening that bookmark brings the pair back and turns dual watch on again.
- The hammering on busy two-way channels is gone. Two things caused it. The levelling
  followed the average, so it crept the volume up through the gaps between digital bursts
  and then let the next burst through four times too loud; it now follows the loudest
  recent moment instead. And the limiter worked on samples already past, so the start of a
  transmission arrived before anything could hold it; it now looks 1.3 ms ahead and the
  volume is eased down before the burst is heard, never stepped. Measured on 153.165, where
  the old build ran at three and a half times the loudness of an FM station with bursts on
  top: FM, 153.165, 153.600 and the DMR channel now all arrive within a whisker of each
  other, and nothing in a 44-second recording came near the ceiling.
- Dual watch works out the other half of a two-way channel properly. It knows the offsets
  two-way radio really uses and prefers a frequency the receiver has already heard
  something on, from your last sweep, your history or a live signal. It says why it chose
  one, and G steps through the other likely partners.
- One more source of bangs is gone: changing frequency steps the demodulator, which arrived
  as a crack however hard the limiter worked. The sound is now cut across the step and eased
  back. Measured over three retunes and turning dual watch on, the loudest sample fell from
  0.96 to 0.50 and nothing jumps.
- The guide line saying what lives at a frequency is gone, along with the G key and its
  option. The waterfall is taller for it, and the signal level has moved up next to the mode.

## 0.3.1

- Nothing hits your ear any more. The sound is levelled and limited on the way out, so a
  buzzing data channel and a quiet voice arrive at the same comfortable level and no peak
  gets through hard. Measured on the device: everything leaves at the same loudness, with no
  jumps. It can be turned off in Options; the limiter stays on either way.
- The shortcut bar and the help pages fit properly: hints keep a clear gap and the help
  columns are sized to the widest key.
- Dual watch knows about repeaters and duplex channels. On a frequency that has a pair, U
  sets the other half straight away, so you hear both sides of the conversation.

## 0.3.0

- Fixed keys acting twice.
- Fixed the stuttering, slowed-down sound. The audio now has its own thread and a half-second
  buffer, so a busy moment no longer punches a hole in it, and the radio sheds picture work
  before it ever falls behind the sound.
- Dual watch on U: listen to two frequencies at once when they are close enough to share the
  receiver's window, and take turns between them when they are not.
- Tuning steps from 1 Hz to 1 MHz.
- Watch for traffic on M in Discover: the receiver sits on each channel it found in turn and
  stays wherever someone is talking, tagging what it hears as voice or music.
- The data view on Y shows the demodulated signal, an eye diagram and the symbols themselves.
- DMR now reads the link control: talkgroup, the radio calling, emergency and the privacy flag,
  all of which the system broadcasts in the clear. Encrypted calls say which cipher and key
  number are in use, and say plainly that without the key nobody can read them.
- Digital squelch codes (DCS) are decoded and shown.
- Every band has its own page, on I, explaining what lives there and how it is arranged.
- A background sweep now waits until the channel is quiet, so it never cuts into what you hear.

## 0.2.0

- Reads data you can legally receive and shows it as messages: weather sensors and remotes on 433 MHz, amateur
  positions and weather (APRS), ship names and positions (AIS), pager text, weather balloons, and Morse beacon
  identifiers. Press J to see them.
- Tells speech from music and marks a signal VOICE or MUSIC, on screen and in the found list.
- Says whether a signal is open, coded or encrypted, and what can be done with it.
- Shows DMR channel details: colour code, and whether the channel is busy or idle.
- A guide line under the waterfall saying what lives at this frequency.
- Keeps sweeping quietly in the background while you listen, and remembers what it found between sessions.
- Esc has to be held to close the app, so it is not closed by accident.

## 0.1.0

First version: live spectrum and waterfall, band and whole-range discovery, signal identification, FM stereo with
RDS, narrow FM, AM, SSB and CW, recording, bookmarks and history.
