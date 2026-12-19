#include "bandplan.h"

#include <cmath>

// Frequencies follow the European common allocations (CEPT/ERC Report 25). Countries differ in details.
const std::vector<Band>& bands() {
    static const std::vector<Band> b = {
        {"FM radio", "Broadcast", 87.5e6, 108e6, Mode::WFM, 100e3, 180e3, 100e3, false,
         "Music and news stations. The easiest place to start. Station names come from RDS."},
        {"DAB+ radio", "Broadcast", 174.0e6, 230e6, Mode::WFM, 1.712e6, 1.536e6, 0, false,
         "Digital radio. Each block is 1.5 MHz wide and carries many stations. Seen, not heard."},
        {"Digital TV", "Broadcast", 470e6, 694e6, Mode::WFM, 8e6, 7.6e6, 0, true,
         "DVB-T2 channels, 8 MHz wide each. They look like a raised flat floor."},

        {"Airband voice", "Aviation", 117.975e6, 137e6, Mode::AM, 25e3 / 3, 8e3, 25e3 / 3, false,
         "Pilots and air traffic control, in AM. Short calls; keep scanning. 121.5 is the emergency channel."},
        {"Air navigation", "Aviation", 108e6, 117.975e6, Mode::AM, 50e3, 25e3, 50e3, false,
         "VOR and ILS beacons. Steady carriers near airports with a Morse identifier."},
        {"Military air", "Aviation", 230e6, 380e6, Mode::AM, 25e3, 12e3, 25e3, false,
         "Military aircraft voice in AM and digital links. 243.0 is the emergency channel."},

        {"Marine VHF", "Sea", 156e6, 161.95e6, Mode::NFM, 25e3, 16e3, 12.5e3, false,
         "Ships and harbours. Channel 16 (156.800) is for calling and distress."},
        {"AIS ships", "Sea", 161.95e6, 162.05e6, Mode::NFM, 25e3, 16e3, 25e3, false,
         "Ships send their position as short data bursts on 161.975 and 162.025."},

        {"2 m amateur", "Amateur", 144e6, 146e6, Mode::NFM, 12.5e3, 12e3, 0, false,
         "Radio amateurs. SSB and Morse at the bottom, APRS on 144.800, FM repeaters from 145.6."},
        {"70 cm amateur", "Amateur", 430e6, 440e6, Mode::NFM, 12.5e3, 12e3, 0, false,
         "Radio amateurs: FM and digital repeaters, satellites at 435 to 438."},
        {"6 m amateur", "Amateur", 50e6, 52e6, Mode::USB, 1e3, 3e3, 0, false,
         "Radio amateurs. Quiet until the summer, then suddenly stations from all over Europe."},

        {"Weather satellites", "Space", 137e6, 138e6, Mode::NFM, 5e3, 40e3, 0, false,
         "Meteor-M satellites near 137.1 and 137.9 while passing overhead, 10 minutes at a time."},
        {"Radiosondes", "Space", 400.15e6, 406e6, Mode::NFM, 10e3, 8e3, 10e3, false,
         "Weather balloons, launched about noon and midnight UTC. A steady buzzing data signal."},

        {"433 MHz gadgets", "Data", 433.05e6, 434.79e6, Mode::NFM, 25e3, 25e3, 0, false,
         "Car keys, door bells, weather stations, tyre sensors. Very short bursts."},
        {"868 MHz gadgets", "Data", 863e6, 870e6, Mode::NFM, 25e3, 50e3, 0, false,
         "LoRa, smart meters, alarms and home automation. Short bursts, 868.0 to 868.6 is busiest."},
        {"169 MHz meters", "Data", 169.4e6, 169.8125e6, Mode::NFM, 12.5e3, 12.5e3, 12.5e3, false,
         "Smart meters and trackers."},

        {"PMR446 walkie-talkies", "Two-way radio", 446e6, 446.2e6, Mode::NFM, 12.5e3, 10e3, 6.25e3, false,
         "Licence-free handheld radios, 16 channels. Families, shops, building sites."},
        {"VHF land mobile", "Two-way radio", 146e6, 156e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Business and public service radios, many now digital (DMR)."},
        {"VHF high land mobile", "Two-way radio", 162.05e6, 174e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Business, transport and public service radios."},
        {"VHF low land mobile", "Two-way radio", 68e6, 87.5e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Older two-way radios. Often quiet."},
        {"UHF business", "Two-way radio", 440e6, 470e6, Mode::NFM, 12.5e3, 12e3, 12.5e3, false,
         "Business radios, repeaters, DMR and pagers (466)."},
        {"Emergency TETRA", "Two-way radio", 380e6, 400e6, Mode::NFM, 25e3, 21e3, 25e3, false,
         "Police, fire and ambulance networks. Encrypted digital; base stations at 390 to 395 send all the time."},
        {"Civil TETRA and DMR", "Two-way radio", 410e6, 430e6, Mode::NFM, 12.5e3, 20e3, 12.5e3, false,
         "Transport, energy and city networks."},

        {"5G 700 towers", "Mobile networks", 758e6, 788e6, Mode::WFM, 5e6, 9e6, 0, true, "Phone towers, 5G and LTE band 28."},
        {"LTE 800 towers", "Mobile networks", 791e6, 821e6, Mode::WFM, 5e6, 9e6, 0, true, "Phone towers, LTE band 20. Strong nearly everywhere."},
        {"GSM and LTE 900 towers", "Mobile networks", 925e6, 948e6, Mode::WFM, 200e3, 180e3, 200e3, true,
         "Phone towers. GSM carriers are 200 kHz wide, LTE and 3G fill whole blocks."},
        {"Railway GSM-R", "Mobile networks", 918e6, 925e6, Mode::WFM, 200e3, 180e3, 200e3, false, "Train radio from towers along railway lines."},
        {"Phones 800 and 900", "Mobile networks", 832e6, 862e6, Mode::WFM, 5e6, 9e6, 0, true, "Phones talking to towers. Yours shows up when it sends."},
    };
    return b;
}

const std::vector<KnownFreq>& known_freqs() {
    static const std::vector<KnownFreq> k = [] {
        std::vector<KnownFreq> v = {
            {121.5e6, "Air emergency", Mode::AM},       {123.1e6, "Air search and rescue", Mode::AM},
            {243.0e6, "Military emergency", Mode::AM},  {137.1e6, "Meteor-M satellite", Mode::NFM},
            {137.9e6, "Meteor-M satellite", Mode::NFM}, {144.3e6, "2 m SSB calling", Mode::USB},
            {144.8e6, "APRS position data", Mode::NFM}, {145.5e6, "2 m FM calling", Mode::NFM},
            {145.8e6, "Space station (ISS)", Mode::NFM}, {156.525e6, "Marine ch 70 DSC", Mode::NFM},
            {156.8e6, "Marine ch 16 distress", Mode::NFM}, {156.3e6, "Marine ch 06", Mode::NFM},
            {161.975e6, "AIS 1 ship data", Mode::NFM}, {162.025e6, "AIS 2 ship data", Mode::NFM},
            {432.2e6, "70 cm SSB calling", Mode::USB}, {433.5e6, "70 cm FM calling", Mode::NFM},
            {433.92e6, "433 MHz remotes", Mode::NFM},  {868.1e6, "LoRaWAN 1", Mode::NFM},
            {868.3e6, "LoRaWAN 2", Mode::NFM},         {868.5e6, "LoRaWAN 3", Mode::NFM},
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
