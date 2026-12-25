// The listening screens: one face for each kind of signal, the header and footer they share, and
// the sheet of keys behind Tab.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "radio_ids.h"
#include "ui.h"
#include "ui_kit.h"

namespace {

void plane(Canvas& c, float x, float y, float size, float turn, Rgb col) {
    static const float shape[][2] = {{0, -9}, {1.6f, -3}, {9, 2}, {9, 4}, {1.6f, 2}, {1.2f, 6}, {3.4f, 8}, {3.4f, 9}, {0, 8}, {-3.4f, 9}, {-3.4f, 8}, {-1.2f, 6}, {-1.6f, 2}, {-9, 4}, {-9, 2}, {-1.6f, -3}};
    std::vector<Canvas::Point> p;
    const float co = std::cos(turn), si = std::sin(turn);
    for (const auto& q : shape) p.push_back({x + size * (q[0] * co - q[1] * si), y + size * (q[0] * si + q[1] * co)});
    c.fill(p, col);
}

int bars_of(float snr) { return snr > 32 ? 5 : snr > 24 ? 4 : snr > 16 ? 3 : snr > 10 ? 2 : snr > 4 ? 1 : 0; }

std::string talker_name(uint32_t id, bool look_up = true) {
    if (!id) return "Someone";
    if (!look_up) return std::to_string(id);  // the lists of names are for DMR
    const RadioId r = radio_ids::lookup(id);
    return r.found() ? r.call : std::to_string(id);
}

struct ModeLook {
    const char* name;
    Rgb col;
};

}  // namespace

// ---------------------------------------------------------------- what is being heard

bool Ui::on_air() const { return snap_.connected && snap_.tuned == set_.freq && snap_.snr > 7 && snap_.open; }

Face Ui::face() const {
    const bool talking = voice_at_ && millis() - voice_at_ < 8000;
    return face_for(set_.freq, set_.mode, dmr_at_ != 0, talking, tetra_at_ != 0, fdma_at_ != 0, pager_at_ != 0);
}

std::string Ui::name_of(uint32_t who) const { return fdma_at_ ? FdmaDecoder::address(snap_.fdma.nxdn, who) : talker_name(who, !tetra_at_); }

const Overs& Ui::overs() const {
    static const Overs none;
    const auto at = overs_.find(std::lround(set_.freq / 1000));
    return at == overs_.end() ? none : at->second;
}

// Called for each new picture from the receiver.
void Ui::listen_tick(long now) {
    if (listen_freq_ != set_.freq) {
        listen_freq_ = set_.freq;
        pair_at_ = 0, pair_asked_ = 0;
        const bool hop = follow_from_ > 0 && tetra_at_;  // to a call or back from it: the same network
        dmr_at_ = tetra_at_ = fdma_at_ = voice_at_ = pager_at_ = 0;
        if (hop) tetra_at_ = now;
        follow_from_ = 0;
        dmr_spoke_ = false;
        levels_.clear();
        level_top_ = 0.004f;
        flight_.clear();
        // What a balloon here sent earlier today, so its climb is not lost by tuning away.
        const long since = static_cast<long>(std::time(nullptr)) - 3 * 3600;
        const auto& all = messages_.all();
        std::string from;
        BalloonFix fix;
        for (size_t i = 0; i < all.size() && all[i].m.time > since; ++i) {
            const Message& m = all[i].m;
            if (m.kind == "Pager" && MessageLog::same(m.freq, set_.freq)) pager_at_ = now;
            if (m.kind != "Balloon" || !MessageLog::same(m.freq, set_.freq) || (!from.empty() && m.from != from) || !read_balloon(m.text, fix)) continue;
            from = m.from;
            flight_.insert(flight_.begin(), {m.time, fix});
        }
        lander_.clear();
        for (const auto& [when, b] : flight_)
            if (Place p; find_place(b.place, p)) fly(from, when, p, b);
        if (raw_) raw_ = false, apply();
    }
    if (dual()) return pair_tick(now);
    if (snap_.tuned != set_.freq) return;  // still about the last frequency
    const bool air = on_air();
    if (snap_.live.here || snap_.dmr_known) dmr_at_ = now;
    else if (dmr_at_ && air && now - dmr_at_ > 3000 && snap_.tag == Tag::Voice) dmr_at_ = 0;  // somebody talks in FM here now
    // Noise can pass for DMR for a moment. Without anybody talking it doesn't keep the screen for long.
    for (const auto& l : snap_.live.lane) dmr_spoke_ |= snap_.live.here && l.talking;
    if (dmr_at_ && !dmr_spoke_ && now - dmr_at_ > 30000) dmr_at_ = 0;
    if (snap_.tetra.here || snap_.tetra_known) {
        // Until the decoder had it, the signal passed for somebody talking.
        if (const auto o = overs_.find(std::lround(set_.freq / 1000)); !tetra_at_ && o != overs_.end()) o->second.forget(now - 6000);
        tetra_at_ = now, dmr_at_ = fdma_at_ = 0;
    }
    else if (tetra_at_ && now - tetra_at_ > 5000 && (snap_.live.here || !air || snap_.tag == Tag::Voice)) tetra_at_ = 0;  // gone, or something else is here now
    if (snap_.fdma.here || snap_.fdma_known) {
        if (const auto o = overs_.find(std::lround(set_.freq / 1000)); !fdma_at_ && o != overs_.end()) o->second.forget(now - 6000);
        fdma_at_ = now, dmr_at_ = tetra_at_ = 0;
    }
    else if (fdma_at_ && now - fdma_at_ > 5000 && (snap_.live.here || !air || snap_.tag == Tag::Voice)) fdma_at_ = 0;
    if (air && snap_.tag == Tag::Voice && !snap_.live.here && !snap_.tetra.here && !snap_.fdma.here) voice_at_ = now;

    vu_left_ += (snap_.loud_left - vu_left_) * (snap_.loud_left > vu_left_ ? 0.6f : 0.15f);
    vu_right_ += (snap_.loud_right - vu_right_) * (snap_.loud_right > vu_right_ ? 0.6f : 0.15f);
    level_top_ = std::max({snap_.loud, level_top_ * 0.995f, 0.004f});
    levels_.push_front(levels_.empty() ? snap_.loud : levels_.front() * 0.25f + snap_.loud * 0.75f);
    if (levels_.size() > 80) levels_.pop_back();

    if (set_.mode == Mode::WFM) return;
    if (overs_.size() > 12 && !overs_.count(std::lround(set_.freq / 1000))) overs_.erase(overs_.begin());
    Overs& o = overs_[std::lround(set_.freq / 1000)];
    if (tetra_at_) {
        for (int i = 0; i < 4; ++i) {
            const TetraDecoder::Lane& l = snap_.tetra.lane[i];
            o.feed(now, i, l.use == TetraDecoder::Use::Voice, l.from, snap_.snr, l.encrypted == 1 || l.end_to_end);
        }
    } else if (fdma_at_) {
        const FdmaDecoder::Live& l = snap_.fdma;
        o.feed(now, 0, l.here && l.talking, l.from, snap_.snr, l.encrypted);
    } else if (dmr_at_) {
        for (int i = 0; i < 2; ++i) {
            const DmrDecoder::Lane& l = snap_.live.lane[i];
            o.feed(now, i, l.talking, l.from, snap_.snr, l.encrypted);
        }
    } else {
        const bool data = snap_.tag == Tag::Data || snap_.tag == Tag::Tetra || snap_.tag == Tag::Carrier;
        o.feed(now, 0, air && !data, 0, snap_.snr);
    }
}

// ---------------------------------------------------------------- shared pieces

int Ui::marks_width() const {
    const int log = set_.logging() ? pill_width(log_.writing() >= 0 ? "LOG " + clock_of(log_.writing()) : "LOG") : 0, share = fr_.share ? pill_width("SHARED") : 0;
    return log + share + (log && share ? 5 : 0);
}

int Ui::title(Canvas& c, const std::string& left, const std::string& right) {
    const int x = c.text(font_title, 8, 2, left, kText);
    int edge = Canvas::W - 8;
    if (const int marks = marks_width()) edge -= marks + 6;
    const std::string s = Canvas::fit(font_small, right, edge - x - 10);
    c.text_right(font_small, edge, 5, s, kDim);
    return edge - Canvas::width(font_small, s);
}

void Ui::hints(Canvas& c, const std::string& s, bool keys) {
    c.rect(0, kHintY - 1, Canvas::W, Canvas::H - kHintY + 1, kInk);
    struct Item {
        std::string key, what;
        int w;
    };
    std::vector<Item> items;
    int total = 0;
    for (size_t at = 0; at < s.size();) {
        const size_t end = std::min(s.find('|', at), s.size()), sp = std::min(s.find(' ', at), end);
        Item it{s.substr(at, sp - at), sp < end ? s.substr(sp + 1, end - sp - 1) : "", 0};
        std::replace(it.key.begin(), it.key.end(), '~', ' ');
        it.w = Canvas::width(font_small, it.key) + 3 + Canvas::width(font_small, it.what);
        total += it.w;
        items.push_back(std::move(it));
        at = end + 1;
    }
    // Each pair needs a clear space of its own. If the line is too long for that, hints are
    // dropped from the end; where Tab is not offered the last one stays, as it is the way back.
    constexpr int kGap = 8;
    const int tab = keys ? Canvas::width(font_small, "Tab Keys") + kGap : 0, room = Canvas::W - 14 - tab;
    while (items.size() > (keys ? 1u : 2u) && total + kGap * static_cast<int>(items.size() - 1) > room) {
        const auto out = keys ? items.end() - 1 : items.end() - 2;
        total -= out->w;
        items.erase(out);
    }
    const int gap = items.size() > 1 ? std::clamp((room - total) / static_cast<int>(items.size() - 1), kGap, 13) : 0;
    int x = 7;
    for (const Item& it : items) {
        x = c.text(font_small, x, kHintY - 1, it.key, kAmber) + 3;
        x = c.text(font_small, x, kHintY - 1, it.what, kDim) + gap;
    }
    if (keys) c.text(font_small, c.text(font_small, Canvas::W - 7 - Canvas::width(font_small, "Tab Keys"), kHintY - 1, "Tab ", kAmber), kHintY - 1, "Keys", kDim);
}

// The sign that the log is on. Outlined while it waits, grey when it is on for another frequency
// only, and filled, with a line across the top of the screen, while it writes to the card.
int Ui::log_mark(Canvas& c, int right) {
    if (!set_.logging()) return share_mark(c, right);
    const float t = log_.writing();
    const std::string s = t >= 0 ? "LOG " + clock_of(t) : "LOG";
    const int x = right - pill_width(s);
    if (t >= 0) {
        c.rect(0, 0, Canvas::W, 2, kRose);
        const float beat = 0.5f + 0.5f * std::sin(static_cast<float>(millis() % 1200) / 1200 * 6.2832f);
        pill(c, x, 5, s, kRose, kInk, 150 + static_cast<int>(105 * beat));
    } else {
        const Rgb ink = set_.logs(set_.freq) || (dual() && set_.logs(set_.watch)) ? kRose : kDim;
        c.round_rect(x, 5, pill_width(s), 13, 7, ink);
        c.round_rect(x + 1, 6, pill_width(s) - 2, 11, 6, kInk);
        c.text(font_pill, x + 6, 6, s, ink);
    }
    return fr_.share ? share_mark(c, x - 5) : x;
}

// The sign that friends can see what is playing, outlined while there is nothing for them to see.
int Ui::share_mark(Canvas& c, int right) {
    if (!fr_.share) return right;
    const int w = pill_width("SHARED"), x = right - w;
    if (fr_.shown) return pill(c, x, 5, "SHARED", kMint, kInk), x;
    c.round_rect(x, 5, w, 13, 7, kDim);
    c.round_rect(x + 1, 6, w - 2, 11, 6, kInk);
    c.text(font_pill, x + 6, 6, "SHARED", kDim);
    return x;
}

// Mode, frequency, one line about it, whatever needs attention, and the signal strength.
void Ui::head(Canvas& c) {
    static const ModeLook looks[] = {{"FM", kAmber}, {"VOICE", kMint}, {"AIR", kSky}, {"AIR DATA", kSky}, {"DMR", kViolet}, {"BALLOON", kMint}, {"SENSORS", kAmber}, {"DATA", kMint}, {"TETRA", kCoral}, {"dPMR", kTeal}, {"SHIPS", kSky}, {"PAGERS", kRose}};
    const Face f = face();
    ModeLook look = looks[static_cast<int>(f)];
    if (f == Face::Fdma && snap_.fdma.nxdn) look.name = "NXDN";
    if ((f == Face::Dmr || f == Face::Tetra || f == Face::Fdma) && raw_) look = {"RAW", kRose};
    if (f == Face::Voice && set_.mode == Mode::CW) look.name = "MORSE";
    int x = pill(c, 6, 5, look.name, look.col, kInk) + 8;
    x = c.text(font_dial, x, 3, mhz(set_.freq), kAmber) + 8;

    const int n = bars_of(snap_.snr);
    for (int i = 0; i < 5; ++i) c.round_rect(297 + i * 4, 15 - 2 * i, 3, 2 + 2 * i, 1, i < n ? snap_.clipping ? kRose : kMint : kLine);
    int right = log_mark(c, 291);
    if (right < 291) right -= 5;
    auto badge = [&](const std::string& s, Rgb fill, Rgb ink) {
        const int w = pill_width(s);
        if (right - w < x) return;
        pill(c, right - w, 5, s, fill, ink);
        right -= w + 5;
    };
    if (snap_.rec_seconds >= 0) badge("REC " + clock_of(snap_.rec_seconds), kRose, kInk);
    if (mute_) badge("MUTE", kRose, kInk);
    if (scanner_) badge(on_priority_ ? "PRIORITY" : "SCAN", kLine, on_air() ? kMint : kSky);
    if (follow_main_ > 0) badge("FOLLOWING", kMint, kInk);
    if (unread_) badge("J " + std::to_string(unread_), kLine, kMint);
    if (f == Face::Fm && snap_.stereo) badge("Stereo", kLine, kMint);
    if (snap_.deaf) badge("REPLUG SDR", kRose, kInk);
    else if (snap_.comb) badge("NOISY", kLine, kRose);

    std::string sub;
    switch (f) {
        case Face::Fm: sub = set_.waterfall ? station_label() : snap_.rds.pty > 0 ? rds_pty_name(snap_.rds.pty) : ""; break;
        case Face::Dmr: {
            const Overs::Over* a = overs().live(0);
            if (!a) a = overs().live(1);
            sub = set_.waterfall && a ? talker_name(a->who) + " is talking" : raw_ ? "DMR" : !snap_.live.here ? "DMR channel" : snap_.live.repeater ? "Repeater" : "Straight from a radio";
            break;
        }
        case Face::Tetra: sub = raw_ ? "TETRA" : !snap_.tetra.here ? follow_main_ > 0 ? "Talking channel" : "Looking for the station" : snap_.tetra.main <= 0 ? "Base station" : snap_.tetra.is_main ? "Main channel" : "Talking channel"; break;
        case Face::Fdma: sub = raw_ ? snap_.fdma.nxdn ? "NXDN" : "dPMR" : snap_.fdma.control ? "Trunked network" : "Digital voice"; break;
        case Face::Air: sub = set_.waterfall ? station_label() : mode_name(set_.mode); break;
        default: sub = set_.waterfall && !snap_.decoded.empty() ? snap_.decoded : station_label();
    }
    if (right - x > 24) c.text(font_small, x, 5, Canvas::fit(font_small, sub, right - x), kDim);
}

// The loudness of the voice, newest at the right, as rounded bars around a middle line.
void Ui::voice_bars(Canvas& c, int x, int middle, int w, int h, Rgb col, bool live) {
    const int n = w / 5;
    for (int i = 0; i < n; ++i) {
        const size_t at = static_cast<size_t>(n - 1 - i);
        const float v = live && at < levels_.size() ? std::pow(std::clamp(levels_[at] / level_top_, 0.f, 1.f), 0.7f) : 0;
        const float half = std::max(0.f, v * static_cast<float>(h) / 2 - 1.5f), bx = static_cast<float>(x + i * 5) + 1.5f, my = static_cast<float>(middle);
        c.line(bx, my - half, bx, my + half, 3, live ? col : kLine);
    }
}

// Who talked when, over the last ten minutes. Taller is stronger.
void Ui::over_strip(Canvas& c, int x, int y, int w, int h, Rgb strong, Rgb weak) {
    constexpr long kSpan = 10 * 60000;
    const long now = millis();
    float top = 20;
    for (const Overs::Over& o : overs().list()) top = std::max(top, o.level);
    c.rect(x, y + h - 1, w, 1, kLine);
    for (const Overs::Over& o : overs().list()) {
        if (now - o.to > kSpan) continue;
        const int a = x + w - static_cast<int>(std::min(now - o.from, kSpan) * w / kSpan), b = std::max(a + 3, x + w - static_cast<int>((now - o.to) * w / kSpan));
        const float share = std::clamp(o.level / top, 0.15f, 1.f);
        const int tall = std::max(3, static_cast<int>(share * static_cast<float>(h)));
        c.round_rect(std::min(a, x + w - 3), y + h - tall, std::min(b, x + w) - std::min(a, x + w - 3), tall, 2, share > 0.6f ? strong : weak, o.live ? 255 : 200);
    }
}

// ---------------------------------------------------------------- faces

void Ui::draw_face(Canvas& c) {
    head(c);
    switch (face()) {
        case Face::Fm: face_fm(c); break;
        case Face::Voice: face_voice(c); break;
        case Face::Air: face_air(c); break;
        case Face::AirData: face_reports(c, true); break;
        case Face::Dmr: raw_ ? face_raw(c) : face_dmr(c); break;
        case Face::Balloon: face_balloon(c); break;
        case Face::Sensors: face_sensors(c); break;
        case Face::Reports: face_reports(c, false); break;
        case Face::Tetra: raw_ ? face_symbols(c) : face_tetra(c); break;
        case Face::Fdma: raw_ ? face_raw(c) : face_fdma(c); break;
        case Face::Ships: face_ships(c); break;
        case Face::Pagers: face_pagers(c); break;
    }
}

void Ui::face_fm(Canvas& c) {
    const std::string ps = trim(snap_.rds.ps);
    const int bm = store_.find_bookmark(set_.freq, 30e3);
    const std::string name = !ps.empty() ? ps : bm >= 0 ? store_.bookmarks[static_cast<size_t>(bm)].name : on_air() ? "Radio station" : "No station here";
    const Font& f = big(name, 246, true);
    c.text(f, 8, 40 - Canvas::height(f) / 2, Canvas::fit(f, name, 246), on_air() ? kText : kDim);

    // Left and right, as they are heard.
    for (int ch = 0; ch < 2; ++ch) {
        const int y = 34 + ch * 11;
        c.text(font_tiny, 262, y - 3, ch ? "R" : "L", kDim);
        const float v = ch ? vu_right_ : vu_left_;
        const int n = v > 0 ? std::clamp(static_cast<int>(8 + 20 * std::log10(v / 0.45f) / 3), 0, 8) : 0;
        for (int i = 0; i < 8; ++i) c.round_rect(272 + i * 5, y, 4, 6, 1, i >= n || !on_air() ? kLine : i > 6 ? kRose : i > 5 ? kAmber : kMint);
    }

    const std::string text = trim(snap_.rds.text);
    if (!text.empty()) {
        const int need = Canvas::width(font_title, text);
        if (need <= 304) {
            c.text(font_title, 8, 64, text, kAmber);
        } else {  // too long for the screen: it goes round
            c.clip(8, 312);
            const int shift = static_cast<int>(millis() / 30 % (need + 50));
            c.text(font_title, 8 - shift, 64, text, kAmber);
            c.text(font_title, 8 - shift + need + 50, 64, text, kAmber);
            c.unclip();
        }
        c.text(font_small, 8, 85, "Text the station sends with its music", kDim);
    } else {
        c.text(font_body, 8, 66, !on_air() ? "Up and Down find the next station" : ps.empty() ? "Waiting for its name" : "No text from this station yet", kDim);
    }

    // The dial, with every station found so far.
    auto at = [](double hz) { return 8 + static_cast<int>((hz - 87.5e6) / 20.5e6 * 303); };
    for (int i = 0; i <= 82; ++i) {
        const double mhz_at = 87.5 + i * 0.25;
        const bool tall = std::fabs(std::fmod(mhz_at, 5)) < 0.01;
        c.rect(at(mhz_at * 1e6), tall ? 131 : 134, 1, tall ? 8 : 5, tall ? kDim : kLine);
    }
    auto stick = [&](double hz, float db) {
        if (hz < 87.4e6 || hz > 108.1e6 || std::fabs(hz - set_.freq) < 80e3) return;
        const int h = 7 + static_cast<int>(std::clamp(db, 0.f, 45.f) / 3);
        c.round_rect(at(hz) - 1, 130 - h, 3, h, 1, 0xA53A8F);
    };
    for (const LogEntry& e : store_.log) stick(e.freq, e.best);
    for (const SavedHit& h : store_.scan.hits) stick(h.freq, h.best);
    for (const Bookmark& b : store_.bookmarks)
        if (b.freq >= 87.4e6 && b.freq <= 108.1e6) c.disc(static_cast<float>(at(b.freq)) + 0.5f, 109, 1.7f, kMint);
    c.rect(at(set_.freq), 106, 2, 36, kAmber);
    c.text(font_tiny, 8, 141, "87.5", kDim);
    c.text_right(font_tiny, 312, 141, "108", kDim);
    hints(c, I_LEFT I_RIGHT " Tune|" I_UP I_DOWN " Next station|K Save|Y View", true);
}

void Ui::face_voice(Canvas& c) {
    const Overs::Over *now = overs().live(0), *last = overs().last();
    const bool live = on_air();
    std::string say = "Quiet";
    if (live) {
        switch (snap_.tag) {
            case Tag::Music: say = "Music"; break;
            case Tag::Data:
            case Tag::Dmr:
            case Tag::Tetra: say = "Data signal"; break;
            case Tag::Carrier:
            case Tag::Tone: say = "A steady tone"; break;
            case Tag::Voice: say = "Someone is talking"; break;
            default: say = "Signal on the air";
        }
    }
    c.text(font_head, 8, 22, say, kText);
    if (now && live) c.text_right(font_mono, 312, 28, clock_of(static_cast<float>(millis() - now->from) / 1000), kDim);
    else if (last) c.text_right(font_small, 312, 28, "last heard " + ago((millis() - last->to) / 1000), kDim);
    voice_bars(c, 8, 70, 304, 42, kMint, live);

    over_strip(c, 8, 98, 228, 26, kMint, kSky);
    c.text(font_tiny, 8, 125, "Last 10 minutes. Taller is stronger.", kDim);
    std::string tone = "none";
    if (snap_.ctcss > 0) tone = fmt("%.1f Hz", static_cast<double>(snap_.ctcss));
    else if (snap_.dcs >= 0) tone = fmt("D%03.0f", snap_.dcs);
    fact(c, 250, 95, set_.mode == Mode::NFM ? "Tone" : "Strength", set_.mode == Mode::NFM ? tone : fmt("%.0f dB", std::max(0.f, snap_.snr)));
    const int clips = static_cast<int>(std::count_if(clips_.begin(), clips_.end(), [&](const Clip& x) { return MessageLog::same(x.freq, set_.freq); }));
    fact(c, 250, 120, "Clips here", std::to_string(clips));

    const bool waits = snap_.decoded.rfind("waiting", 0) == 0;
    if (!snap_.decoded.empty() && !waits) c.text(font_small, 8, 138, Canvas::fit(font_small, snap_.decoded, 236), kAmber);
    else if (log_.writing() >= 0) c.text(font_small, 8, 138, "Log is on: saving this to the memory card", kRose);
    else if (set_.logs(set_.freq)) c.text(font_small, 8, 138, "Log is on: the next voice is saved", kRose);
    if (scanner_) hints(c, I_LEFT I_RIGHT " Stop and tune|L Saved|K Save", true);
    else hints(c, std::string("Tab~X ") + (set_.logs(set_.freq) ? "Stop log" : "Log") + "|R Record|Y View|" I_UP I_DOWN " Seek", true);
}

void Ui::face_air(Canvas& c) {
    const Overs::Over *now = overs().live(0), *last = overs().last();
    const bool live = on_air();
    plane(c, 25, 45, 1.7f, 0.785f, live ? kSky : kLine);
    const std::string name = station_label();
    const Font& f = Canvas::width(font_head, name) <= 262 ? font_head : font_title;
    c.text(f, 50, 34 - Canvas::height(f) / 2, Canvas::fit(f, name, 262), kText);
    std::string sub = "Quiet. Pilots and towers only talk when they must.";
    if (live) sub = now ? "Someone is talking, " + clock_of(static_cast<float>(millis() - now->from) / 1000) : "Signal on the air";
    else if (last) sub = "Quiet, last heard " + ago((millis() - last->to) / 1000);
    c.text(font_small, 50, 48, sub, live ? kSky : kDim);
    voice_bars(c, 8, 82, 304, 32, kSky, live);

    over_strip(c, 8, 104, 204, 24, kSky, kAmber);
    c.text(font_tiny, 8, 129, "Tall: strong, likely in the air", kSky);
    c.text(font_tiny, 148, 129, "Short: weak", kAmber);
    fact(c, 226, 103, "Aircraft messages", "131.725");
    c.text(font_tiny, 226, 127, "Tune to read them", kDim);
    hints(c, "J Messages|G Map|" I_UP I_DOWN " Seek|K Save|Y View", true);
}

// One time slot: who had it over the last three minutes, a colour for each talker.
void Ui::lane(Canvas& c, int y, int which, int tall) {
    constexpr long kSpan = 180000;
    constexpr int x = 46, w = 266;
    const long now = millis();
    const Overs::Over* live = overs().live(which);
    const int line = y + (tall - 11) / 2;
    c.text(font_tiny, 8, line, fdma_at_ ? "Calls" : "Slot " + std::to_string(which + 1), live ? kText : kDim);
    c.round_rect(x, y, w, tall, 4, kPanel);
    for (const Overs::Over& o : overs().list()) {
        if (o.lane != which || now - o.to > kSpan) continue;
        const int a = x + w - static_cast<int>(std::min(now - o.from, kSpan) * w / kSpan), b = o.live ? x + w : x + w - static_cast<int>((now - o.to) * w / kSpan);
        const int wide = std::max(3, b - a), left = std::min(a, x + w - wide);
        const Rgb col = o.coded ? o.live ? kRose : 0x5A3A55 : talker(overs().colour(o.who));
        if (o.live) c.round_rect(left, y, wide, tall, 4, col);
        else c.round_rect(left, y + 2, wide, tall - 4, 3, col, 200);
        const std::string name = o.who ? name_of(o.who) : "";
        if (!name.empty() && Canvas::width(font_pill, name) + 8 <= wide) c.text(font_pill, left + 4, line, name, kInk);
    }
}

// The latest data message on this channel, if it came in the last so many seconds.
const Message* Ui::digital_data(const char* kind, long within) const {
    const Message* best = nullptr;
    for (const MessageLog::Entry& e : messages_.all())
        if (e.m.kind == kind && MessageLog::same(e.m.freq, set_.freq) && std::time(nullptr) - e.m.time <= within && (!best || e.m.time > best->time)) best = &e.m;
    return best;
}

void Ui::face_dmr(Canvas& c) {
    const Overs& o = overs();
    const DmrDecoder::Live& l = snap_.live;
    // The slot being heard leads. One nobody can listen to only when there is nothing else.
    int at = l.heard;
    for (int i = 0; i < 2 && at < 0; ++i)
        if (o.live(i) && !o.live(i)->coded) at = i;
    for (int i = 0; i < 2 && at < 0; ++i)
        if (o.live(i)) at = i;
    const Overs::Over* now = at >= 0 ? o.live(at) : nullptr;
    const std::string log_hint = std::string("|Tab~X ") + (set_.logs(set_.freq) ? "Stop log" : "Log");
    const std::string code = l.colour >= 0 ? std::to_string(l.colour) : snap_.brief.here ? snap_.brief.colour : "";

    if (!now) {
        c.text(font_hero, 8, 21, l.here && l.data ? "Sending data" : "Quiet", kText);
        const Overs::Over* last = o.last();
        std::string line = "Nobody has talked here yet";
        if (last) {
            const RadioId r = radio_ids::lookup(last->who);
            line = "Last: " + (last->who ? talker_name(last->who) : std::string("someone")) + (r.name.empty() ? "" : ", " + r.name) + (last->coded ? ", encrypted" : "") + ", " + ago((millis() - last->to) / 1000);
        }
        c.text(font_body, 8, 54, Canvas::fit(font_body, line, 304), kDim);
        lane(c, 76, 0);
        lane(c, 94, 1);
        // One small thing to know, a different one every so often.
        static const char* tips[][2] = {{"Colour code ", "Like a door number for this radio system."},
                                        {"Two time slots", "Two talks share this frequency by taking turns."},
                                        {"Talkgroups", "A call opens only the radios set to its group."},
                                        {"Quiet, but strong", "The transmitter stays on between calls."}};
        c.round_rect(8, 117, 304, 33, 6, kPanel);
        if (const Message* m = digital_data("DMR data", 600)) {
            c.text(font_pill, 16, 120, Canvas::fit(font_pill, "Data from " + m->from, 210), kViolet);
            c.text_right(font_tiny, 304, 120, ago(std::time(nullptr) - m->time), kDim);
            c.text(font_small, 16, 133, Canvas::fit(font_small, m->text, 288), kText);
            return hints(c, "Y View|" I_UP I_DOWN " Seek|J Messages" + log_hint, true);
        }
        size_t tip = static_cast<size_t>(millis() / 12000 % 4);
        if ((tip == 0 && code.empty()) || (tip == 3 && !l.here)) tip = 1;
        c.text(font_body, 16, 118, tips[tip][0] + (tip == 0 ? code : ""), kViolet);
        c.text(font_small, 16, 133, tips[tip][1], kText);
        c.text(font_small, c.text(font_small, 304 - Canvas::width(font_small, "H More"), 126, "H ", kAmber), 126, "More", kDim);
        return hints(c, "Y View|" I_UP I_DOWN " Seek|J Messages" + log_hint, true);
    }

    const DmrDecoder::Lane& call = l.lane[at];
    const uint32_t who = now->who;
    const RadioId r = radio_ids::lookup(who);
    const std::string time = clock_of(static_cast<float>(millis() - now->from) / 1000);
    const std::string to = !call.to ? "" : (call.group ? "talkgroup " : "radio ") + std::to_string(call.to);
    if (now->coded) {
        padlock(c, 11, 26, kRose);
        c.text(font_head, 50, 22, "Encrypted call", kText);
        c.text(font_small, 50, 49, Canvas::fit(font_small, (who ? (r.found() ? r.call + " " + r.name : "Radio " + std::to_string(who)) : std::string("A radio")) + (to.empty() ? "" : " to " + to), 262), kDim);
        c.text_right(font_mono, 312, 28, time, kDim);
        lane(c, 78, 0);
        lane(c, 96, 1);
        c.paragraph(font_small, 8, 119, 304, 13, 2, "Only the group has the key, so there is no speech to play. Who calls whom is sent openly.", kDim);
        return hints(c, "Tab~Z Hear the buzz|H Learn|" I_UP I_DOWN " Seek" + log_hint, true);
    }

    const Rgb col = talker(o.colour(who));
    const std::string name = who ? r.found() ? r.call : std::to_string(who) : "Someone";
    const Font& f = big(name, 168, false);
    c.text(f, 8, 38 - Canvas::height(f) / 2, Canvas::fit(f, name, 168), col);
    std::string second = !who ? "Waiting for the call to say who" : !l.alias.empty() && at == l.heard && !r.found() ? l.alias : r.found() ? r.name + (r.city.empty() ? "" : ", " + r.city) : "Radio number";
    c.text(font_body, 8, 54, Canvas::fit(font_body, second, 170), kText);
    if (!to.empty()) c.text(font_small, 8, 71, (call.group ? "to " : "private call to ") + to, kDim);
    if (call.emergency) pill(c, 150, 71, "EMERGENCY", kRose, kInk);
    c.text_right(font_mono, 312, 73, time, kDim);
    voice_bars(c, 182, 47, 130, 42, col, at == l.heard);

    lane(c, 90, 0);
    lane(c, 108, 1);
    c.text(font_tiny, 46, 124, "3 min ago", kDim);
    c.text_right(font_tiny, 312, 124, "now", kDim);
    if (const Message* m = digital_data("DMR data", 15)) c.text_centre(font_tiny, 196, 124, Canvas::fit(font_tiny, "Data from " + m->from + ": " + m->text, 176), kViolet);
    int x = 8;
    if (!code.empty()) {
        x = c.text(font_tiny, x, 139, "Colour code ", kDim);
        x = c.text(font_small, x, 138, code, kText) + 10;
    }
    x = c.text(font_tiny, x, 139, "Speech ", kDim);
    c.text(font_small, x, 138, "Open", kMint);
    c.text_right(font_small, 312, 138, l.repeater ? "Repeater, both sides here" : "Straight from a radio", kSky);
    hints(c, "G Map|Y View|H Learn|" I_UP I_DOWN " Seek" + log_hint, true);
}

// A TETRA base station: whoever is talking, its four slots, and what it tells about itself.
void Ui::face_tetra(Canvas& c) {
    using Use = TetraDecoder::Use;
    const Overs& o = overs();
    const TetraDecoder::Live& l = snap_.tetra;
    const auto locked = [&](int i) { return l.lane[i].encrypted == 1 || l.lane[i].end_to_end; };
    const std::string log_hint = std::string("|Tab~X ") + (set_.logs(set_.freq) ? "Stop log" : "Log");
    // The slot being heard leads, then one that may turn out to be open, then an encrypted one.
    int at = l.heard, coded = 0;
    for (int i = 0; i < 4; ++i) coded += o.live(i) && locked(i);
    for (int i = 0; i < 4 && at < 0; ++i)
        if (o.live(i) && !locked(i)) at = i;
    for (int i = 0; i < 4 && at < 0; ++i)
        if (o.live(i)) at = i;
    const Overs::Over* now = at >= 0 ? o.live(at) : nullptr;
    if (!l.here) {
        c.text(font_hero, 8, 21, "One moment", kText);
        c.text(font_body, 8, 54, "Looking for the station's timing", kDim);
    } else if (!now) {
        c.text(font_hero, 8, 21, "Quiet", kText);
        const Overs::Over* last = o.last();
        std::string line = "Nobody has talked on this channel yet";
        if (last) line = std::string("Last: ") + (last->who ? "radio " + std::to_string(last->who) : last->coded ? "an encrypted call" : "someone") + (last->who && last->coded ? ", encrypted" : "") + ", " + ago((millis() - last->to) / 1000);
        c.text(font_body, 8, 54, Canvas::fit(font_body, line, 304), kDim);
    } else {
        const TetraDecoder::Lane& call = l.lane[at];
        const std::string time = clock_of(static_cast<float>(millis() - now->from) / 1000), to = call.to ? TetraDecoder::who(call.to, call.group) : "";
        if (locked(at)) {
            padlock(c, 11, 26, kRose);
            c.text(font_head, 50, 22, coded > 1 ? std::to_string(coded) + " encrypted calls" : "Encrypted call", kText);
            const std::string who = now->who ? "Radio " + std::to_string(now->who) + (to.empty() ? "" : " to " + to) : to.empty() ? l.is_main ? "The network hides who is calling, too" : "Who is calling is only said on the main channel" : "To " + to;
            c.text(font_small, 50, 49, Canvas::fit(font_small, who, 262), kDim);
            c.text_right(font_mono, 312, 28, time, kDim);
        } else {
            const Rgb col = talker(o.colour(now->who));
            const std::string name = now->who ? std::to_string(now->who) : "Someone";
            const Font& f = big(name, 168, false);
            c.text(f, 8, 36 - Canvas::height(f) / 2, Canvas::fit(f, name, 168), col);
            c.text(font_body, 8, 53, Canvas::fit(font_body, call.encrypted < 0 ? "Checking if the call is open" : to.empty() ? l.is_main || l.main <= 0 ? "Waiting for the call to say who" : "Named on " + mhz(l.main) + " only" : (call.group ? "to " : "private call to ") + to, 170), kText);
            if (call.emergency) pill(c, 112, 24, "EMERGENCY", kRose, kInk);
            voice_bars(c, 182, 44, 95, 34, col, at == l.heard);
            c.text_right(font_mono, 312, 38, time, kDim);
        }
    }
    static const char* uses[] = {"free", "control", "a call begins", ""};
    for (int i = 0; i < 4; ++i) {
        const int y = 71 + i * 14;
        lane(c, y, i, 13);
        if (!l.here || o.live(i)) continue;
        const char* use = uses[static_cast<int>(l.lane[i].use)];
        const int w = Canvas::width(font_tiny, use);
        if (w) c.round_rect(304 - w, y, w + 8, 13, 4, kPanel);  // readable over the end of a call
        c.text_right(font_tiny, 308, y + 1, use, l.lane[i].use == Use::Control ? kSky : kDim);
    }
    if (!l.here && follow_main_ > 0) {
        c.text(font_small, 8, 141, "Going along with " + (follow_who_.empty() ? std::string("a call") : follow_who_) + " from " + mhz(follow_main_), kMint);
        return hints(c, "Esc Back to main|Tab~E Follow off", true);
    }
    if (!l.here) return hints(c, "Y View|H Learn|" I_UP I_DOWN " Seek" + log_hint, true);

    // Two lines about the network. The lower one changes every five seconds.
    c.text(font_small, 8, 128, Canvas::fit(font_small, TetraDecoder::network(l.mcc, l.mnc), 220), kText);
    c.text_right(font_tiny, 312, 129, l.area >= 0 ? "Area " + std::to_string(l.area) : "", kDim);
    std::vector<std::pair<std::string, Rgb>> say;
    if (const Message* m = digital_data("TETRA data", 20)) {
        say.push_back({m->from + ": " + m->text, kViolet});
    } else {
        if (l.is_main && !snap_.raw) say.push_back({set_.follow ? "Auto-follow is on: calls elsewhere are followed. Tab, E: off" : "Auto-follow is off. Tab, then E turns it on", set_.follow ? kMint : kDim});
        for (const auto& x : l.calls) {
            if (x.over || x.freq <= 0 || std::fabs(x.freq - set_.freq) < 9e3 || std::time(nullptr) - x.at > 20) continue;
            say.push_back({"Now on " + mhz(x.freq) + ": " + (x.to ? TetraDecoder::who(x.to, x.group) : "a call") + (x.encrypted ? ", encrypted" : ""), kAmber});
        }
        if (l.main > 0 && !l.is_main) say.push_back({"Calls are announced on " + mhz(l.main), kAmber});
        if (l.uplink > 0) say.push_back({"The radios answer on " + mhz(l.uplink), kDim});
        if (!l.neighbours.empty()) {
            std::string s = "Neighbours: ";
            for (size_t i = 0; i < l.neighbours.size() && i < 4; ++i) s += (i ? ", " : "") + mhz(l.neighbours[i].freq);
            say.push_back({s, kDim});
        }
        if (l.cipher >= 0) say.push_back({l.cipher ? "This network can encrypt calls" : "This network does not encrypt", l.cipher ? kDim : kMint});
        if (!l.clock.empty()) say.push_back({"Network time: " + l.clock, kDim});
        if (const Message* m = digital_data("TETRA data", 1800)) say.push_back({ago(std::time(nullptr) - m->time) + ", " + m->from + ": " + m->text, kViolet});
        if (say.empty()) say.push_back({"Colour code " + std::to_string(l.colour), kDim});
    }
    if (follow_main_ > 0) say = {{"Followed here from the main channel, " + mhz(follow_main_), kMint}};
    const auto& [text, ink] = say[static_cast<size_t>(millis() / 5000) % say.size()];
    c.text(font_small, 8, 141, Canvas::fit(font_small, text, 304), ink);
    if (follow_main_ > 0) hints(c, "Esc Back to main|Tab~E Follow off|" I_ENTER " About|K Save", true);
    else hints(c, I_ENTER " About|J Messages|H Learn|" I_UP I_DOWN " Seek" + log_hint, true);
}

// The four points of a TETRA signal: how far the wave turned from one symbol to the next.
void Ui::face_symbols(Canvas& c) {
    c.text(font_head, 8, 21, "Raw signal", kText);
    c.text_right(font_small, 312, 28, "18 000 symbols a second", kDim);
    constexpr float cx = 72, cy = 96, r = 40;
    c.ring(cx, cy, r, 1, kLine);
    c.line(cx - 50, cy, cx + 50, cy, 1, kLine), c.line(cx, cy - 50, cx, cy + 50, 1, kLine);
    float size = 0;
    for (const cf& p : snap_.tetra.points) size += std::abs(p);
    size /= static_cast<float>(std::max<size_t>(1, snap_.tetra.points.size()));
    if (size > 0)
        for (const cf& p : snap_.tetra.points) c.disc(cx + std::clamp(p.real() / size * r, -52.f, 52.f), cy - std::clamp(p.imag() / size * r, -52.f, 52.f), 1.2f, kAmber, 150);
    c.text(font_tiny, 108, 54, "00", kDim), c.text(font_tiny, 26, 54, "01", kDim), c.text(font_tiny, 26, 128, "11", kDim), c.text(font_tiny, 118, 128, "10", kDim);
    c.paragraph(font_small, 146, 52, 166, 13, 4, snap_.tetra.here ? "Each dot is one symbol: how far the wave turned since the one before. Four turns, two bits each." : "Nothing received at the moment.", kText);
    c.paragraph(font_small, 146, 108, 166, 13, 3, snap_.tetra.quality > 0.7f ? "Four tight clouds: the signal is clean." : "The more the clouds spread, the more bits have to be repaired.", kDim);
    hints(c, "Tab~Z Back|V~B Volume|H Learn|Y View", true);
}

void Ui::face_raw(Canvas& c) {
    c.text(font_head, 8, 21, "Raw signal", kText);
    const bool slow = fdma_at_ && !snap_.fdma.wide;
    c.text_right(font_small, 312, 28, slow ? "2400 symbols a second" : "4800 symbols a second", kDim);
    constexpr int top = 61, gap = 17;
    for (int l = 0; l < 4; ++l)
        for (int x = 8; x < 312; x += 6) c.rect(x, top + l * gap, 2, 1, kLine);
    std::vector<float> w = snap_.wave;
    if (slow) {  // at half the speed, so every symbol fills as much of the screen
        for (size_t i = 0; 2 * i + 1 < w.size(); ++i) w[i] = (w[2 * i] + w[2 * i + 1]) / 2;
        w.resize(w.size() / 2);
    }
    int phase = 0;
    float middle = 0, step = 1;
    const bool clean = symbol_clock(w, phase, middle, step);
    if (w.size() > 300 && step > 1) {
        // The receiver's own trace, smoothed over half a symbol, 26 symbols across the screen.
        auto y_of = [&](size_t i) {
            float s = 0;
            int n = 0;
            for (size_t k = i > 2 ? i - 2 : 0; k < std::min(w.size(), i + 3); ++k, ++n) s += w[k];
            const float v = std::clamp((s / static_cast<float>(n) - middle) / step, -4.2f, 4.2f);
            return static_cast<float>(top) + (3 - v) / 2 * gap;
        };
        const float per = 304 / 260.f;
        const size_t from = static_cast<size_t>(phase);
        for (size_t i = 0; i + 1 < 260 && from + i + 1 < w.size(); ++i)
            c.line(8 + static_cast<float>(i) * per, y_of(from + i), 8 + static_cast<float>(i + 1) * per, y_of(from + i + 1), 1.8f, kAmber);
        for (size_t i = 0; clean && i < 260; i += 10) c.disc(8 + static_cast<float>(i) * per, y_of(from + i), 2.2f, kText);
    }
    const Overs::Over* now = overs().live(std::max(0, snap_.live.heard));
    std::string say = snap_.live.here || snap_.fdma.here ? "The buzz itself: four tones, two bits each." : "Nothing on the air. The buzz comes with the next call.";
    if (now) say += now->coded ? " The call is encrypted." : " The call is from " + name_of(now->who) + ".";
    c.paragraph(font_small, 8, 126, 304, 13, 2, say, kDim);
    hints(c, "Tab~Z Back to speech|V~B Volume|Y View", true);
}

// One more place where the balloon was, and with it where it should come down.
void Ui::fly(const std::string& name, long when, const Place& at, const BalloonFix& fix) {
    if (name != lander_) lander_ = name, landing_ = {}, stations_.forget(set_.freq, "Landing");
    landing_.add(when, at.lat, at.lon, fix.height, fix.climb);
    const Landing::Guess g = landing_.guess();
    if (!g.ok) return;
    Station& s = stations_.put("Landing " + name);
    s.name = "Landing " + name, s.title = "Landing", s.kind = "Landing", s.freq = set_.freq;
    s.at = {g.lat, g.lon}, s.placed = true, s.heard = when;
    s.text = fmt("in about %.0f min", std::max(1.0, g.minutes));
}

void Ui::face_balloon(Canvas& c) {
    if (flight_.empty()) {
        c.text(font_head, 8, 24, on_air() ? "Signal on the air" : "No balloon yet", kText);
        c.paragraph(font_small, 8, 52, 304, 13, 4, "Weather stations let balloons go around noon and midnight. Each one sends its height and place every second, on a frequency of its own between 400 and 406 MHz. Up and Down look for one.", kDim);
        voice_bars(c, 8, 124, 304, 30, kMint, on_air());
        return hints(c, I_UP I_DOWN " Seek|" I_LEFT I_RIGHT " Tune|Y View", true);
    }
    const auto& [when, b] = flight_.back();
    const long old = static_cast<long>(std::time(nullptr)) - when;
    char tall[24];
    if (b.height >= 1000) std::snprintf(tall, sizeof tall, "%d %03d m", static_cast<int>(b.height) / 1000, static_cast<int>(b.height) % 1000);
    else std::snprintf(tall, sizeof tall, "%.0f m", b.height);
    c.text(font_hero, 8, 21, tall, kText);
    c.text(font_body, 8, 53, (b.climb >= 0 ? "and rising " : "and falling ") + fmt("%.1f m/s", std::fabs(b.climb)), b.climb >= 0 ? kMint : kAmber);
    fact(c, 8, 74, "Drifts", b.drift.empty() ? "not known" : b.drift);
    fact(c, 8, 101, "Position", b.place);
    if (const size_t end = b.air.find(','); !b.air.empty()) fact(c, 100, 74, "Air there", b.air.substr(0, end));
    if (const Landing::Guess g = landing_.guess(); g.ok) {
        const Place at{g.lat, g.lon}, me{set_.home_lat, set_.home_lon};
        const std::string where = has_home() ? fmt("%.0f km ", km_between(me, at)) + compass_word(bearing(me, at)) + " of you" : "near " + place_text(at);
        c.text(font_small, 8, 141, Canvas::fit(font_small, "May land in " + fmt("%.0f min, ", std::max(1.0, g.minutes)) + where, 304), kAmber);
    }
    c.text(font_tiny, 8, 128, old < 5 ? "A report each second" : "Last report " + ago(old), old < 5 ? kDim : kAmber);

    constexpr int x = 192, w = 120, y = 44, h = 80;
    double most = 1000;
    for (const auto& p : flight_) most = std::max(most, p.second.height);
    const double scale = most < 5000 ? 1000 : most < 10000 ? 2000 : 5000, top = std::ceil(most / scale) * scale;
    for (int i = 0; i < 4; ++i) c.rect(x, y + h * i / 3, w, 1, kLine);
    const double t0 = static_cast<double>(flight_.front().first), t1 = std::max(t0 + 30, static_cast<double>(when));
    std::vector<Canvas::Point> area;
    for (const auto& p : flight_) area.push_back({static_cast<float>(x + (static_cast<double>(p.first) - t0) / (t1 - t0) * w), static_cast<float>(y + h - p.second.height / top * h)});
    for (size_t i = 1; i < area.size(); ++i) c.line(area[i - 1].x, area[i - 1].y, area[i].x, area[i].y, 2, kMint);
    const Canvas::Point end = area.back();
    area.push_back({end.x, static_cast<float>(y + h)});
    area.push_back({static_cast<float>(x), static_cast<float>(y + h)});
    c.fill(area, kMint, 36);
    c.ring(end.x, end.y, 4 + static_cast<float>(millis() % 1500) / 200, 1, kMint, 255 - static_cast<int>(millis() % 1500) / 6);
    c.disc(end.x, end.y, 3.2f, kText);
    c.text_right(font_tiny, x - 4, y - 5, fmt("%.0f km", top / 1000), kDim);
    c.text_right(font_tiny, x - 4, y + h - 5, "0", kDim);
    char start[16];
    const std::time_t t = flight_.front().first;
    std::strftime(start, sizeof start, "%H:%M", std::localtime(&t));
    c.text(font_tiny, x, y + h + 4, start, kDim);
    c.text_right(font_tiny, x + w, y + h + 4, "now", kDim);
    hints(c, "G Map|J Messages|" I_UP I_DOWN " Seek|Y View", true);
}

void Ui::face_sensors(Canvas& c) {
    // The newest from each sender, and for thermometers how it went before.
    struct Sender {
        const Message* m;
        std::vector<double> past;  // newest first
        Climate now;
        bool climate;
    };
    std::vector<Sender> all;
    for (const MessageLog::Entry& e : messages_.all()) {
        if (!MessageLog::same(e.m.freq, set_.freq)) continue;
        Climate k;
        const bool climate = read_climate(e.m.text, k);
        const auto at = std::find_if(all.begin(), all.end(), [&](const Sender& s) { return s.m->from == e.m.from; });
        if (at == all.end()) all.push_back({&e.m, {k.celsius}, k, climate});
        else if (climate && at->past.size() < 60) at->past.push_back(k.celsius);
    }
    if (all.empty()) {
        c.text(font_head, 8, 24, "Listening for sensors", kText);
        c.paragraph(font_small, 8, 52, 304, 13, 4, "Thermometers, door bells, tyre sensors and remote controls share this frequency. Each sends a short burst and is silent again, often for a minute or more.", kDim);
        voice_bars(c, 8, 122, 304, 34, kAmber, on_air());
        return hints(c, I_LEFT I_RIGHT " Tune|Y View|J Messages", true);
    }
    std::stable_sort(all.begin(), all.end(), [](const Sender& a, const Sender& b) { return a.climate > b.climate; });
    const long now = static_cast<long>(std::time(nullptr));
    int y = 25;
    size_t i = 0;
    for (; i < all.size() && i < 2 && all[i].climate; ++i) {
        const Sender& s = all[i];
        const int x = i ? 164 : 6;
        const Rgb col = i ? kAmber : kSky;
        c.round_rect(x, 25, 150, 78, 7, kPanel);
        const std::string damp = s.now.humidity >= 0 ? std::to_string(s.now.humidity) + "% damp" : ago(now - s.m->time);
        c.text_right(font_small, x + 142, 28, damp, kDim);
        // "Weather" goes without saying beside a temperature.
        std::string from = s.m->from.rfind("Weather ", 0) == 0 ? s.m->from.substr(8) : s.m->from;
        from[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(from[0])));
        c.text(font_small, x + 8, 28, Canvas::fit(font_small, from, 128 - Canvas::width(font_small, damp)), kDim);
        c.text(font_hero, x + 8, 39, fmt("%.1f \x7F" "C", s.now.celsius), kText);
        double lo = s.past[0], hi = lo;
        for (double v : s.past) lo = std::min(lo, v), hi = std::max(hi, v);
        const double mid = (lo + hi) / 2, half = std::max((hi - lo) / 2, 0.5);
        const size_t n = s.past.size();
        float px = 0, py = 0;
        for (size_t k = n; k-- > 0;) {  // oldest first, ending at the right
            const float gx = n > 1 ? static_cast<float>(x + 140) - static_cast<float>(k) * 130 / static_cast<float>(n - 1) : static_cast<float>(x + 140);
            const float gy = 86 - static_cast<float>((s.past[k] - mid) / half) * 9;
            if (k + 1 < n) c.line(px, py, gx, gy, 1.8f, col);
            px = gx, py = gy;
        }
        c.disc(px, py, 2.6f, kText);
        y = 107;
    }
    // Below: the thermometers' wind, rain and light, then those without a temperature.
    struct Row {
        const Message* m;
        std::string text;
    };
    std::vector<Row> rows;
    for (size_t k = 0; k < all.size(); ++k) {
        std::string text = all[k].m->text;
        if (k < i) {
            const size_t more = text.find(all[k].now.humidity >= 0 ? "% " : " \x7F" "C, "), damp = text.find("humidity "), cut = damp != std::string::npos ? text.find(", ", damp) : more != std::string::npos ? text.find(", ", more) : more;
            if (cut == std::string::npos) continue;
            text = text.substr(cut + 2);
        }
        rows.push_back({all[k].m, text});
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.m->time > b.m->time; });
    for (size_t k = 0; k < rows.size() && y <= 137; ++k, y += 15) {
        const std::string when = ago(now - rows[k].m->time);
        const int x = c.text(font_body, 8, y, Canvas::fit(font_body, rows[k].m->from, 130), kText);
        c.text(font_small, std::max(x + 10, 130), y + 1, Canvas::fit(font_small, rows[k].text, 300 - std::max(x + 10, 130) - Canvas::width(font_tiny, when)), kDim);
        c.text_right(font_tiny, 312, y + 2, when, kDim);
    }
    hints(c, "J All messages|" I_LEFT I_RIGHT " Tune|Y View", true);
}

// Frequencies that carry nothing but short reports: aircraft, ships, amateurs, meters.
void Ui::face_reports(Canvas& c, bool aircraft) {
    std::vector<const Message*> all;
    for (const MessageLog::Entry& e : messages_.all())
        if (MessageLog::same(e.m.freq, set_.freq) && all.size() < 60 &&
            std::none_of(all.begin(), all.end(), [&](const Message* m) { return m->from == e.m.from; }))
            all.push_back(&e.m);
    if (all.empty()) {
        c.text(font_head, 8, 24, aircraft ? "Waiting for an aircraft" : "Waiting for a report", kText);
        c.paragraph(font_small, 8, 52, 304, 13, 4,
                    aircraft ? "Aircraft send short texts to the ground here: positions, gate times, weather requests. Each lasts less than a second. Near an airport there are several a minute."
                             : "Stations here send short reports with their name and often their place, and are silent in between.",
                    kDim);
        voice_bars(c, 8, 122, 304, 34, kSky, on_air());
        return hints(c, I_LEFT I_RIGHT " Tune|Y View|J Messages", true);
    }
    const long now = static_cast<long>(std::time(nullptr));
    for (size_t i = 0; i < all.size() && i < 3; ++i) {
        const Message& m = *all[i];
        const int y = 25 + static_cast<int>(i) * 30;
        const Rgb col = i ? kSky : kAmber;
        if (!i) c.round_rect(6, y, 308, 28, 6, kPanel);
        if (aircraft) plane(c, 19, static_cast<float>(y) + 14, 0.85f, 0.7f, col);
        else c.ring(19, static_cast<float>(y) + 14, 6, 1.4f, col, 120), c.disc(19, static_cast<float>(y) + 14, 3.4f, col);
        const std::string when = ago(now - m.time);
        c.text(font_body, 34, y, Canvas::fit(font_body, m.from.empty() ? m.kind : m.from, 268 - Canvas::width(font_tiny, when)), i ? kText : kAmber);
        c.text_right(font_tiny, 306, y + 3, when, kDim);
        c.text(font_small, 34, y + 14, Canvas::fit(font_small, m.text, 272), kDim);
    }
    // The newest once more, as much of it as fits.
    c.round_rect(6, 116, 308, 36, 6, kLine);
    c.round_rect(7, 117, 306, 34, 5, kInk);
    c.paragraph(font_small, 13, 119, 294, 13, 2, all[0]->text, kText);
    hints(c, "G Map|J All messages|Y View|" I_LEFT I_RIGHT " Tune", true);
}

// ---------------------------------------------------------------- the keys behind Tab

int Ui::section() const {
    switch (view_) {
        case View::Map: return 1;
        case View::Bands:
        case View::About:
        case View::Sky:
        case View::Deep:
        case View::Discover: return 2;
        case View::Stats:
        case View::Log: return 3;
        case View::Help:
        case View::Learn: return 4;
        case View::Friends: return 5;
        default: return 0;
    }
}

void Ui::open_section(int i) {
    switch (i) {
        case 0: go(View::Explore); break;
        case 1: open_map(); break;
        case 2:
            if (view_ == View::Discover) break;
            go(View::Explore);
            key_explore({Key::Char, 'd'});
            break;
        case 3: open_log(0); break;
        case 5: open_friends(); break;
        default: open_learn(); break;
    }
}

// The arrows are printed on F, X, Z and C, so those letters tune. After Tab they are letters.
void Ui::key_sheet(const KeyPress& k) {
    if (k.repeat) return;
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Left || k.key == Key::Right) {
        if (!ch) return void(sheet_at_ = (sheet_at_ + (k.key == Key::Right ? 1 : 5)) % 6);
    } else if (k.key == Key::Up || k.key == Key::Down) {
        if (!ch) return;
    }
    sheet_ = false;
    if (k.key == Key::Esc || k.key == Key::Backspace || k.key == Key::Tab) return;
    if (k.key == Key::Enter) return open_section(sheet_at_);
    if (ch >= '1' && ch <= '6') return open_section(ch - '1');
    switch (ch) {
        case 0: return;
        case 'z': return raw_toggle();
        case 'x': return log_toggle();
        case 'c': return clean_step();
        case 'f': return hunt_here();
        case 'w': return go(View::Data);
        case 'p': return open_places();
        case 's': return open_scan();
        case 'a': return open_alerts(0);
        case 't': return open_past();
        case 'b': return open_stats();
        case 'd': return open_deep();
        case 'e': return follow_toggle();
        case 'l': return open_saved();
        case 'h': return open_learn();
        default: break;
    }
    if (ch >= '0' && ch <= '9') return;
    if (view_ != View::Explore) go(View::Explore);
    key_explore({Key::Char, ch});
}

void Ui::raw_toggle() {
    if (deep_on()) return toast("The deep scan has the receiver", 1800);
    if (!raw_ && (dual() || (face() != Face::Dmr && face() != Face::Tetra && face() != Face::Fdma))) return toast("The raw buzz is for digital voice channels", 2000);
    raw_ = !raw_;
    if (view_ != View::Explore) go(View::Explore);
    apply();
    toast(raw_ ? face() == Face::Tetra ? "This is how TETRA sounds without decoding" : face() == Face::Fdma ? "This is how it sounds without decoding" : "This is how DMR sounds without decoding" : "Back to speech", 1800);
}

void Ui::log_toggle() {
    if (set_.log_all) {
        set_.log_all = false;
        set_.log_on.clear();
        toast("Log off: nothing is saved", 2000);
    } else {
        const bool on = !set_.logs(mine());
        set_.set_log(mine(), on);
        if (view_ == View::Log) log_freq_ = mine();
        toast(on ? "Log on for " + mhz(mine()) : "Log off for " + mhz(mine()), 2000);
    }
    apply();
}

void Ui::hunt_here() {
    if (dual()) return toast("The finder follows one frequency: tap U twice first", 2200);
    hunt_peak_ = hunt_level_ = 0;
    hunt_trace_.clear();
    go(View::Hunt);
}

void Ui::draw_sheet(Canvas& c) {
    c.unclip();
    c.clear(kInk);
    title(c, store_.sites().size() > 1 ? "Keys, at " + Canvas::fit(font_title, store_.here().name, 96) : "Keys", deep_on() ? "deep scan, " + std::to_string(static_cast<int>(100 * deep_.progress(millis()))) + "%" : mhz(set_.freq) + " MHz, " + (face() == Face::Dmr ? "DMR" : face() == Face::Tetra ? "TETRA" : face() == Face::Fdma ? snap_.fdma.nxdn ? "NXDN" : "dPMR" : mode_name(set_.mode)));
    log_mark(c, Canvas::W - 6);
    static const char* sections[] = {"Listen", "Map", "Discover", "Log", "Learn", "Friends"};
    int words = 0;
    for (int i = 0; i < 6; ++i) words += Canvas::width(font_small, std::to_string(i + 1) + " " + sections[i]);
    const int pad = (Canvas::W - 12 - 5 * 3 - words) / 6;
    for (int i = 0, x = 6; i < 6; ++i) {
        const bool on = i == sheet_at_;
        const std::string n = std::to_string(i + 1) + " ";
        const int w = Canvas::width(font_small, n + sections[i]) + pad;
        c.round_rect(x, 22, w, 20, 6, on ? kAmber : kPanel);
        c.text(font_small, c.text(font_small, x + pad / 2, 25, n, on ? kInk : kAmber), 25, sections[i], on ? kInk : kText);
        if (i == 5 && !fr_.gifts.empty()) c.disc(static_cast<float>(x + w) - 5, 26, 3, kMint);
        x += w + 3;
    }
    auto key = [&](int x, int y, const char* k, const std::string& what, bool lit) {
        c.round_rect(x, y, 15, 14, 4, lit ? kAmber : kLine);
        c.text_centre(font_small, x + 8, y, k, lit ? kInk : kText);
        c.text(font_small, x + 19, y, what, kText);
    };
    c.text(font_tiny, 8, 43, "After Tab, these letters do more than tune", kDim);
    const std::string more[][2] = {{"S", "Scanner"}, {"D", "Deep scan"}, {"A", "Alerts"}, {"P", "Places"},
                                   {"T", "Past hours"}, {"B", "Busy"}, {"F", "Find it"}, {"W", "Waveform"},
                                   {"E", set_.follow ? "Follow: on" : "Follow: off"}, {"X", set_.logs(mine()) ? "Log: on" : "Log: off"}, {"C", "Cleaner"}, {"Z", raw_ ? "Speech" : "Raw"}};
    for (int i = 0; i < 12; ++i) key(8 + i % 4 * 78, 55 + i / 4 * 16, more[i][0].c_str(), more[i][1], true);
    c.rect(8, 104, 304, 1, kLine);
    static const char* keys[][2] = {{"Y", "View"}, {"U", "Dual"}, {"G", "Map"}, {"N", "Bands"}, {"J", "Messages"}, {"R", "Record"}, {"K", "Save"}, {"M", "Mode"}, {"L", "Saved"}, {"Q", "Squelch"}, {"O", "Options"}, {"H", "Learn"}};
    for (int i = 0; i < 12; ++i) key(8 + i % 4 * 78, 107 + i / 4 * 16, keys[i][0], keys[i][1], false);
    hints(c, I_LEFT I_RIGHT " Pick|" I_ENTER " Open|Tab Close");
}
