# Changelog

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
