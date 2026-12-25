// Just enough JSON to talk with SPKG and to read what a friend sent. That last part comes from
// another person's app, so nothing about it is taken for granted.
#pragma once
#include <string>
#include <utility>
#include <vector>

struct Json {
    enum class Kind { Null, Bool, Number, Text, List, Map };
    Kind kind{Kind::Null};
    bool yes{false};
    double number{0};
    std::string text;
    std::vector<Json> list;
    std::vector<std::pair<std::string, Json>> map;

    const Json& operator[](const char* key) const;  // an empty one when it isn't there
    // False when the text is not one whole value, or nested deeper than anything sensible.
    static bool parse(const std::string& s, Json& out);
    static std::string quote(const std::string& s);  // with the quotation marks
};

std::string base64(const std::string& data);
bool from_base64(const std::string& s, std::string& out);
