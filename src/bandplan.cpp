#include "bandplan.h"

#include "source.h"

#include <cmath>
#include <cstdio>

// Frequencies follow the European common allocations (CEPT/ERC Report 25). Countries differ in details.
const std::vector<Band>& bands() {
    static const std::vector<Band> b = {
        {"FM radio", "Broadcast", 87.5e6, 108e6, Mode::WFM, 100e3, 180e3, 100e3, false,
         "Music and news stations. The easiest place to start. Station names come from RDS.",
         "Broadcasting since the 1950s, and still the clearest signal you will find. Each station is about 180 kHz wide because the sound is carried by swinging the frequency back and forth, and a 19 kHz pilot tone tells the radio that stereo is present. Hidden above the sound is RDS, a slow data channel at 57 kHz that carries the station name and the text you see on the second line."},
        {"DAB+ radio", "Broadcast", 174.0e6, 230e6, Mode::WFM, 1.712e6, 1.536e6, 0, false,
         "Digital radio. Each block is 1.5 MHz wide and carries many stations. Seen, not heard.",
         "One block carries a dozen or more stations as a single 1.5 MHz wide digital signal, so it looks like a flat raised plateau rather than a peak. Hearing it needs a decoder for the AAC audio inside, which is more than this receiver can do, but you can see which blocks are on the air and how strong they are."},
        {"Digital TV", "Broadcast", 470e6, 694e6, Mode::WFM, 8e6, 7.6e6, 0, true,
         "DVB-T2 channels, 8 MHz wide each. They look like a raised flat floor.",
         "Each television channel is 8 MHz wide, which is four times more than this receiver can see at once, so you only ever catch a slice. It looks like a rectangular raised floor with sharp edges. The content is digital video, free to receive but far beyond what this app can decode."},

        {"Airband voice", "Aviation", 117.975e6, 137e6, Mode::AM, 25e3 / 3, 8e3, 25e3 / 3, false,
         "Pilots and air traffic control, in AM. 121.5 is the emergency channel; 131.725 carries aircraft text (ACARS).",
         "Aviation still uses AM, deliberately: when two pilots talk at once you hear both, instead of one blocking the other, which is a safety feature. Calls are short, so sit on a frequency and wait. Channels are spaced 8.33 kHz apart these days, which is why the tuning step here looks like an odd number. Charts name them on a 5 kHz grid, so 118.010 really means 118.0083: type the name as printed and the app tunes the right frequency. On 131.525, 131.725 and 131.825 aircraft also send short text messages (ACARS), which sound like a rasping chirp; the app reads them into Messages."},
        {"Air navigation", "Aviation", 108e6, 117.975e6, Mode::AM, 50e3, 25e3, 50e3, false,
         "VOR and ILS beacons. Steady carriers near airports with a Morse identifier.",
         "These are navigation beacons, not voices. A VOR sends a steady carrier with a Morse identifier of two or three letters repeating every few seconds, which tells a pilot which beacon they have found. Tune one in AM and listen for the letters; the app will read them out for you."},
        {"Military air", "Aviation", 230e6, 380e6, Mode::AM, 25e3, 12e3, 25e3, false,
         "Military aircraft voice in AM and digital links. 243.0 is the emergency channel.",
         "Military aviation sits above the civil band and also uses AM, with digital links scattered between. Much of it is quiet most of the time. 243.0 MHz is the military emergency frequency, exactly double the civil 121.5."},

        {"Marine VHF", "Sea", 156e6, 161.95e6, Mode::NFM, 25e3, 16e3, 12.5e3, false,
         "Ships and harbours. Channel 16 (156.800) is for calling and distress.",
         "Harbours, ferries and ships, in FM on fixed channels 25 kHz apart. Channel 16 at 156.800 is the calling and distress channel that every vessel monitors. Channel 70 at 156.525 is not voice but digital calling, a short data burst that carries the ship's identity.", -4.6e6, 160.6e6, 161.95e6},
        {"AIS ships", "Sea", 161.95e6, 162.05e6, Mode::NFM, 25e3, 16e3, 25e3, false,
         "Ships send their position as short data bursts on 161.975 and 162.025.",
         "Every vessel of any size broadcasts its position, speed and identity every few seconds on two channels. It is a 9600 baud data burst, and this app reads it: tune either one and the app hears both, shows the ships around you on a sea chart, and puts them on the map with their names and tracks. Range from a small antenna is usually a few tens of kilometres."},

        {"2 m amateur", "Amateur", 144e6, 146e6, Mode::NFM, 12.5e3, 12e3, 0, false,
         "Radio amateurs. SSB and Morse at the bottom, APRS on 144.800, FM repeaters from 145.6.",
         "Licensed amateurs, and the most varied band you can listen to. The bottom is weak-signal work in single sideband and Morse, 144.800 carries APRS position data that this app decodes, and from 145.6 upwards sit FM repeaters that relay handheld radios across a whole region. 145.800 is the space station, which now and then sends pictures (SSTV) that the app draws in Messages. Amateurs swap pictures on 144.500 too.", -600e3, 145.5875e6, 145.8125e6},
        {"70 cm amateur", "Amateur", 430e6, 440e6, Mode::NFM, 12.5e3, 12e3, 0, false,
         "Radio amateurs: FM and digital repeaters, satellites at 435 to 438.",
         "Amateurs again, with more repeaters and digital modes than 2 m, and a quieter noise floor. Between 435 and 438 MHz are amateur satellites: small spacecraft that repeat signals while they pass overhead for a few minutes at a time.", -7.6e6, 438.0e6, 440.0e6},
        {"6 m amateur", "Amateur", 50e6, 52e6, Mode::USB, 1e3, 3e3, 0, false,
         "Radio amateurs. Quiet until the summer, then suddenly stations from all over Europe.",
         "Known as the magic band. Most of the year it is empty, then a patch of ionised air high in the atmosphere reflects signals and stations from a thousand kilometres away appear for an hour. Use upper sideband and tune slowly; signals here are narrow."},

        {"Weather satellites", "Space", 137e6, 138e6, Mode::NFM, 5e3, 40e3, 0, false,
         "Meteor-M satellites near 137.1 and 137.9 while passing overhead, 10 minutes at a time.",
         "Polar orbiting satellites pass overhead a few times a day and send pictures of the clouds below while they do. The signal rises out of the noise, lasts about ten minutes, and fades again. A plain antenna will hear it, though turning the picture into an image takes more than this app does."},
        {"Radiosondes", "Space", 400.15e6, 406e6, Mode::NFM, 10e3, 8e3, 10e3, false,
         "Weather balloons, launched about noon and midnight UTC. A steady buzzing data signal.",
         "Twice a day, around noon and midnight UTC, weather services launch balloons that climb to 30 km sending temperature, pressure and position once a second. This app reads the common kinds (Vaisala RS41, Graw DFM, Meteomodem M10 and M20): tune between 400 and 406 MHz and it shows the height, the place and a guess where the balloon will land. Spent balloons are often hunted and recovered by hobbyists."},

        {"433 MHz gadgets", "Data", 433.05e6, 434.79e6, Mode::NFM, 25e3, 25e3, 0, false,
         "Car keys, door bells, weather stations, tyre sensors. Very short bursts.",
         "A licence-free band shared by everything cheap and wireless: car keys, doorbells, weather stations, tyre pressure sensors, garage doors. Transmissions last a fraction of a second, so leave the app sitting on 433.92 and wait. This app reads most weather stations, thermometers and rain gauges, and many tyre sensors; car keys use a rolling code that changes every press and stays closed."},
        {"868 MHz gadgets", "Data", 863e6, 870e6, Mode::NFM, 25e3, 50e3, 0, false,
         "LoRa, smart meters, alarms and home automation. Short bursts, 868.0 to 868.6 is busiest.",
         "The other licence-free band, used where more data is needed: LoRa, smart meters, alarms and home automation. Bursts are longer than at 433 MHz but still brief. Each device is limited in how often it may transmit, which is why you often wait minutes between bursts. Many home weather stations, soil and air sensors send around 868.3 MHz, and the app reads those too. Water, heat and gas meters on 868.95 say who they are in the clear, and the app shows that in Messages; most encrypt the reading itself, which stays private."},
        {"169 MHz meters", "Data", 169.4e6, 169.8125e6, Mode::NFM, 12.5e3, 12.5e3, 12.5e3, false,
         "Smart meters and trackers.",
         "A narrow band set aside across Europe for meter reading: water, gas and heat meters sending a few bytes at a time, plus some tracking devices. Quiet, but a good place to see how little radio a useful message needs."},

        {"PMR446 walkie-talkies", "Two-way radio", 446e6, 446.2e6, Mode::NFM, 12.5e3, 10e3, 6.25e3, false,
         "Licence-free handheld radios, 16 channels. Families, shops, building sites.",
         "Licence-free handheld radios, 16 channels, no permission needed to use them. Some are digital, in dPMR or DMR, and the app plays those too. Families on holiday, shops, building sites, marshals at events. Because power is limited to half a watt, anything you hear is usually within a few kilometres of you."},
        {"VHF land mobile", "Two-way radio", 146e6, 156e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Business and public service radios, many now digital (DMR, NXDN, dPMR).",
         "Business and public service radio: taxis, utilities, factories, bus companies. Much of it has moved from plain FM to DMR, which sounds like a harsh buzz. DMR broadcasts its colour code, talkgroup and caller in the clear, and this app shows them even though the speech itself is in a patented codec.", -4.6e6},
        {"VHF high land mobile", "Two-way radio", 162.05e6, 174e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Business, transport and public service radios.",
         "The same world as the band below: transport, utilities and public services on 12.5 kHz channels. Repeaters here often have an input 4.6 MHz away, so if you hear only one side of a conversation, the other is on that offset.", -4.6e6},
        {"VHF low land mobile", "Two-way radio", 68e6, 87.5e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Older two-way radios. Often quiet.",
         "The oldest part of the two-way radio world, left over from an era of bigger radios and longer aerials. Signals travel further here and are more affected by the ionosphere, so you can occasionally hear something from far away. Mostly quiet now."},
        {"UHF business", "Two-way radio", 440e6, 470e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Business radios, repeaters, DMR, NXDN and pagers (466).",
         "Business radios, repeaters and digital networks (DMR, NXDN, dPMR), with pagers around 466 MHz. Pagers are worth a listen: hospitals and fire services still use them, the messages are sent in plain text at 1200 baud, and this app decodes them.", -10e6, 460e6, 470e6},
        {"Emergency TETRA", "Two-way radio", 380e6, 400e6, Mode::NFM, 25e3, 21e3, 25e3, false,
         "Police, fire and ambulance networks. Encrypted digital; base stations at 390 to 395 send all the time.",
         "Police, fire and ambulance use TETRA, a digital trunked system whose base stations transmit continuously, which is why you see steady carriers here even at night. Calls are encrypted with AES: the key never travels over the air, so nobody can listen in, this app included. What is in the clear is the structure itself: which network it is, what its four slots do and where its neighbours are. That is what the app shows you.", -10e6, 390e6, 400e6},
        {"Civil TETRA and DMR", "Two-way radio", 410e6, 430e6, Mode::NFM, 12.5e3, 20e3, 12.5e3, false,
         "Transport, energy and city networks.",
         "The same technology as the emergency band, in civilian hands: transport operators, energy companies, airports and city services. Encryption here is optional, so on some networks calls, groups and messages are sent openly. The app reads those, plays the speech of open calls, and marks the encrypted ones with a lock.", -10e6, 420e6, 430e6},

        {"5G 700 towers", "Mobile networks", 758e6, 788e6, Mode::WFM, 5e6, 9e6, 0, true, "Phone towers, 5G and LTE band 28.",
         "Mobile networks use the lowest frequencies they can get because low frequencies travel furthest and go through walls. This block is new, freed up when television gave up these channels. The signal is a wide, flat slab, far wider than this receiver's window."},
        {"LTE 800 towers", "Mobile networks", 791e6, 821e6, Mode::WFM, 5e6, 9e6, 0, true, "Phone towers, LTE band 20. Strong nearly everywhere.",
         "The strongest thing you will find almost anywhere, because these towers are everywhere and 800 MHz carries well. Each carrier is 10 MHz wide, so you see only a piece. Everything on it is encrypted between the phone and the network."},
        {"GSM and LTE 900 towers", "Mobile networks", 925e6, 948e6, Mode::WFM, 200e3, 180e3, 200e3, true,
         "Phone towers. GSM carriers are 200 kHz wide, LTE and 3G fill whole blocks.",
         "Old 2G carriers are exactly 200 kHz wide, which makes them easy to spot as a row of evenly spaced bumps. Newer 3G and LTE signals fill whole blocks and look like a flat plateau. Content is encrypted; what you can see is which operators are near you and how strong they are."},
        {"Railway GSM-R", "Mobile networks", 918e6, 925e6, Mode::WFM, 200e3, 180e3, 200e3, false, "Train radio from towers along railway lines.",
         "A dedicated mobile network for trains, with towers strung along the railway lines. If you live near a line you will see it; if you do not, you will not. Encrypted like any phone network."},
        {"Phones 800 and 900", "Mobile networks", 832e6, 862e6, Mode::WFM, 5e6, 9e6, 0, true, "Phones talking to towers. Yours shows up when it sends.",
         "This is the direction phones transmit in, rather than towers. Hold your own phone near the antenna and watch: when it checks in with the network a short, narrow burst appears. It is the easiest way to see that your pocket contains a radio transmitter."},
    };
    return b;
}

// Repeaters and duplex channels come in pairs. Given one side, this gives the other, whether
// the frequency is the side you normally hear or the side the radios transmit on.
double paired_freq(double hz) {
    const Band& b = band_at(hz);
    if (b.duplex == 0) return 0;
    double pair;
    if (b.down_hi > 0) {
        // The band says which side is normally heard, so the direction is certain.
        if (hz >= b.down_lo && hz <= b.down_hi) pair = hz + b.duplex;
        else if (hz - b.duplex >= b.down_lo && hz - b.duplex <= b.down_hi) pair = hz - b.duplex;
        else return 0;
    } else {
        // Without that, the upper half of the band is taken to be the side you hear.
        pair = hz > (b.lo + b.hi) / 2 ? hz + b.duplex : hz - b.duplex;
    }
    return pair >= Source::kMin && pair <= Source::kMax ? pair : 0;
}

namespace {
bool in_airband(double hz) { return hz >= 117.975e6 && hz <= 137e6; }
}  // namespace

double airband_from_name(double hz) {
    if (!in_airband(hz)) return hz;
    const long khz = std::lround(hz / 1e3);
    if (std::fabs(hz - static_cast<double>(khz) * 1e3) > 1) return hz;  // typed more exactly than a name
    switch (khz % 25) {
    case 5: return static_cast<double>(khz - 5) * 1e3;
    case 10: return static_cast<double>(khz - 10) * 1e3 + 25e3 / 3;
    case 15: return static_cast<double>(khz - 15) * 1e3 + 50e3 / 3;
    default: return hz;
    }
}

std::string airband_name(double hz) {
    if (!in_airband(hz)) return "";
    const double base = std::floor((hz + 200) / 25e3) * 25e3, off = hz - base;
    int name = 0;
    if (std::fabs(off - 25e3 / 3) < 200) name = 10;
    else if (std::fabs(off - 50e3 / 3) < 200) name = 15;
    else return "";
    char b[16];
    std::snprintf(b, sizeof b, "%.3f", (base + name * 1e3) / 1e6);
    return b;
}

const std::vector<KnownFreq>& known_freqs() {
    static const std::vector<KnownFreq> k = [] {
        std::vector<KnownFreq> v = {
            {121.5e6, "Air emergency", Mode::AM},       {123.1e6, "Air search and rescue", Mode::AM},
            {131.525e6, "Aircraft text (ACARS)", Mode::AM}, {131.725e6, "Aircraft text (ACARS)", Mode::AM},
            {131.825e6, "Aircraft text (ACARS)", Mode::AM}, {136.975e6, "Aircraft data (VDL2)", Mode::AM},
            {243.0e6, "Military emergency", Mode::AM},  {137.1e6, "Meteor-M satellite", Mode::NFM},
            {137.9e6, "Meteor-M satellite", Mode::NFM}, {144.3e6, "2 m SSB calling", Mode::USB},
            {144.8e6, "APRS position data", Mode::NFM}, {145.5e6, "2 m FM calling", Mode::NFM},
            {145.8e6, "Space station (ISS)", Mode::NFM}, {156.525e6, "Marine ch 70 DSC", Mode::NFM},
            {156.8e6, "Marine ch 16 distress", Mode::NFM}, {156.3e6, "Marine ch 06", Mode::NFM},
            {161.975e6, "AIS 1 ship data", Mode::NFM}, {162.025e6, "AIS 2 ship data", Mode::NFM},
            {432.2e6, "70 cm SSB calling", Mode::USB}, {433.5e6, "70 cm FM calling", Mode::NFM},
            {433.92e6, "433 MHz remotes", Mode::NFM},  {868.1e6, "LoRaWAN 1", Mode::NFM},
            {868.3e6, "868.3 sensors", Mode::NFM},         {868.5e6, "LoRaWAN 3", Mode::NFM},
            {868.95e6, "Smart meters (wM-Bus)", Mode::NFM}, {869.525e6, "LoRaWAN downlink", Mode::NFM},
        };
        static const char* pmr[] = {"PMR ch 1", "PMR ch 2",  "PMR ch 3",  "PMR ch 4",  "PMR ch 5",  "PMR ch 6",  "PMR ch 7",  "PMR ch 8",
                                    "PMR ch 9", "PMR ch 10", "PMR ch 11", "PMR ch 12", "PMR ch 13", "PMR ch 14", "PMR ch 15", "PMR ch 16"};
        for (int i = 0; i < 16; ++i) v.push_back({446.00625e6 + i * 12.5e3, pmr[i], Mode::NFM});
        static const struct { const char* name; double f; } dab[] = {
            {"DAB 5A", 174.928e6}, {"DAB 5B", 176.640e6}, {"DAB 5C", 178.352e6}, {"DAB 5D", 180.064e6}, {"DAB 6A", 181.936e6},
            {"DAB 6B", 183.648e6}, {"DAB 6C", 185.360e6}, {"DAB 6D", 187.072e6}, {"DAB 7A", 188.928e6}, {"DAB 7B", 190.640e6},
            {"DAB 7C", 192.352e6}, {"DAB 7D", 194.064e6}, {"DAB 8A", 195.936e6}, {"DAB 8B", 197.648e6}, {"DAB 8C", 199.360e6},
            {"DAB 8D", 201.072e6}, {"DAB 9A", 202.928e6}, {"DAB 9B", 204.640e6}, {"DAB 9C", 206.352e6}, {"DAB 9D", 208.064e6},
            {"DAB 10A", 209.936e6}, {"DAB 10B", 211.648e6}, {"DAB 10C", 213.360e6}, {"DAB 10D", 215.072e6}, {"DAB 11A", 216.928e6},
            {"DAB 11B", 218.640e6}, {"DAB 11C", 220.352e6}, {"DAB 11D", 222.064e6}, {"DAB 12A", 223.936e6}, {"DAB 12B", 225.648e6},
            {"DAB 12C", 227.360e6}, {"DAB 12D", 229.072e6}};
        for (const auto& d : dab) v.push_back({d.f, d.name, Mode::WFM});
        return v;
    }();
    return k;
}

const Band& band_at(double f) {
    static const Band other = {"Other services", "Other", 47e6, 950e6, Mode::NFM, 12.5e3, 15e3, 0, false,
                               "No common public use listed here."};
    // Overlapping entries: the narrowest one says the most.
    const Band* best = nullptr;
    for (const Band& b : bands())
        if (f >= b.lo && f < b.hi && (!best || b.hi - b.lo < best->hi - best->lo)) best = &b;
    return best ? *best : other;
}

const KnownFreq* known_near(double f, double tol) {
    const KnownFreq* best = nullptr;
    for (const KnownFreq& k : known_freqs())
        if (std::fabs(k.freq - f) <= tol && (!best || std::fabs(k.freq - f) < std::fabs(best->freq - f))) best = &k;
    return best;
}
