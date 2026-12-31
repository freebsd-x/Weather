#pragma once

// wttr.in's report (its ?format=j1) as the window needs it. It comes from outside, so it's
// read here, in the app's sandbox, and whatever is missing or strange in it is left out.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace weather {

struct Degrees { int c = 0, f = 0; };

struct Hour {                       // three of them, really
    int64_t     at = 0;             // the place's own clock, in seconds as if it were UTC's
    Degrees     temp;
    int         code = 0;           // what it's like (WWO's numbers)
    std::string text;
    int         rain = 0;           // how likely, in percent (or snow)
    double      mm = 0;
    int         wind_kph = 0;
    std::string wind_from;          // "NW"
};

struct Day {
    int64_t     at = 0;             // its midnight, as above
    Degrees     high, low;
    int         code = 0;           // at midday
    std::string text;
    int         rain = 0;           // the likeliest hour's
    double      mm = 0;             // all of it
    int         wind_kph = 0;       // the strongest
    std::string sunrise, sunset;    // "07:38"; "" where there's none that day
    std::vector<Hour> hours;
};

struct Report {
    std::string near;               // the place the station is at: "Jungnim, South Korea"
    double      lat = 0, lon = 0;   // where the place asked for is (wttr.in's nearest_area)
    bool        located = false;
    Degrees     temp, feels;
    int         code = 0, humidity = 0, uv = 0, wind_kph = 0;
    std::string text, wind_from;
    double      mm = 0;
    int64_t     offset = 0;         // its clock, ahead of UTC, in seconds
    std::vector<Day> days;
};

// `when`: when it was fetched.
std::optional<Report> read(const std::string& json, int64_t when);

// The hours from `now` (UTC) on: the one it's in first, `most` of them.
std::vector<Hour> next(const Report& r, int64_t now, size_t most);
// The days from today on, where the place is.
std::vector<Day> daysFrom(const Report& r, int64_t now);
bool dark(const Report& r, int64_t now);            // between sunset and sunrise there

const char* icon(int code, bool dark);
std::string clock(int64_t at);                      // "21:00"
std::string weekday(int64_t at);                    // "Thursday"

}  // namespace weather
