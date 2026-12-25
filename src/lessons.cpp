#include "lessons.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

// Texts are at most three lines on the screen; a test checks that.
const std::vector<Chapter>& chapters() {
    using S = Scene;
    static const std::vector<Chapter> all = {
        {"Radio basics", {
            {"waves", "Radio waves", "wave wavelength frequency hertz mhz metre", {
                {S::Waves, 0, "An antenna pushes electricity back and forth, and waves leave it in every direction, as fast as light. Nothing but air is needed."},
                {S::Waves, 1, "Frequency is how many waves pass each second. 100 MHz means a hundred million of them. It is the number you tune to."},
                {S::Waves, 2, "The faster they come, the shorter each one is. At 100 MHz a wave is 3 metres long, at 446 MHz only 67 centimetres."}},
                "What does 100 MHz tell you?", {"How strong it is", "Waves in one second", "How far it reaches"}, 1, "Mega is a million, and one hertz is one wave a second."},
            {"spectrum", "Who lives where", "band bands spectrum allocation", {
                {S::Ruler, 0, "The spectrum is shared out like land. Every kind of user has a stretch of its own, called a band. This receiver covers 50 to 948 MHz."},
                {S::Ruler, 1, "Radio stations live from 87.5 to 108 MHz. They are strong and always on, so this is the best place to begin."},
                {S::Ruler, 2, "Aircraft sit right above, up to 137 MHz. Then come amateurs from 144 to 146 and ships near 156 to 162."},
                {S::Ruler, 5, "Around 430 to 470 MHz are amateurs again, small remotes, licence-free walkie-talkies and company radios. Much DMR is here."}},
                "Where would you look for aircraft voices?", {"88 to 108 MHz", "430 to 440 MHz", "118 to 137 MHz"}, 2, "Airband voice starts at 118 MHz, just above the radio stations.", Now::None, Sample::None, 0},
            {"waterfall", "Reading the waterfall", "waterfall spectrum peak trace width view", {
                {S::Spectrum, 0, "The line shows how strong the radio is at each frequency. A signal stands up as a peak. The grass along the bottom is noise."},
                {S::Spectrum, 1, "Below it, each moment is painted as one row and slides down. A steady signal draws a stripe, a short one only a dash."},
                {S::Spectrum, 2, "Width tells a lot. A radio station is wide, a walkie-talkie narrow, and plain Morse hardly more than a hair."},
                {S::Spectrum, 3, "A thin line that never changes is often no signal at all, but a charger or a screen near by. Move the antenna and see."}},
                "What draws a short dash in the waterfall?", {"A brief transmission", "A radio station", "The noise"}, 0, "Time runs down the picture, so a dash is something that came and went.", Now::Strength},
            {"noise", "Signal and noise", "snr db decibel noise strength floor", {
                {S::Strength, 0, "What counts is how far a signal stands above the noise. That is measured in decibels, dB. Here it is 30 dB above, which is excellent."},
                {S::Strength, 1, "Every 10 dB is ten times the power, and 3 dB is about double. So 20 dB is a hundred times, and 30 dB a thousand."},
                {S::Strength, 2, "Chargers, screens and LED lamps lift the noise and swallow weak signals. A short walk from them can beat a bigger antenna."}},
                "A signal grows by 10 dB. Its power is now", {"10 percent more", "Twice as much", "Ten times as much"}, 2, "Decibels multiply: every 10 dB is another factor of ten.", Now::Strength, Sample::Hiss},
            {"reach", "How far it reaches", "range distance horizon line sight height hill", {
                {S::Reach, 0, "At these frequencies waves travel nearly straight. When the ground curves away or a hill stands between, little gets through."},
                {S::Reach, 1, "So height beats power. A hand radio at head height sees about 5 kilometres of flat land, one on a 100 metre hill about 40."},
                {S::Reach, 2, "That is why repeaters stand on mountains, and why you hear an aircraft 300 kilometres away but not a radio in the next valley."}},
                "What helps most to hear further?", {"More volume", "More height", "A longer cable"}, 1, "The higher the antenna, the further away its horizon is."},
            {"places", "Every town is different", "place places town home city move travel bookmarks location me cabin", {
                {S::Places, 1, "The same number is something else in each town. 92.4 MHz may be city radio at home and another station, or nothing, over the hill."},
                {S::Places, 0, "So SDR Pro keeps a set of lists for each place: bookmarks, scan list, history, busy hours, what Discover found, and the log."},
                {S::Places, 0, "Somewhere new? Press Tab, then P, then N. Type the town and give it a name. It starts empty, or with a copy of your bookmarks."},
                {S::Places, 2, "Back home, press Tab, then P, and pick it: its lists return as you left them. Options, Learn and Morse are the same everywhere."}},
                "You take the radio to another town. First", {"Delete your bookmarks", "Switch to another place", "Buy another antenna"}, 1, "Then new finds go to that town's lists, and those of home stay as they are."},
            {"antenna", "Antennas", "antenna aerial length whip polarisation vertical", {
                {S::Antenna, 0, "An antenna works best when its length fits the wave. A common whip is a quarter wave: 75 cm for radio stations, 17 cm at 446 MHz."},
                {S::Antenna, 1, "Most two-way radios send with the antenna upright. Hold yours upright too, since one lying flat can lose most of the signal."},
                {S::Antenna, 2, "Outdoors beats indoors, a window beats a corner, and a stick antenna likes to stand on a piece of metal."}},
                "Which whip fits 446 MHz?", {"17 centimetres", "75 centimetres", "3 metres"}, 0, "Divide 7500 by the frequency in MHz and you have the quarter wave in cm."},
            {"modulation", "How sound gets on it", "am fm ssb modulation digital fsk mode carrier", {
                {S::Modulation, 0, "A bare wave carries nothing. To send a voice, something about the wave has to change along with the sound."},
                {S::Modulation, 1, "AM changes how strong it is. It is simple, and aircraft still use it. Every crackle in the air gets in as well."},
                {S::Modulation, 2, "FM changes how fast it swings. The strength does not matter, so crackle is ignored. Radio stations and most walkie-talkies use it."},
                {S::Modulation, 3, "Digital radios jump between a few fixed steps, and each step stands for bits. To the ear that is a buzz until it is decoded."}},
                "What does FM change to carry sound?", {"The strength", "The frequency", "The direction"}, 1, "Frequency modulation: louder sound swings the frequency further.", Now::None, Sample::Crackle},
            {"receiver", "How this receiver works", "sdr software receiver tuner ppm crystal", {
                {S::Chain, 0, "The antenna picks up everything at once. The tuner lets one slice of 2 MHz through and moves it down to where it can be measured."},
                {S::Chain, 1, "A converter then measures it two million times a second. From there on it is only numbers. Software does all the rest."},
                {S::Chain, 2, "That is why it is called software defined radio. A new kind of signal needs a new program, not a new radio."}},
                "What does the software do?", {"Everything after measuring", "Only the screen", "It makes signals stronger"}, 0, "Filtering, decoding and sound are all arithmetic on the measured numbers."}}},
        {"FM and RDS", {
            {"broadcast", "Radio stations", "fm broadcast station wfm music", {
                {S::Modulation, 2, "A station swings its frequency up to 75 kHz to each side. That wide swing is what makes music sound clean."},
                {S::Spectrum, 2, "So it needs about 200 kHz of room, as much as sixteen walkie-talkie channels. On the waterfall it is a wide, busy band."},
                {S::Ruler, 1, "Up and Down jump from station to station. When the bars are full, wait a few seconds and the name appears."}},
                "Why is a radio station so wide?", {"It is far away", "It is in stereo only", "Its frequency swings far"}, 2, "A wide swing gives low noise, and that takes room.", Now::Station, Sample::None, 0, Mode::WFM},
            {"stereo", "Stereo", "stereo pilot 19 khz left right multiplex", {
                {S::Multiplex, 0, "Left and right added together are sent first. An old radio plays only this, and misses nothing but the sides."},
                {S::Multiplex, 1, "The difference between left and right hides higher up, where ears cannot hear. A quiet tone at 19 kHz, the pilot, tells that it is there."},
                {S::Multiplex, 2, "Add the two for left, subtract for right. In a weak signal the hidden part gets noisy, so a radio may fall back to mono."}},
                "What does the pilot tone tell a radio?", {"The volume", "That there is stereo", "The station name"}, 1, "No pilot at 19 kHz means mono.", Now::Station, Sample::None, 0, Mode::WFM},
            {"rds", "Station name and text", "rds ps rt radiotext name pi", {
                {S::Rds, 0, "Next to the music runs a slow data signal called RDS. The name has 8 letters and comes two at a time, so it fills in bit by bit."},
                {S::Rds, 1, "A second line holds up to 64 letters: the song, the show or an advert. Not every station fills it in."},
                {S::Multiplex, 3, "It rides at 57 kHz, three times the pilot, with only 1187 bits a second. So a weak station plays well before its name shows."}},
                "Why does a name appear in pieces?", {"Two letters are sent at a time", "The radio is slow", "The station is far away"}, 0, "Four pieces make the eight letters, and lost ones come round again.", Now::Text, Sample::None, 0, Mode::WFM},
            {"capture", "The stronger one wins", "capture effect interference af alternative", {
                {S::Capture, 0, "When two FM stations share a frequency, you do not hear a mix. The radio locks to the stronger one and the other vanishes."},
                {S::Capture, 1, "Driving between two towns, it can flip from one to the other within a few metres. That is called the capture effect."},
                {S::Rds, 2, "RDS also lists the other frequencies of the same station. A car radio tries them and hops across without you noticing."}},
                "Two FM signals on one frequency. You hear", {"Both together", "The stronger one", "Neither, always"}, 1, "FM locks to the stronger one. With AM you would hear both.", Now::Station}}},
        {"Two-way radio", {
            {"simplex", "Taking turns", "simplex ptt talk push over", {
                {S::Simplex, 0, "Most hand radios use one frequency for both sides. You press to talk and let go to listen. Only one can talk at a time."},
                {S::Simplex, 1, "If two press together, a listener hears the stronger one or only a mess, and neither of the two knows it."},
                {S::Simplex, 0, "That is why people say 'over'. On this kind of channel one frequency gives you the whole conversation."}},
                "On one shared frequency you hear", {"Both sides, in turn", "Only the caller", "Only the base"}, 0, "Everybody sends on it, one after another.", Now::Strength, Sample::Clash, 446.00625e6},
            {"repeaters", "Repeaters", "repeater relay mountain input output shift offset", {
                {S::Repeater, 0, "A hand radio does not reach far. A repeater on a mountain listens on one frequency and sends all it hears on another, much stronger."},
                {S::Repeater, 1, "It has to use two, because it listens and sends at the same moment. On one frequency it would only hear itself."},
                {S::Repeater, 2, "The gap is usually fixed: 0.6 MHz for amateurs at 145 MHz and often 7.6 MHz at 438. Ships use 4.6 MHz."},
                {S::Repeater, 3, "Listen to the output. It carries everybody, since each voice goes through the repeater. The input only helps if the talker is close to you."}},
                "Which side of a repeater do you listen to?", {"Its input", "Its output", "Both, always"}, 1, "Its output repeats everybody, from high up.", Now::Pair},
            {"pairs", "Two frequencies", "duplex split pair dual watch downlink uplink base", {
                {S::Pair, 0, "Some networks have a pair but do not repeat. The base sends on one frequency, the vehicles answer on the other."},
                {S::Pair, 1, "On one of them you hear half a conversation: questions with pauses where the answers should be. That is the clue."},
                {S::Pair, 2, "Tap U twice and SDR Pro watches both. Then the answers fill the gaps. The base is easier to hear, the vehicles only when near."},
                {S::Repeater, 3, "A repeater needs none of this. DMR repeaters too send both sides on their output, so one frequency is enough there."}},
                "When do you need both frequencies?", {"On every repeater", "With radio stations", "When nobody repeats the answers"}, 2, "Half a conversation on a channel is the sign of a pair without a repeater.", Now::Pair},
            {"tones", "Hidden tones", "ctcss dcs tone pl subtone privacy code", {
                {S::Tone, 0, "Many radios send a low hum under the voice, between 67 and 254 Hz. Speakers cut it, so nobody notices. It is called CTCSS."},
                {S::Tone, 1, "A radio set to that tone opens its speaker only when the hum fits. So several groups can share one channel in peace."},
                {S::Tone, 2, "Boxes call this a privacy code, but nothing is hidden: SDR Pro hears everyone and shows the tone. DCS does the same with a slow code."}},
                "Does a privacy code hide the talk?", {"Yes, completely", "Only at night", "No, anyone can hear it"}, 2, "It only decides when a speaker opens. The voice itself is open.", Now::Tone, Sample::None, 446.00625e6},
            {"squelch", "Squelch", "squelch mute hiss threshold silence", {
                {S::Squelch, 0, "With no signal, an FM receiver hisses loudly. Squelch keeps the speaker shut while there is only noise."},
                {S::Squelch, 1, "When something rises above the line, the sound opens. When it ends, the silence is back."},
                {S::Squelch, 2, "Set it too high and weak voices are lost. Too low and it crackles. Q goes through the steps: pick the lowest one that stays quiet."}},
                "A weak voice never comes through. Try", {"A lower squelch", "A higher squelch", "Another band"}, 0, "The line may simply be above that voice.", Now::Strength, Sample::Hiss},
            {"channels", "Channels and PMR446", "pmr446 channel spacing licence free walkie talkie", {
                {S::Channels, 0, "A band is cut into channels at fixed steps, mostly 12.5 kHz. Radios show a number, but behind it is always a frequency."},
                {S::Channels, 1, "PMR446 needs no licence in Europe: 16 channels just above 446 MHz with half a watt. Children, hikers and building sites use it."},
                {S::Channels, 2, "A strong radio close by can spill into the next channel. If a voice sounds rough and thin, try one step up or down."}},
                "What is channel 1 of PMR446?", {"A secret code", "446.00625 MHz", "A repeater"}, 1, "A channel number is just a short name for a frequency.", Now::None, Sample::None, 446.00625e6},
            {"spelling", "The spelling alphabet", "alphabet alfa bravo charlie phonetic nato spell call sign", {
                {S::Spelling, 0, "On a bad link B, D and P sound alike. So letters are spoken as words everybody knows: Alfa, Bravo, Charlie and so on."},
                {S::Spelling, 1, "You will hear it in callsigns. Amateurs, pilots and ships all use the same 26 words, whatever language they speak."},
                {S::Spelling, 2, "An amateur callsign begins with its country. E7 is Bosnia and Herzegovina, 9A Croatia, S5 Slovenia, YU Serbia, DL Germany."}},
                "Echo Seven Alfa is", {"E7A", "A7E", "EA7"}, 0, "Each word stands for its first letter."},
            {"trunked", "Networks that hop", "trunk trunking control channel tier iii", {
                {S::Trunk, 0, "Large networks share a handful of channels. One of them, the control channel, sends all the time and tells each radio where to go."},
                {S::Trunk, 1, "A call gets whichever channel is free, and the next answer may be on another. That is why a talk can stop in the middle."},
                {S::Trunk, 2, "The channel that never goes quiet and only buzzes is the control channel. The voices are on its neighbours."}},
                "A signal that buzzes day and night is often", {"A broken radio", "A control channel", "An aircraft"}, 1, "It keeps the whole network in step, so it never stops."},
            {"narrow", "Splitting a channel", "fdma tdma narrow 6.25 12.5 width digital", {
                {S::Narrow, 0, "An old FM channel was 25 kHz wide, later 12.5. A digital voice needs less room: NXDN and dPMR fit one call into 6.25 kHz."},
                {S::Narrow, 1, "DMR shares in another way: two calls take turns on one wide channel. With NXDN and dPMR each call has a narrow one of its own."},
                {S::Which, 0, "On the waterfall a narrow call is a line half as thick as DMR, and without gaps, because nobody else has a turn."}},
                "How do NXDN and dPMR fit more calls in?", {"By taking turns", "With narrower channels", "By talking faster"}, 1, "Each call has a channel of its own, only 6.25 kHz wide."},
            {"nxdn", "NXDN", "nxdn idas nexedge icom kenwood ran radio access number", {
                {S::Nxdn, 0, "Icom and Kenwood made NXDN together. Their radios are called IDAS and NEXEDGE. Every radio has a number and calls a group."},
                {S::Nxdn, 1, "Each system also has a RAN, 0 to 63. It works like a colour code: a radio opens only for its own, so neighbours don't disturb."},
                {S::Nxdn, 2, "SDR Pro shows who calls which group and plays open speech. An encrypted call gets a lock and stays silent."}},
                "What is a RAN good for?", {"Keeping systems apart", "Hiding the speech", "Counting the calls"}, 0, "Radios stay silent for every number but their own.", Now::Colour, Sample::Buzz},
            {"nxdncontrol", "The channel that directs", "nxdn control channel trunking network site", {
                {S::Trunk, 0, "Big NXDN networks keep one channel for directions only. It never stops, and radios wait there until somebody calls them."},
                {S::Trunk, 1, "When a call starts it says: group 40, go to channel 2. The whole group jumps there and comes back when the call is over."},
                {S::Trunk, 2, "SDR Pro shows those directions and the network's number. The speech is on a neighbour: look with Up and Down."}},
                "What does a control channel carry?", {"All the calls", "Directions, no speech", "Music"}, 1, "It only says who should go where.", Now::Main},
            {"dpmr", "dPMR", "dpmr digital pmr446 seven digits star", {
                {S::Dpmr, 0, "dPMR is a European standard for simple digital radios. Some licence-free ones speak it, on 32 narrow channels at 446 MHz."},
                {S::Dpmr, 1, "A radio has seven digits, and a star stands for any digit. So 123**** calls everybody whose number starts with 123."},
                {S::Colour, 1, "A colour code keeps neighbours apart, as in DMR, but here there are 64. Short texts can travel along with the speech."}},
                "Who hears a call to 12345**?", {"One radio", "Up to a hundred radios", "Everybody"}, 1, "Two stars, ten digits each: a hundred numbers.", Now::Group, Sample::None, 446.115625e6},
            {"whichdigital", "Which digital is it?", "digital modes recognise identify buzz width tetra dmr nxdn dpmr", {
                {S::Which, 0, "They all buzz in FM, but the width gives them away: TETRA 25 kHz, DMR 12.5, NXDN and dPMR mostly 6.25."},
                {S::Which, 1, "So does the rhythm. A TETRA mast never stops. A DMR hand radio pulses, since it sends only in its own half of the time."},
                {S::Nxdn, 2, "You need not know: SDR Pro tries them all at once, and the label at the top left changes when it is sure."}},
                "A 25 kHz wide buzz that never stops is likely", {"TETRA", "dPMR", "A walkie-talkie"}, 0, "Wide and always on: a TETRA mast.", Now::None, Sample::Buzz},
            {"busytimes", "When is it busy?", "history last hours past waterfall statistics busy", {
                {S::Past, 0, "Most channels are quiet most of the time. While it is open, the app remembers the waterfall, up to four hours. Tab, then T."},
                {S::Past, 1, "Move the cross onto a mark to see its frequency and time. Enter tunes there, and you are ready for the next call."},
                {S::Past, 2, "Tab, then B counts for you: which channels are used most, at which hours most goes on, and who calls the most."}},
                "You missed a call ten minutes ago. Look in", {"The last hours, Tab T", "Options", "The map"}, 0, "The mark it left in the waterfall is still there."},
            {"finding", "Finding a transmitter", "find locate direction fox hunt bearing map source", {
                {S::Finder, 0, "One receiver cannot tell where a signal comes from. It only knows how strong it is. But strength changes as you move."},
                {S::Finder, 1, "Tab, then F opens the finder. It beeps higher and faster as the signal grows. Walk, and keep to where it climbs."},
                {S::Finder, 2, "Hold the antenna close to your chest and turn around slowly. Your body blocks the signal: at the weakest point it is behind you."},
                {S::Finder, 3, "Do that from two or three places. S on the map draws each direction, and where they cross is the transmitter."},
                {S::Finder, 1, "Then go there. M on that page notes how strong it is in each street, and the area shrinks. Walls reflect, so take many."}},
                "Your body blocks the signal most when it is", {"In front of you", "Above you", "Behind you"}, 2, "You stand between it and the antenna on your chest.", Now::Strength}}},
        {"DMR", {
            {"dmr", "What DMR is", "dmr digital mobile radio tier", {
                {S::Vocoder, 0, "Digital Mobile Radio turns a voice into numbers before it is sent. Companies, taxis, security and amateurs use it."},
                {S::Slots, 0, "It fits two conversations into a channel that used to hold one, and sends names, texts and positions along with them."},
                {S::Capture, 2, "An analog voice drowns in hiss little by little. A digital one stays clear to the edge, then breaks up and is gone."}},
                "What happens at the edge of DMR range?", {"It gets quieter", "It breaks up, then stops", "It turns to hiss"}, 1, "The numbers arrive right or they do not. There is little in between.", Now::Slots, Sample::Buzz},
            {"slots", "Time slots", "slot timeslot tdma ts1 ts2 lane", {
                {S::Slots, 0, "Two conversations share one frequency by taking turns, 30 milliseconds each. It is too quick for the ear, so both sound unbroken."},
                {S::Slots, 1, "The radio puts each half back together. Slot 1 and slot 2 are like two separate channels, with different people on them."},
                {S::Slots, 2, "That is why the DMR screen has two lanes. When both are busy, SDR Pro plays one, and the lane it plays is lit."}},
                "How many calls fit on one DMR channel?", {"One", "Two", "Sixteen"}, 1, "Two time slots, so two calls at once.", Now::Slots},
            {"colour", "Colour code", "color code colour code cc", {
                {S::Colour, 0, "A number from 0 to 15 in every burst. Two repeaters may share a frequency far apart, and the code tells their radios whose it is."},
                {S::Colour, 1, "A radio set to code 1 stays silent when it hears code 7, even if that one is stronger. It is like a door number, not a lock."},
                {S::Colour, 2, "SDR Pro needs no setting: it reads the code and shows it. If it changes on the same frequency, you are hearing another repeater."}},
                "What is a colour code for?", {"Telling repeaters apart", "Hiding the speech", "Colouring the screen"}, 0, "Repeaters on the same frequency use different codes.", Now::Colour},
            {"talkgroup", "Talkgroup", "talk group tg target private call", {
                {S::Group, 0, "A number that says who the call is for. Every radio receives it, but only those set to that group open the speaker."},
                {S::Group, 1, "In a company, drivers may be group 1 and the workshop group 2. They share the channel and never hear each other."},
                {S::Group, 2, "A call can also go to a single radio. That is a private call. It is private only because the others keep quiet, not because it is locked."},
                {S::Linked, 1, "In amateur networks a group spans many repeaters. By custom 91 is worldwide, and 218 is Bosnia and Herzegovina."}},
                "Who receives a call to talkgroup 218?", {"Only group 218", "Nobody else can", "All, but only 218 plays it"}, 2, "The group is a filter inside each radio, so SDR Pro can play every open call.", Now::Group},
            {"radioid", "Radio ID", "id caller name callsign radioid", {
                {S::RadioId, 0, "Each radio sends its own number with every call. So you see who is talking even before they say a word."},
                {S::RadioId, 1, "Amateur numbers are listed in public. SDR Pro looks them up in its own copy and shows callsign, name and town."},
                {S::RadioId, 2, "The first digits are the country, as in mobile phones: 218 is Bosnia and Herzegovina. Company radios just use small numbers."}},
                "Where does the name on the screen come from?", {"The radio sends it", "A public list", "The repeater"}, 1, "The radio sends its number, and the list gives the name for it.", Now::Id},
            {"idle", "Quiet but strong", "idle silent filler repeater quiet strong nothing hear", {
                {S::Idle, 0, "A DMR repeater often keeps sending when nobody talks. It sends filler, so radios stay in step with its clock."},
                {S::Idle, 1, "So the bars are full and you hear nothing. That is normal. The signal is there, just without a voice in it."},
                {S::Idle, 2, "Leave it running. When somebody talks, their name comes up and the speech starts by itself. The strip shows who was there before."}},
                "A strong DMR channel is silent. Most likely", {"The app is broken", "It is locked", "Nobody is talking"}, 2, "The repeater sends filler between the calls.", Now::Idle},
            {"vocoder", "From voice to numbers", "vocoder ambe codec robot robotic speech", {
                {S::Vocoder, 0, "The radio does not send the sound itself. Every 20 milliseconds it measures the voice: how high, how loud and which shape."},
                {S::Vocoder, 1, "All that fits in 49 bits. A phone call uses about 26 times as many. The other end builds a new voice from the numbers."},
                {S::Vocoder, 2, "That is why voices sound a little like a robot, and music or wind sounds strange. It only knows how to describe speech."}},
                "Why does DMR sound a bit robotic?", {"The speech is rebuilt", "The signal is weak", "The speaker is small"}, 0, "You hear a voice made anew from a few numbers.", Now::Speech},
            {"buzz", "The raw buzz", "raw buzz noise 4fsk symbol level", {
                {S::Buzz, 0, "Without decoding, DMR is a harsh buzz. The signal jumps between four levels, 4800 times a second."},
                {S::Buzz, 1, "Four levels can stand for two bits: 00, 01, 10 or 11. So 4800 jumps carry 9600 bits a second."},
                {S::Slots, 0, "The drumming inside the buzz is the change of time slots, about 33 bursts a second. With practice you know DMR by ear."},
                {S::Buzz, 0, "To hear it on a DMR channel press Tab, then Z. Again brings the speech back."}},
                "How many bits does one jump carry?", {"One", "Two", "Four"}, 1, "Four levels give four choices, and that is two bits.", Now::None, Sample::Buzz},
            {"late", "Joining in the middle", "late entry superframe header terminator frame", {
                {S::Frames, 0, "A call begins with a header: who, and to which group. Then come bursts of speech in sets of six, a little over a third of a second."},
                {S::Frames, 1, "Between the speech, the same facts are repeated in small pieces. Four of them make the whole again."},
                {S::Frames, 1, "So whoever tunes in late still learns who is talking, within a moment. On the screen the name appears just after the voice."}},
                "You tune in during a call. The name comes", {"Never", "At the end", "Within a moment"}, 2, "It is repeated in every set of six bursts."},
            {"encrypted", "Encrypted calls", "encryption encrypted key privacy lock secret aes", {
                {S::Lock, 0, "Some networks mix the speech with a secret key. Only radios holding the same key can undo it."},
                {S::Lock, 1, "To everybody else it is noise. SDR Pro does not try to break it, and stays silent instead of playing garble."},
                {S::Lock, 2, "Who calls and which group is usually still sent openly, so that much is shown, with a lock beside it."}},
                "What can be seen of an encrypted call?", {"The speech", "Who calls whom", "The key"}, 1, "The label on the outside is readable, the content is not.", Now::Speech},
            {"dmrdata", "Texts and positions", "sms text gps position data arrive register", {
                {S::DmrData, 0, "DMR carries more than voices. Radios send short texts, check in when switched on, and answer whether they are in range."},
                {S::DmrData, 1, "Some report where they are, by themselves or when asked. If it is sent openly, SDR Pro reads it and keeps it with the messages."},
                {S::Idle, 1, "To the ear it is a short buzz without a voice. J shows what came in on this frequency."}},
                "A short burst without a voice is often", {"A fault", "An echo", "Data, like a text"}, 2, "Texts, positions and check-ins go out in short bursts."},
            {"linked", "Repeaters in a network", "network brandmeister internet hotspot link roaming", {
                {S::Linked, 0, "Many repeaters are joined over the internet. Talk into one, and every repeater carrying that group sends you out."},
                {S::Linked, 1, "So a small radio in Mostar can talk to Japan. The last stretch is always radio, the long way is cable."},
                {S::Linked, 2, "A group you call can stay switched on for some minutes. That is why far voices suddenly appear on a local repeater."}},
                "How does a hand radio reach another country?", {"By satellite", "Through linked repeaters", "With more power"}, 1, "The internet covers the distance between the repeaters.", Now::Group}}},
        {"TETRA", {
            {"tetra", "What TETRA is", "tetra trunked radio emergency police ambulance airport tram network", {
                {S::TetraWork, 0, "A digital radio network for work that cannot wait: police, ambulance, airports, trams. The name is short for Terrestrial Trunked Radio."},
                {S::TetraWork, 1, "It works like a small phone network of its own. A base station on a hill serves an area, and radios press to talk instead of dialling."},
                {S::TetraWork, 2, "A call is set up in about a third of a second, and one press can reach hundreds of people. No phone does that."}},
                "What is TETRA made for?", {"Teams at work", "Music", "Satellites"}, 0, "One press, and the whole group hears it at once.", Now::Network},
            {"tetraslots", "Four in one", "slot timeslot tdma frame multiframe four", {
                {S::TetraSlots, 0, "Four slots share one frequency, 25 kHz wide. Each has it for 14 milliseconds, then the next. DMR does the same with two."},
                {S::TetraSlots, 1, "The receiver puts the pieces of one slot in a row, and a call sounds unbroken. So four calls fit where one used to be."},
                {S::TetraSlots, 2, "Every 18th round carries no speech. It keeps everybody in step and brings news. The voice does not miss it, because it is sent a little faster."}},
                "How many calls fit on one TETRA frequency?", {"Two", "Four", "Eighteen"}, 1, "Four time slots, so four calls at once.", Now::Slots},
            {"tetracell", "Always on the air", "base station cell mcc mnc colour code country network always on carrier", {
                {S::TetraCell, 0, "A TETRA base sends day and night, also when nobody talks. In the waterfall it is a steady band, 25 kHz wide and flat on top."},
                {S::TetraCell, 1, "Again and again it says who it is: the country, the number of the network and a colour code. 218 is Bosnia and Herzegovina."},
                {S::TetraCell, 2, "It also tells where radios may answer, how strongly they may send, and what the time is. All of that is open for anyone to read."}},
                "A flat steady band near 420 MHz is most likely", {"A lost phone", "A fault", "A TETRA station"}, 2, "It never pauses, because radios keep time by it.", Now::Network},
            {"tetramain", "The main channel", "control channel main announce call setup carrier follow", {
                {S::TetraCalls, 0, "A station often has several frequencies, but only one main channel. There, in slot 1, every call is announced."},
                {S::TetraCalls, 1, "'Group 4001, go to the second frequency, slot 3.' The radios of that group jump there and hear the call. The others stay."},
                {S::TetraCalls, 2, "So a frequency can be strong and yet silent. SDR Pro shows which one is the main channel, and where the calls are."}},
                "Where is a call announced?", {"In slot 1 of the main channel", "On every frequency", "By telephone"}, 0, "All waiting radios listen there.", Now::Main},
            {"tetragroups", "Groups and numbers", "group ssi issi gssi number radio private call emergency", {
                {S::Group, 0, "Every radio and every group has a number of up to eight digits. A call goes to a group, and all its radios open at once."},
                {S::Group, 2, "A radio can also call a single other one, almost like a phone. The red button starts an emergency call, which goes before all others."},
                {S::TetraCalls, 1, "There is no public list of names. SDR Pro shows the numbers, gives each talker a colour, and marks an emergency."}},
                "What does a number like 4001 stand for?", {"A frequency", "A group or a radio", "A password"}, 1, "Only the network knows who stands behind it.", Now::Group},
            {"tetraturns", "Four turns", "phase dqpsk psk constellation symbol points raw", {
                {S::TetraTurns, 0, "DMR changes its frequency. TETRA turns the phase of the wave instead: a small or a large turn, to the left or to the right."},
                {S::TetraTurns, 1, "Four turns stand for two bits: 00, 01, 10 or 11. With 18 000 turns a second that makes 36 000 bits."},
                {S::TetraTurns, 2, "Drawn as dots, a clean signal gives four tight clouds. Noise spreads them. Press Tab, then Z on a TETRA channel to see it live."}},
                "What carries the bits in TETRA?", {"How loud the wave is", "Turns of the wave", "Its colour"}, 1, "How far the wave turned says which two bits were sent."},
            {"tetravoice", "A voice in 137 bits", "acelp codec speech vocoder voice", {
                {S::TetraVoice, 0, "Speech is cut into pieces of 30 milliseconds. Of each, only 137 bits are sent: the shape of the mouth, the pitch, and a few pulses."},
                {S::TetraVoice, 1, "The receiver sends the pulses through a filter shaped like that mouth. It is closer to the real sound than DMR, which only describes it."},
                {S::TetraVoice, 2, "The bits that matter most get the best protection. If they still arrive broken, the last sound is held for a moment, so there is no crack."}},
                "What does a TETRA radio send of a voice?", {"A recording", "Written words", "Shape, pitch and pulses"}, 2, "From these the voice is built again at the other end.", Now::Speech},
            {"tetraecho", "Echoes between hills", "echo multipath reflection equalizer fading blur mountain", {
                {S::TetraEcho, 0, "A signal also reaches you by way of hills and houses. That is a longer path, so a copy arrives a few millionths of a second late."},
                {S::TetraEcho, 1, "The copy lies over the next symbol and blurs it. Then the signal is strong, and still full of mistakes."},
                {S::TetraEcho, 2, "SDR Pro learns the echo and takes it out again. If the reception stays poor, move the antenna by half a metre. Often that is enough."}},
                "A signal is strong but full of mistakes. Perhaps", {"An echo blurs it", "The battery is low", "It is too far away"}, 0, "Strength alone is not everything: the copies have to fit.", Now::Strength},
            {"tetradata", "Texts, places, sign-ins", "sds text message status position lip gps register sign in", {
                {S::DmrData, 0, "Radios send short texts and status numbers, such as 'on the way' or 'arrived'. When switched on they sign in to the network."},
                {S::DmrData, 1, "Many report where they are. If a network sends that openly, SDR Pro reads it, keeps it in the messages, and puts it on the map."},
                {S::TetraCalls, 0, "Such news travels on the main channel, between the call announcements. So that is the place to wait for it. J shows what came in."}},
                "Where do most messages appear?", {"On the main channel", "In slot 4 only", "On FM radio"}, 0, "Radios that are not in a call listen there."},
            {"tetralock", "Open or encrypted", "encryption encrypted key open lock tea secret", {
                {S::TetraLock, 0, "Police and ambulance networks mostly lock everything with keys that change. Companies often do not: then the speech is open."},
                {S::TetraLock, 1, "The station itself says whether it offers encryption, and most messages carry a mark that says if they are locked. SDR Pro reads both."},
                {S::TetraLock, 2, "A locked call stays silent and gets a padlock. SDR Pro does not try to open it. Often even the numbers are hidden."},
                {S::Closed, 2, "Open does not mean that you may use it. What you overhear is often not meant for you, and the rules differ by country."}},
                "How does SDR Pro treat a locked call?", {"It opens it", "It marks it and stays silent", "It records it"}, 1, "Without the key there is nothing to hear, and it is not ours to open.", Now::Speech},
            {"tetrascreen", "Reading the screen", "screen lane control free slot help", {
                {S::TetraScreen, 0, "Four lanes, one for each slot. A bar is a call, with a colour for each talker, and red for an encrypted one. 'Control' is the network's own talk."},
                {S::TetraScreen, 1, "Below is the network: country, number and area. The last line changes: where the calls are, neighbours, the time, new messages."},
                {S::TetraScreen, 2, "Press Enter, then I for everything the station says. J has the messages, and Tab, then X keeps the calls you hear."}},
                "What does a red bar mean?", {"A fault", "The strongest call", "An encrypted call"}, 2, "It is there, but locked.", Now::Slots},
            {"tetraroam", "Moving about", "roaming neighbour handover area direct mode dmo gateway cell", {
                {S::TetraRoam, 0, "Each station lists its neighbours. A radio on the move measures them and changes over by itself before the signal gets too weak."},
                {S::TetraRoam, 1, "SDR Pro shows that list as well. Tune to a neighbour: you may receive it too, and other calls are heard there."},
                {S::TetraRoam, 2, "Without any station, in a tunnel or a valley, radios talk straight to each other. That is direct mode. SDR Pro follows stations only."}},
                "What does a radio do when it leaves an area?", {"It switches off", "It changes to a neighbour", "It gets louder"}, 1, "It knows the neighbours from the list the station sends.", Now::Main}}},
        {"Aircraft", {
            {"sky", "Why you hear the plane", "aircraft plane pilot tower range altitude", {
                {S::Sky, 0, "An aircraft at 10 kilometres height sees more than 350 kilometres in every direction. Nothing stands between it and you."},
                {S::Sky, 1, "The tower's antenna is near the ground, behind houses and hills. So you often hear the pilot's answer, but not the question."},
                {S::Sky, 2, "On the Air screen each transmission is a bar. The tall ones are most likely in the air, the short ones on the ground."}},
                "You hear only one side. It is mostly", {"The tower", "The pilot", "The weather"}, 1, "The pilot is high up and in plain sight.", Now::Strength, Sample::None, 0, Mode::AM},
            {"flight", "Who talks to whom", "tower ground approach area atis control delivery", {
                {S::Handoff, 0, "A flight is handed along. Ground guides it to the runway, Tower lets it take off, Approach leads it away, Area watches it at height."},
                {S::Handoff, 0, "Each has its own frequency. At the end of a call you hear the next one read out, like 'contact 134.1'. Type it and follow."},
                {S::Handoff, 1, "Pilots repeat every instruction, so an error is caught at once. Big airports also send recorded weather, the ATIS, round the clock."}},
                "Why do pilots repeat what they are told?", {"To catch mistakes", "The radio is bad", "To save time"}, 0, "It is called a readback, and the controller listens for errors.", Now::None, Sample::None, 0, Mode::AM},
            {"amair", "Why aircraft use AM", "am airband 121.5 emergency guard whistle", {
                {S::BothHeard, 0, "With FM the stronger signal hides the weaker. A pilot in need could be covered up and nobody would know."},
                {S::BothHeard, 1, "With AM both are heard, with a whistle between them. The controller knows that two were calling and asks again."},
                {S::BothHeard, 2, "121.500 MHz is kept free for emergencies, everywhere in the world. It is almost always silent, and that is good."}},
                "Two pilots call at once in AM. You hear", {"Both, and a whistle", "The stronger only", "Silence"}, 0, "Their carriers beat against each other, and that is the whistle.", Now::None, Sample::Clash, 121.5e6, Mode::AM},
            {"names833", "Channel names", "8.33 channel spacing 25 khz name", {
                {S::Spacing, 0, "The old steps of 25 kHz ran out. In Europe each was cut into three, 8.33 kHz apart, to make room."},
                {S::Spacing, 1, "Exact frequencies would be hard to say, so channels have short names. 118.010 really means 118.0083 MHz."},
                {S::Spacing, 1, "Type the name just as you hear it or read it on a chart. SDR Pro tunes to the frequency that it stands for."}},
                "Channel 118.010 is", {"Exactly 118.010 MHz", "A typing error", "A name for 118.0083 MHz"}, 2, "Names were chosen to be easy to say and hard to mix up.", Now::None, Sample::None, 118.0083e6, Mode::AM},
            {"acars", "Aircraft messages", "acars data link text message airline", {
                {S::Acars, 0, "Aircraft also send texts to their airline, called ACARS. A short burst of tones, half a second long, on a few fixed channels."},
                {S::Acars, 1, "Take-off and landing times, weather, gate and engine reports. Many are codes only the airline understands."},
                {S::Acars, 0, "In Europe try 131.725 and 131.525 MHz. Near a busy route something arrives every few minutes. The registration and flight are in it."}},
                "What is ACARS?", {"A pilot's voice", "A kind of radar", "Text from aircraft"}, 2, "Short data messages between an aircraft and its airline.", Now::None, Sample::Acars, 131.725e6, Mode::AM}}},
        {"Data signals", {
            {"bits", "Bits on the air", "bit fsk baud symbol data digital afsk", {
                {S::Bits, 0, "Data is only ones and zeros. The simplest way to send them is two tones: high for one, low for zero."},
                {S::Bits, 1, "Eight bits in a row can stand for one letter. The receiver only needs to know how fast they come. That speed is the baud rate."},
                {S::Bits, 2, "Before the data comes a pattern everybody knows. It says where the first bit starts, like a knock on the door."}},
                "What does the baud rate say?", {"How loud it is", "How fast symbols come", "How long the text is"}, 1, "At 1200 baud there are 1200 symbols a second.", Now::None, Sample::Afsk},
            {"check", "Is it right?", "crc check error correction fec parity hamming", {
                {S::Check, 0, "Noise can flip a bit. So the sender adds a few extra ones, worked out from the rest. If they do not fit, something is wrong."},
                {S::Check, 1, "With enough extra bits the receiver can even tell which one flipped, and turn it back. DMR and satellites live from this."},
                {S::Check, 0, "SDR Pro shows a message only when the check fits. Better nothing than something false."}},
                "What are the extra bits for?", {"Finding errors", "Hiding the text", "Going faster"}, 0, "They must match the message, or it is thrown away or repaired."},
            {"aprs", "Positions by radio", "aprs position gps map tracker ax25", {
                {S::Aprs, 0, "Amateurs send their place and a short note on 144.800 MHz. It is called APRS. Cars, hikers, balloons and weather stations use it."},
                {S::Aprs, 1, "Relay stations on hills hear a packet and send it once more, so it travels much further than the little transmitter could."},
                {S::Aprs, 0, "Each packet is a rasp of about a second. SDR Pro reads callsign, place, speed and text out of it."}},
                "Where does Europe send APRS?", {"144.800 MHz", "100.000 MHz", "433.920 MHz"}, 0, "One frequency for all, so everybody hears everybody.", Now::None, Sample::Afsk, 144.8e6},
            {"balloons", "Weather balloons", "radiosonde balloon rs41 weather sonde", {
                {S::Balloon, 0, "Weather services let balloons go, often twice a day, around noon and midnight UTC. A small transmitter hangs below."},
                {S::Balloon, 1, "It climbs about 5 metres a second and reports its place, and usually temperature and humidity, all the way up."},
                {S::Balloon, 2, "Around 30 kilometres high the balloon bursts, and the box falls by parachute. Some people track them and collect them."}},
                "How high do weather balloons get?", {"About 3 kilometres", "About 30 kilometres", "Into orbit"}, 1, "Three times as high as airliners fly.", Now::None, Sample::None, 403e6},
            {"sensors", "Sensors and remotes", "433 868 sensor thermometer remote doorbell meter ook", {
                {S::Sensor, 0, "On 433.92 MHz, garden thermometers call out a short burst about once a minute. Nobody answers: they only talk, to save the battery."},
                {S::Sensor, 1, "Most just switch the carrier on and off, and the length of the pauses gives the bits. It is as simple as data gets."},
                {S::Sensor, 2, "Doorbells and car keys share the frequency. A car key sends a new code every time, so a copied one is worthless."}},
                "How do most of these sensors send bits?", {"In stereo", "By switching on and off", "By voice"}, 1, "It is called on-off keying.", Now::None, Sample::None, 433.92e6},
            {"stations", "Weather stations", "868 weather station rain wind ecowitt bresser fsk soil", {
                {S::Weather, 0, "A garden weather station sends wind, rain, heat and light to a display indoors, many of them every 10 to 60 seconds."},
                {S::Weather, 1, "In Europe many use 868.3 MHz. Instead of switching on and off they jump between two tones, which stands more noise."},
                {S::Weather, 2, "Each picks a number for itself, often a new one after the batteries were changed. Then it shows up here under a new name."}},
                "Where do many newer stations send?", {"868.3 MHz", "100.0 MHz", "145.8 MHz"}, 0, "Older and simpler ones are on 433.92 MHz.", Now::None, Sample::None, 868.3e6},
            {"tyres", "Tyres that talk", "tpms tyre tire pressure car wheel", {
                {S::Tyre, 0, "In many cars each wheel has a sensor with a tiny battery. While the wheel turns it sends pressure and heat about once a minute."},
                {S::Tyre, 1, "Parked, it is mostly silent, so the battery lasts for years. If the air goes quickly it sends at once and a light comes on."},
                {S::Tyre, 0, "It uses 433.92 MHz in Europe and reaches a few metres. SDR Pro leaves out the sensor's number, so no car can be followed."}},
                "When does a tyre sensor send regularly?", {"While driving", "While parked", "Only when flat"}, 0, "Turning wakes it up.", Now::None, Sample::None, 433.92e6},
            {"landing", "Where will it land?", "balloon radiosonde landing wind parachute hunt chase", {
                {S::Landing, 0, "Every height has its own wind, and the balloon drifts with it. On its way up SDR Pro notes how each layer pushed it."},
                {S::Landing, 1, "Falling, it meets the same winds again: fast at first in thin air, about 5 metres a second near the ground."},
                {S::Landing, 2, "So the landing can be worked out before the balloon bursts. The ring on the map (G) is that guess. It gets better all the time."},
                {S::Balloon, 2, "Want to look for one? Stay off railways, busy roads and other people's land. The box is light and its battery small."}},
                "Why can the landing be guessed?", {"It always lands in one place", "It measured the winds going up", "The box can steer"}, 1, "It comes down through the same air.", Now::None, Sample::None, 403e6},
            {"pagers", "Pagers", "pocsag pager beeper message", {
                {S::Pager, 0, "Pagers still exist, in hospitals and fire brigades. Text goes out from strong towers to everybody, and only one pager beeps."},
                {S::Pager, 0, "First comes the pager's number, then the text, at 512, 1200 or 2400 bits a second. Nothing about it is hidden."},
                {S::Pager, 1, "Such texts may be personal. In many countries what is not meant for you must not be passed on or used."}},
                "How does a pager know a text is for it?", {"By its number", "By the time of day", "It asks the tower"}, 0, "A pager only listens. It waits for its own number.", Now::None, Sample::Pager, 466.075e6},
            {"ships", "Ships on the map", "ais ship vessel marine boat mmsi collision", {
                {S::Ship, 0, "Bigger ships send name, place, course and speed on 161.975 and 162.025 MHz. All see each other in time, so none collide."},
                {S::Ship, 1, "They share by timetable: a minute has 2250 slots on each channel. A ship says which slots it takes next, and others keep off."},
                {S::Ship, 2, "The place comes every 2 to 10 seconds under way, at anchor every 3 minutes. The name comes only every 6 minutes."},
                {S::Ship, 0, "G puts them on the map. These waves go nearly straight, so from a hill you hear much further out to sea than from the shore."}},
                "A ship shows only a number. Why?", {"It is hiding", "Its name comes less often", "It is too small"}, 1, "Wait a few minutes and the name appears.", Now::None, Sample::None, 162.025e6},
            {"pictures", "Pictures by radio", "sstv picture image satellite meteor iss lrpt weather", {
                {S::Picture, 0, "Slow-scan TV sends a picture as tones: low for dark, high for bright, line after line. One picture takes one or two minutes."},
                {S::Picture, 1, "The space station does it now and then on 145.800 MHz. Then a simple antenna is enough, because it flies right above you."},
                {S::Satellite, 0, "Weather satellites circle over the poles and send the ground below them live, near 137 MHz. A pass lasts about ten minutes."}},
                "In slow-scan TV a high tone means", {"A bright dot", "A dark dot", "The end"}, 0, "Brightness is turned into pitch.", Now::None, Sample::Sstv, 145.8e6},
            {"closed", "What stays closed", "encrypted gsm phone police law legal", {
                {S::Closed, 0, "Phones, police radio and many company networks are encrypted. You can see that they are there, and nothing more."},
                {S::Closed, 1, "SDR Pro names them and leaves them alone. It reads only what is sent openly."},
                {S::Closed, 2, "Receiving is not the same as being allowed to use it. The rules differ from country to country, so look up yours."}},
                "SDR Pro finds an encrypted network. It", {"Breaks the key", "Names it, and that is all", "Records the calls"}, 1, "Without the key there is nothing to hear."}}},
        {"Morse school", {
            {"morse", "What Morse is", "morse cw telegraph dit dah", {
                {S::MorseShape, 0, "Two sounds make every letter: a short one, dit, and a long one, dah. K is dah dit dah. It has its own little rhythm."},
                {S::MorseShape, 1, "Letters used often are short. E is one dit, T one dah. Rare ones like Q and Y are long."},
                {S::MorseShape, 2, "It needs only a carrier switched on and off, so it is very narrow and gets through when voices are lost in noise."}},
                "Why is E just one dit?", {"It comes first", "It is used most", "By accident"}, 1, "In English E is the most common letter, so it got the shortest code.", Now::None, Sample::Morse},
            {"learnmorse", "How to learn it", "koch farnsworth method practice", {
                {S::MorseLearn, 0, "Learn sounds, not dots on paper. Whoever counts dots gets stuck. Hear the whole letter as one sound, like a word."},
                {S::MorseLearn, 1, "So letters come at full speed from the first day, with long pauses between them. Later only the pauses shrink."},
                {S::MorseLearn, 2, "Begin with two letters. When 9 of 10 are right, one more joins. The school does this for you and repeats the hard ones more often."},
                {S::MorseLearn, 3, "Ten to fifteen minutes a day beat two hours on Sunday. Stop while it is still fun."}},
                "What should you learn?", {"The dots and dashes", "The sound of each letter", "The chart by heart"}, 1, "Counting is too slow. A sound is known at once.", Now::None, Sample::Morse},
            {"timing", "Timing", "wpm speed paris unit spacing", {
                {S::MorseTime, 0, "A dah is as long as three dits. Between the sounds of one letter is a pause of one dit."},
                {S::MorseTime, 1, "Between letters pause three dits, between words seven. Good pauses matter more than speed when you send."},
                {S::MorseTime, 2, "Speed is counted in words a minute, with PARIS as the standard word. At 20, one dit lasts 60 milliseconds."}},
                "How long is the pause between two letters?", {"One dit", "Three dits", "Ten dits"}, 1, "Three dits, as long as one dah.", Now::None, Sample::Morse},
            {"cwcalls", "Calls and short forms", "cq 73 qth q code abbreviation", {
                {S::MorseCall, 0, "CQ means 'calling anyone'. A call goes CQ CQ DE and then the callsign. DE is French for 'from', and K invites an answer."},
                {S::MorseCall, 1, "Q codes save time: QTH is my place, QRM is interference, QSL is confirmed. They mean the same in every language."},
                {S::MorseCall, 2, "Politeness is short too. TU is thank you, 73 is best regards. And 599 says you are heard perfectly."}},
                "What does CQ mean?", {"Calling anyone", "Good bye", "Say again"}, 0, "Anybody who hears it may answer.", Now::None, Sample::Morse}}},
        {"Learn SDR Pro", {
            {"appplan", "How it fits together", "app start setup organise organize folder", {
                {S::AppPlan, 0, "Everything begins with a place, because every town has other signals. A place holds your bookmarks. K saves one while you listen."},
                {S::AppPlan, 1, "Bookmarks get labels, words of your own such as Air or Work. Each label is a list of its own in Bookmarks."},
                {S::AppPlan, 2, "Then the scanner goes round what you choose: all bookmarks, one label, or a scan list you put together."}},
                "Which holds which?", {"A label holds places", "A place holds bookmarks", "A bookmark holds places"}, 1, "First the place, then its bookmarks, then the labels on them."},
            {"applabels", "Bookmarks and labels", "label labels tag folder bookmark list sort", {
                {S::AppLabels, 0, "L opens Bookmarks. Pick one and press T. Enter puts a label on it or takes it off, and N makes a new one."},
                {S::AppLabels, 1, "Each label is a tab at the top. Left and Right go from list to list. A bookmark with two labels is in both."},
                {S::AppLabels, 2, "When you save with K, press Tab instead of Enter after the name, and the labels open straight away."}},
                "How do you put a label on a bookmark?", {"Press T on it", "Rename it", "Move it to a place"}, 0, "T opens its labels, and Enter switches one on or off."},
            {"appscan", "What to scan", "scan scanner list round skip priority", {
                {S::AppScan, 0, "Tab, then S starts the scanner. It goes from channel to channel, stops where somebody talks, and then goes on."},
                {S::AppScan, 1, "W chooses what it goes round: everything, one label, or a scan list. In Bookmarks, M scans the list that is open."},
                {S::AppScan, 2, "A scan list is a mix: whole labels and single bookmarks. Whatever gets that label later joins in by itself."}},
                "What can a scan list hold?", {"Only one label", "Only places", "Labels and bookmarks"}, 2, "Whole labels, single bookmarks, or both."},
            {"appalerts", "Alerts", "alert alerts bell ring notify", {
                {S::AppAlerts, 0, "An alert plays two notes when something comes on the air. In Bookmarks, A puts a bell on a frequency."},
                {S::AppAlerts, 1, "It can be about somebody, too: Tab, then A, then N takes a talkgroup, a radio number or a callsign."},
                {S::AppAlerts, 2, "There is one receiver, and it sees 2 MHz at a time. Let the scanner run, and alerts cover all it goes round."}},
                "An alert can only ring when", {"The channel is received", "The map is open", "The log is on"}, 0, "What the receiver is not near, it can't notice."},
            {"appfollow", "Following calls", "auto follow autofollow tetra trunk main talking", {
                {S::AppFollow, 0, "On a TETRA main channel the app goes along: when a call is announced on another channel, it tunes there."},
                {S::AppFollow, 1, "When the call is over it comes back to the main channel by itself. Esc goes back sooner."},
                {S::AppFollow, 2, "How is it known that they belong together? Each sends the same network number and colour code, and names the main channel."},
                {S::AppFollow, 3, "Tab, then E switches following off, and you stay where you tuned. The screen still says where the calls are."}},
                "What shows that two channels are one network?", {"They are close", "Network and colour code", "They sound alike"}, 1, "Both are sent all the time. Being close proves nothing."},
            {"appdeep", "Deep scan", "deep scan identify everything automatic discover find", {
                {S::AppDeep, 0, "Tab, then D. Say how long and where, and start it. First it sweeps to see what is on the air."},
                {S::AppDeep, 0, "Under Where you tick the bands you want, so FM radio can stay out. Or let it go round your bookmarks or one label."},
                {S::AppDeep, 1, "Then it goes to each signal and works out what it is. Unclear ones get another visit in the next round."},
                {S::AppDeep, 3, "It can keep what it hears as well. Under Keep in the log, choose messages, or voices too. Enter on a signal opens them."},
                {S::AppDeep, 1, "Esc leaves it running while you read or look at the map. Enter makes it wait when you want to listen yourself."},
                {S::AppDeep, 2, "At the end A saves all it recognised as bookmarks, each with a label of its kind, ready to be scanned."}},
                "Why give a deep scan more time?", {"It plays louder", "It saves power", "Some talk only rarely"}, 2, "A radio that talks once an hour is only found by somebody still listening."}}},
    };
    return all;
}

LessonAt lesson_by_id(const std::string& id) {
    const auto& ch = chapters();
    for (size_t c = 0; c < ch.size(); ++c)
        for (size_t l = 0; l < ch[c].lessons.size(); ++l)
            if (id == ch[c].lessons[l].id) return {static_cast<int>(c), static_cast<int>(l)};
    return {};
}

static std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<LessonAt> look_up(const std::string& typed) {
    std::string w = lower(typed);
    while (!w.empty() && w.back() == ' ') w.pop_back();
    while (!w.empty() && w.front() == ' ') w.erase(0, 1);
    std::vector<std::pair<int, LessonAt>> found;
    if (w.empty()) return {};
    // Where a word begins counts more than its inside, and the title more than the text.
    auto starts = [&](const std::string& s) {
        for (size_t at = s.find(w); at != std::string::npos; at = s.find(w, at + 1))
            if (at == 0 || !std::isalnum(static_cast<unsigned char>(s[at - 1]))) return true;
        return false;
    };
    const auto& ch = chapters();
    for (size_t c = 0; c < ch.size(); ++c)
        for (size_t l = 0; l < ch[c].lessons.size(); ++l) {
            const Lesson& x = ch[c].lessons[l];
            const std::string title = lower(x.title), words = " " + std::string(x.words) + " ";
            int score = 0;
            if (words.find(" " + w + " ") != std::string::npos) score = 5;
            else if (title.rfind(w, 0) == 0) score = 4;
            else if (starts(title)) score = 3;
            else if (starts(words)) score = 2;
            else if (w.size() > 2)
                for (const Step& s : x.steps)
                    if (starts(lower(s.text))) score = 1;
            if (score) found.push_back({score, {static_cast<int>(c), static_cast<int>(l)}});
        }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<LessonAt> out;
    for (const auto& f : found) out.push_back(f.second);
    return out;
}

Progress::Progress(std::string path) : path_(std::move(path)) {
    if (std::FILE* f = std::fopen(path_.c_str(), "r")) {
        char id[64];
        while (std::fscanf(f, "%63s", id) == 1) done_.insert(id);
        std::fclose(f);
    }
}

void Progress::finish(const std::string& id) {
    if (!done_.insert(id).second) return;
    if (std::FILE* f = std::fopen(path_.c_str(), "a")) {
        std::fprintf(f, "%s\n", id.c_str());
        std::fclose(f);
    }
}

int Progress::done_in(int c) const {
    int n = 0;
    for (const Lesson& l : chapters()[static_cast<size_t>(c)].lessons) n += done(l.id);
    return n;
}

int Progress::next_in(int c) const {
    const auto& l = chapters()[static_cast<size_t>(c)].lessons;
    for (size_t i = 0; i < l.size(); ++i)
        if (!done(l[i].id)) return static_cast<int>(i);
    return 0;
}
