// Who a DMR radio belongs to. Amateur radios are registered at RadioID.net, and the list is
// public: a number in the call details becomes a callsign, a name and a town.
#pragma once
#include <cstdint>
#include <string>

struct RadioId {
    std::string call, name, city;
    bool found() const { return !call.empty(); }
};

namespace radio_ids {
// Reads the list in the background: the one that comes with the app, and DMRIds.dat or
// user.csv in the app's data folder if one is there (it wins, so a newer list can be dropped in).
void load_async(const std::string& data_dir);
// Reads a list now, from text (for the tests). Lines of "id<TAB>call<TAB>name[<TAB>town]", or
// RadioID.net's own "id,call,first,last,town,..." form.
void load_text(std::string text);
RadioId lookup(uint32_t id);  // empty until the list is read, or for an unknown radio
size_t size();
}  // namespace radio_ids
