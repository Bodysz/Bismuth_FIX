#pragma once

#include <common.hpp>
#include <fmt/format.h>
#include <string>

// Measures how long the different parts of loading a level take
class LoadingTimes {
public:
    // Everything since the last time this was called counts as this part
    void add(const char* name) {
        u64 now = getTime();
        text += fmt::format("{}{} {} ms", text.empty() ? "" : ", ", name, (now - last) / 1000000);
        last = now;
    }

    inline u64 getTotal() const { return (last - start) / 1000000; }

    inline const std::string& getText() const { return text; }

private:
    u64 start = getTime();
    u64 last = start;
    std::string text;
};
