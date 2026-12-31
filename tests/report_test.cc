#include "../src/report.h"
#include <gtest/gtest.h>
#include <string>

using namespace weather;

namespace {

constexpr int64_t kNow = 1797424200;                        // 2026-12-16 12:30 UTC

std::string hour(int t, int c, int rain, int code = 116) {
    const std::string s = std::to_string(t);
    return R"({"time":")" + s + R"(","tempC":")" + std::to_string(c) + R"(","tempF":"40","weatherCode":")" + std::to_string(code) +
           R"(","weatherDesc":[{"value":"Partly Cloudy "}],"chanceofrain":")" + std::to_string(rain) + R"(","chanceofsnow":"0","precipMM":"0.5","windspeedKmph":"9","winddir16Point":"N"})";
}
std::string day(const char* date, const char* rise = "07:38 AM") {
    std::string h;
    for (int i = 0; i < 8; ++i) h += (i ? "," : "") + hour(i * 300, i, i * 10, i == 4 ? 113 : 116);
    return std::string(R"({"date":")") + date + R"(","maxtempC":"6","maxtempF":"43","mintempC":"-3","mintempF":"27","astronomy":[{"sunrise":")" + rise + R"(","sunset":"05:15 PM"}],"hourly":[)" + h + "]}";
}
std::string report(const std::string& local = "2026-12-16 09:30 PM", const std::string& utc = "12:30 PM") {
    return R"({"current_condition":[{"temp_C":"-2","temp_F":"28","FeelsLikeC":"-6","weatherCode":"113","weatherDesc":[{"value":"Clear"}],"humidity":"50","windspeedKmph":"7","winddir16Point":"NW","uvIndex":"0","localObsDateTime":")" +
           local + R"(","observation_time":")" + utc + R"("}],"nearest_area":[{"areaName":[{"value":"São \"X\""}],"country":[{"value":"Nowhere"}]}],"weather":[)" +
           day("2026-12-16") + "," + day("2026-12-17", "No sunrise") + "," + day("2026-12-18") + "]}";
}

}  // namespace

TEST(Report, Reads) {
    const auto r = read(report(), kNow);
    ASSERT_TRUE(r);
    EXPECT_EQ(-2, r->temp.c);
    EXPECT_EQ(28, r->temp.f);
    EXPECT_EQ(-6, r->feels.c);
    EXPECT_EQ("Clear", r->text);
    EXPECT_EQ("São \"X\", Nowhere", r->near);
    EXPECT_EQ(9 * 3600, r->offset);
    ASSERT_EQ(3u, r->days.size());
    const Day& d = r->days[0];
    EXPECT_EQ("07:38", d.sunrise);
    EXPECT_EQ("17:15", d.sunset);
    EXPECT_EQ(70, d.rain);
    EXPECT_DOUBLE_EQ(4.0, d.mm);
    EXPECT_EQ(113, d.code) << "midday's";
    EXPECT_EQ("Partly Cloudy", d.text);
    EXPECT_EQ("", r->days[1].sunrise);
    EXPECT_EQ("Wednesday", weekday(d.at));
}

TEST(Report, TheNextHoursByThatPlacesClock) {
    const auto r = read(report(), kNow);
    ASSERT_TRUE(r);
    auto h = next(*r, kNow, 8);                              // 21:30 there
    ASSERT_EQ(8u, h.size());
    EXPECT_EQ("21:00", clock(h[0].at));
    EXPECT_EQ("00:00", clock(h[1].at));
    EXPECT_EQ("Thursday", weekday(h[1].at));
    EXPECT_TRUE(dark(*r, kNow));
    EXPECT_FALSE(dark(*r, kNow + 14 * 3600));               // 11:30 next day: no sunrise known
    EXPECT_FALSE(dark(*r, kNow - 9 * 3600));                // 12:30
    EXPECT_EQ(3u, daysFrom(*r, kNow).size());
    EXPECT_EQ(2u, daysFrom(*r, kNow + 3 * 3600).size()) << "an old report: that day is over";
    EXPECT_TRUE(next(*r, kNow + 10 * 86400, 8).empty());
}

TEST(Report, Offsets) {
    EXPECT_EQ(-8 * 3600, read(report("2026-12-16 04:30 AM"), kNow)->offset);
    EXPECT_EQ(19800, read(report("2026-12-16 06:00 PM"), kNow)->offset);                     // India
    EXPECT_EQ(13 * 3600, read(report("2026-12-17 01:30 AM"), kNow)->offset);                 // New Zealand
    EXPECT_EQ(-5 * 3600, read(report("2026-12-15 09:30 PM", "02:30 AM"), kNow - 10 * 3600)->offset);
    EXPECT_EQ(0, read(report("rubbish"), kNow)->offset);
}

TEST(Report, StrangeOnes) {
    const std::string good = report();
    for (size_t n = 0; n < good.size(); n += 7) (void)read(good.substr(0, n), kNow);
    for (const char* s : {"", "Unknown location; please try ~37.5,127", "{}", "[]", "{\"current_condition\":[]}", "{\"current_condition\":[{}]}", "{\"a\":\"\\", "{\"a\":\"\\u12"}) EXPECT_FALSE(read(s, kNow)) << s;
    EXPECT_FALSE(read(std::string(100000, '['), kNow)) << "not that deep";
    std::string odd = good;
    for (size_t at; (at = odd.find("\"300\"")) != std::string::npos;) odd.replace(at, 5, "\"-99999999999999999\"");
    ASSERT_TRUE(read(odd, kNow));
    EXPECT_EQ(7u, read(odd, kNow)->days[0].hours.size());
}

// What's too long is cut between two letters, not through one.
TEST(Report, ALongPlaceIsCutAtALetter) {
    std::string name, json = report();
    while (name.size() < 90) name += "가";
    json.replace(json.find("São \\\"X\\\""), std::string("São \\\"X\\\"").size(), "x" + name);
    const auto r = read(json, kNow);
    ASSERT_TRUE(r);
    EXPECT_EQ("x" + name.substr(0, 78) + ", Nowhere", r->near);
}
