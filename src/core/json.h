// A small JSON reader, for the answers of picture services.
#pragma once
#include <string>
#include <vector>

namespace av {

struct Json {
    enum class Kind { Null, Bool, Number, Text, List, Object };
    static bool parse(const std::string& s, Json& out);  // false unless all of it is well formed

    Kind kind = Kind::Null;
    double number = 0;  // 1 for true
    std::string text;
    std::vector<Json> items;        // of a list; for an object, its values
    std::vector<std::string> keys;  // of an object
    // What isn't there is Null.
    const Json& operator[](const char* key) const;
    const Json& operator[](size_t i) const;
};

}  // namespace av
