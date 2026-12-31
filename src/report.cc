#include "report.h"
#include "shared/icons.h"
#include "shared/personal_data.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string_view>
#include <utility>

namespace weather {

namespace {

// As much of JSON as there is, in a tree; numbers stay text.
struct Json {
    std::string text;
    std::vector<std::pair<std::string, Json>> in;        // of an array, without names
    bool list = false;

    const Json& operator[](std::string_view key) const {
        static const Json kNone;
        for (const auto& [k, v] : in) if (k == key) return v;
        return kNone;
    }
    const Json& at(size_t i) const {
        static const Json kNone;
        return list && i < in.size() ? in[i].second : kNone;
    }
    [[nodiscard]] int number(int otherwise = 0) const {
        char* end = nullptr;
        const long v = std::strtol(text.c_str(), &end, 10);
        return end == text.c_str() ? otherwise : static_cast<int>(std::clamp(v, -100000L, 100000L));
    }
    [[nodiscard]] double real() const {
        const double v = std::strtod(text.c_str(), nullptr);
        return v > 0 && v < 10000 ? v : 0;
    }
};

class Reader {
public:
    explicit Reader(const std::string& s) : s_(s) {}
    bool all(Json& out) { return value(out, 0) && (space(), at_ == s_.size()); }

private:
    void space() { while (at_ < s_.size() && (s_[at_] == ' ' || s_[at_] == '\n' || s_[at_] == '\r' || s_[at_] == '\t')) ++at_; }
    bool is(char c) { space(); if (at_ < s_.size() && s_[at_] == c) { ++at_; return true; } return false; }
    bool string(std::string& out) {
        if (!is('"')) return false;
        while (at_ < s_.size()) {
            const char c = s_[at_++];
            if (c == '"') return true;
            if (c != '\\') { if (static_cast<unsigned char>(c) >= 0x20) out += c; continue; }
            if (at_ >= s_.size()) return false;
            const char e = s_[at_++];
            if (e == 'u') {
                if (at_ + 4 > s_.size()) return false;
                const unsigned u = static_cast<unsigned>(std::strtoul(s_.substr(at_, 4).c_str(), nullptr, 16));
                at_ += 4;
                if (u < 0x20 || (u >= 0xD800 && u < 0xE000)) continue;      // (no pairs: there's nothing up there to say)
                if (u < 0x80) out += static_cast<char>(u);
                else if (u < 0x800) { out += static_cast<char>(0xC0 | (u >> 6)); out += static_cast<char>(0x80 | (u & 0x3F)); }
                else { out += static_cast<char>(0xE0 | (u >> 12)); out += static_cast<char>(0x80 | ((u >> 6) & 0x3F)); out += static_cast<char>(0x80 | (u & 0x3F)); }
            } else if (e == '"' || e == '\\' || e == '/') out += e;
            else out += ' ';
        }
        return false;
    }
    bool value(Json& out, int depth) {
        if (depth > 16 || ++count_ > 50000) return false;
        space();
        if (at_ >= s_.size()) return false;
        if (s_[at_] == '"') return string(out.text);
        if (is('{')) {
            if (is('}')) return true;
            do {
                std::string key;
                Json v;
                if (!string(key) || !is(':') || !value(v, depth + 1)) return false;
                out.in.emplace_back(std::move(key), std::move(v));
            } while (is(','));
            return is('}');
        }
        if (is('[')) {
            out.list = true;
            if (is(']')) return true;
            do {
                Json v;
                if (!value(v, depth + 1)) return false;
                out.in.emplace_back(std::string{}, std::move(v));
            } while (is(','));
            return is(']');
        }
        while (at_ < s_.size() && s_[at_] != ',' && s_[at_] != '}' && s_[at_] != ']' && static_cast<unsigned char>(s_[at_]) > ' ') out.text += s_[at_++];
        return !out.text.empty();
    }

    const std::string& s_;
    size_t at_ = 0, count_ = 0;
};

std::string words(const Json& list) {                    // [{"value": "Partly Cloudy "}]
    std::string s = list.at(0)["value"].text;
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return fbx::shared::personal::cut(s, 80);
}

std::optional<int64_t> utc(int y, int m, int d, int hour = 0, int minute = 0) {
    if (y < 2000 || y > 3000 || m < 1 || m > 12 || d < 1 || d > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59) return std::nullopt;
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    return ::timegm(&tm);
}

// "09:41 PM" → minutes since midnight; "No sunrise" → none.
std::optional<int> minutes(const std::string& s) {
    int h = 0, m = 0;
    char half = 0;
    if (std::sscanf(s.c_str(), "%d:%d %cM", &h, &m, &half) != 3 || h < 1 || h > 12 || m < 0 || m > 59 || (half != 'A' && half != 'P')) return std::nullopt;
    return (h % 12 + (half == 'P' ? 12 : 0)) * 60 + m;
}
std::string clockOf(const std::string& s) {
    const auto m = minutes(s);
    return m ? clock(*m * 60) : std::string{};
}

}  // namespace

std::string clock(int64_t at) {
    char out[16];
    const int64_t m = ((at / 60) % 1440 + 1440) % 1440;
    std::snprintf(out, sizeof(out), "%02d:%02d", static_cast<int>(m / 60), static_cast<int>(m % 60));
    return out;
}

std::string weekday(int64_t at) {
    static const char* kDays[] = {"Thursday", "Friday", "Saturday", "Sunday", "Monday", "Tuesday", "Wednesday"};   // (from 1970 on)
    return kDays[((at / 86400) % 7 + 7) % 7];
}

std::optional<Report> read(const std::string& json, int64_t when) {
    Json j;
    if (json.size() > (1u << 20) || !Reader(json).all(j)) return std::nullopt;
    const Json& now = j["current_condition"].at(0);
    if (now.in.empty() || now["temp_C"].text.empty()) return std::nullopt;
    Report r;
    r.temp = {now["temp_C"].number(), now["temp_F"].number()};
    r.feels = {now["FeelsLikeC"].number(r.temp.c), now["FeelsLikeF"].number(r.temp.f)};
    r.code = now["weatherCode"].number();
    r.text = words(now["weatherDesc"]);
    r.humidity = std::clamp(now["humidity"].number(), 0, 100);
    r.uv = std::clamp(now["uvIndex"].number(), 0, 20);
    r.wind_kph = std::max(0, now["windspeedKmph"].number());
    r.wind_from = now["winddir16Point"].text.substr(0, 3);
    r.mm = now["precipMM"].real();

    const Json& area = j["nearest_area"].at(0);
    for (const char* key : {"areaName", "country"})
        if (const std::string s = words(area[key]); !s.empty()) r.near += (r.near.empty() ? "" : ", ") + s;
    {
        char* a_end = nullptr;
        char* b_end = nullptr;
        const std::string& a = area["latitude"].text;
        const std::string& b = area["longitude"].text;
        r.lat = std::strtod(a.c_str(), &a_end);
        r.lon = std::strtod(b.c_str(), &b_end);
        r.located = a_end != a.c_str() && b_end != b.c_str() && r.lat >= -90 && r.lat <= 90 && r.lon >= -180 && r.lon <= 180 &&
                    (r.lat != 0 || r.lon != 0);
    }

    for (const auto& [_, d] : j["weather"].in) {
        int y = 0, m = 0, dd = 0;
        if (std::sscanf(d["date"].text.c_str(), "%d-%d-%d", &y, &m, &dd) != 3) continue;
        const auto at = utc(y, m, dd);
        if (!at || r.days.size() >= 14) continue;
        Day day;
        day.at = *at;
        day.high = {d["maxtempC"].number(), d["maxtempF"].number()};
        day.low = {d["mintempC"].number(), d["mintempF"].number()};
        day.sunrise = clockOf(d["astronomy"].at(0)["sunrise"].text);
        day.sunset = clockOf(d["astronomy"].at(0)["sunset"].text);
        for (const auto& [__, h] : d["hourly"].in) {
            const int t = h["time"].number(-1);              // "0", "300", … "2100"
            if (t < 0 || t > 2359 || t % 100 > 59 || day.hours.size() >= 24) continue;
            Hour x;
            x.at = *at + t / 100 * 3600 + t % 100 * 60;
            x.temp = {h["tempC"].number(), h["tempF"].number()};
            x.code = h["weatherCode"].number();
            x.text = words(h["weatherDesc"]);
            x.rain = std::clamp(std::max(h["chanceofrain"].number(), h["chanceofsnow"].number()), 0, 100);
            x.mm = h["precipMM"].real();
            x.wind_kph = std::max(0, h["windspeedKmph"].number());
            x.wind_from = h["winddir16Point"].text.substr(0, 3);
            day.rain = std::max(day.rain, x.rain);
            day.mm += x.mm;
            day.wind_kph = std::max(day.wind_kph, x.wind_kph);
            if (day.text.empty() || x.at - *at <= 12 * 3600) { day.code = x.code; day.text = x.text; }
            day.hours.push_back(std::move(x));
        }
        r.days.push_back(std::move(day));
    }

    // The same moment by its clock and by UTC's: how far the one is ahead, to the quarter of
    // an hour. (13 ahead and 11 behind look alike: the date says which.)
    const std::string local = now["localObsDateTime"].text;
    const size_t space = local.find(' ');
    const auto here = space == std::string::npos ? std::nullopt : minutes(local.substr(space + 1));
    const auto there = minutes(now["observation_time"].text);
    int y = 0, m = 0, d = 0;
    if (here && there && std::sscanf(local.c_str(), "%d-%d-%d", &y, &m, &d) == 3) {
        if (const auto midnight = utc(y, m, d)) {
            int64_t best = INT64_MAX;
            for (const int days : {-1, 0, 1}) {
                const int64_t ahead = std::lround((*here - *there) / 15.0) * 900 + days * 86400;
                const int64_t off = std::abs(*midnight + *here * 60 - ahead - when);
                if (ahead >= -12 * 3600 && ahead <= 14 * 3600 && off < best) { best = off; r.offset = ahead; }
            }
        }
    }
    return r;
}

std::vector<Hour> next(const Report& r, int64_t now, size_t most) {
    std::vector<Hour> out;
    const int64_t local = now + r.offset;
    for (const auto& d : r.days)
        for (size_t i = 0; i < d.hours.size() && out.size() < most; ++i) {
            const int64_t until = i + 1 < d.hours.size() ? d.hours[i + 1].at : d.at + 86400;
            if (until > local) out.push_back(d.hours[i]);
        }
    return out;
}

std::vector<Day> daysFrom(const Report& r, int64_t now) {
    std::vector<Day> out;
    for (const auto& d : r.days) if (d.at + 86400 > now + r.offset) out.push_back(d);
    return out;
}

bool dark(const Report& r, int64_t now) {
    const std::string t = clock(now + r.offset);
    for (const auto& d : r.days) {
        if (now + r.offset < d.at || now + r.offset >= d.at + 86400 || d.sunrise.empty() || d.sunset.empty()) continue;
        return t < d.sunrise || t >= d.sunset;
    }
    return false;
}

const char* icon(int code, bool dark) {
    switch (code) {
        case 113: return dark ? ICON_MOON_SMALL : ICON_SUN;
        case 116: return dark ? ICON_CLOUD : ICON_PARTLY_CLOUDY;
        case 119: case 122: return ICON_CLOUD;
        case 143: case 248: case 260: return ICON_FOG;
        case 200: case 386: case 389: case 392: case 395: return ICON_STORM;
        case 176: case 263: case 266: case 293: case 296: case 353: return dark ? ICON_RAIN : ICON_SHOWERS;
        case 299: case 302: case 305: case 308: case 356: case 359: return ICON_RAIN;
        case 182: case 185: case 281: case 284: case 311: case 314: case 317: case 320: case 350: case 362: case 365: case 374: case 377: return ICON_SNOW;
        case 179: case 227: case 230: case 323: case 326: case 329: case 332: case 335: case 338: case 368: case 371: return ICON_SNOWFLAKE;
        default: return ICON_THERMOMETER;
    }
}

}  // namespace weather
