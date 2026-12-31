// Weather — now, the next hours and the days after, for a few places. The desktop asks
// wttr.in and keeps the last report of each (com.freebsdx.Weather); it's read here, in the
// sandbox (report.h). The first place is the one whose weather the desktop shows.

#include "report.h"
#include "shared/protocol.h"
#include "xkit/translator.h"
#include "xkit/clock_text.h"
#include "xkit/local_time.h"
#include "xkit/app_settings.h"
#include "xkit/application.h"
#include "xkit/list_view.h"
#include "xkit/widget.h"
#include "xkit/xbus_client.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace fbx::xkit;
using namespace fbx::shared;

namespace {

using Widgets = std::vector<std::shared_ptr<Widget>>;
constexpr ThemeRole kText = ThemeRole::Text, kDim = ThemeRole::TextSecondary, kCard = ThemeRole::Surface;
// The head is coloured by the sky (night, hot, mild, cold), in either theme; its words are light on it.
constexpr Color kOnSky{0.95f, 0.96f, 1.0f, 1.0f}, kOnSkyDim{0.78f, 0.82f, 0.9f, 1.0f};
constexpr size_t kMostPlaces = 8, kMostSaved = 215;         // (what a setting holds)
constexpr float kSide = 210.0f;

struct Place {
    std::string city;                                       // as it's asked for
    std::optional<weather::Report> report;
    int64_t when = 0;
    bool old = false, asked = false;
};

std::string shown(const std::string& city) { return city == "auto" ? fbx::xkit::tr("Here") : city; }

class Weather {
public:
    std::shared_ptr<Widget> build() {
        field_ = std::make_shared<TextInputWidget>();
        field_->setPlaceholder(fbx::xkit::tr("Add a place"));
        field_->setAccessibilityLabel(fbx::xkit::tr("Add a place"));
        field_->setFontSize(textSize(TextRole::Body));
        field_->setFixedSize((kSide - 24.0f) * textScale(), 36.0f * textScale());
        field_->setPadding(8);
        field_->setCrossAxisAlignment(CrossAxisAlignment::Center);
        field_->setBackgroundColor(ThemeRole::Background);   // a field, set into the side
        field_->setBorderRadius(radius::control);
        field_->setOnSubmit([this](const std::string&) { XApplication::post([this] { add(); }); });
        auto top = std::make_shared<FlexRow>(Widgets{field_});
        top->setPadding(12);

        list_ = std::make_shared<ListViewWidget>();
        list_->setPlain(true);
        list_->setAccessibilityLabel(fbx::xkit::tr("Places"));
        list_->setOnOpen([this](size_t i) { if (i < places_.size()) { at_ = i; show(); } });
        auto scroll = std::make_shared<ScrollViewWidget>(list_);
        scroll->setFlexGrow(1.0f);
        unit_text_ = label("", textSize(TextRole::Body), kText);
        unit_ = std::make_shared<ButtonWidget>(unit_text_, [this] {
            fahrenheit_ = !fahrenheit_;
            AppSettings::save("unit", fahrenheit_ ? "f" : "c");
            show();
        });
        unit_->setPadding(8);
        auto foot = std::make_shared<FlexRow>(Widgets{unit_});
        foot->setPadding(12);
        auto side = std::make_shared<FlexColumn>(Widgets{top, scroll, foot});
        side->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
        side->setBackgroundColor(ThemeRole::Surface);
        side->setFixedSize(kSide * textScale(), 0);

        main_ = std::make_shared<FlexColumn>();
        main_->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
        main_->setPadding(16);
        main_->setGap(12);
        auto all = std::make_shared<ScrollViewWidget>(main_);
        all->setFlexGrow(1.0f);
        status_ = label("", textSize(TextRole::Body), kDim);
        status_->setFlexGrow(1.0f);
        desktop_ = button("Show on the Desktop", [this] { toDesktop(); });
        remove_ = button("Remove", [this] { remove(); });
        make_here_ = button("Make this Here", [this] { makeHere(); });
        guess_here_ = button("Guess Here again", [this] { setHere(std::nan(""), std::nan(""), ""); });
        auto again = button("Refresh", [this] { if (at_ < places_.size()) ask(places_[at_].city, true); });
        footer_ = std::make_shared<FlexRow>();
        footer_->setPadding(8);
        footer_->setGap(8);
        footer_->setCrossAxisAlignment(CrossAxisAlignment::Center);
        footer_->setBackgroundColor(ThemeRole::Surface);
        fill_footer_ = [this, again] {
            footer_->clearChildren();
            footer_->addChild(status_);
            if (at_ > 0 && at_ < places_.size()) { footer_->addChild(desktop_); footer_->addChild(remove_); }
            if (at_ < places_.size() && places_[at_].city != "auto" && places_[at_].report && places_[at_].report->located)
                footer_->addChild(make_here_);
            if (at_ < places_.size() && places_[at_].city == "auto" && here_set_) footer_->addChild(guess_here_);
            footer_->addChild(again);
        };
        auto right = std::make_shared<FlexColumn>(Widgets{all, footer_});
        right->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
        right->setFlexGrow(1.0f);
        auto root = std::make_shared<FlexRow>(Widgets{side, right});
        root->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
        root->setBackgroundColor(ThemeRole::Background);
        places_.push_back({});                              // the desktop's: which, it will say
        show();
        return root;
    }

    void start(XBusClient& bus) {
        XApplication::setTitle(fbx::xkit::tr("Weather"));
        bus.OnBroadcast([this](const XBusMessage& m) {
            if (std::strncmp(m.service_name_, "com.freebsdx.Weather", sizeof(m.service_name_)) == 0 && m.opcode_ == static_cast<uint32_t>(WeatherOpcode::WeatherChanged)) ask("");
        });
        AppSettings::load("unit", [this](const std::string& v) { fahrenheit_ = v == "f"; show(); });
        bus.Call("com.freebsdx.GPS", kGpsGet, {}, [this](const XBusMessage& m) { here_set_ = m.payload_[0] && m.payload_[1] == kGpsManual; show(); });
        AppSettings::load("places", [this](const std::string& v) {
            for (size_t i = 0; i < v.size() && places_.size() < kMostPlaces;) {
                const size_t end = std::min(v.find('|', i), v.size());
                if (end > i && find(v.substr(i, end - i)) == places_.size()) { places_.push_back({v.substr(i, end - i), {}, 0, false, false}); ask(places_.back().city); }
                i = end + 1;
            }
            show();
        });
        XApplication::setOnFrame([this] {
            const auto now = std::time(nullptr);
            if (now / 60 != minute_) { minute_ = now / 60; show(); }
            for (const auto& p : places_) if (p.when && now - p.when > 30 * 60 && now - asked_at_ > 5 * 60) { askAll(); break; }
        });
        ask("");
    }

private:
    template <class C>   // a ThemeRole, or a Color on the sky
    static std::shared_ptr<TextWidget> label(const std::string& s, float size, C c, uint32_t weight = 400) {
        auto t = std::make_shared<TextWidget>(fbx::xkit::tr(s), size);   // (in the desktop's language)
        t->setColor(c);
        t->setFontWeight(weight);
        return t;
    }
    static std::shared_ptr<ButtonWidget> button(const std::string& s, std::function<void()> f) {
        auto b = std::make_shared<ButtonWidget>(std::make_shared<TextWidget>(fbx::xkit::tr(s), textSize(TextRole::Body)), std::move(f));
        b->setPadding(8);
        return b;
    }
    static std::shared_ptr<Widget> gap() { return std::make_shared<Spacer>(1, 1, true); }
    static std::shared_ptr<FlexColumn> card(Widgets in, CrossAxisAlignment a = CrossAxisAlignment::Center) {
        auto c = std::make_shared<FlexColumn>(std::move(in));
        c->setPadding(12);
        c->setGap(5);
        c->setCrossAxisAlignment(a);
        c->setBackgroundColor(kCard);
        c->setBorderRadius(radius::card);
        return c;
    }
    static std::shared_ptr<FlexRow> evenly(Widgets in) {
        for (const auto& w : in) w->setFlexGrow(1.0f);
        auto r = std::make_shared<FlexRow>(std::move(in));
        r->setGap(8);
        r->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
        return r;
    }
    [[nodiscard]] std::string degrees(weather::Degrees d) const { return std::to_string(fahrenheit_ ? d.f : d.c) + "°"; }
    [[nodiscard]] std::string wind(int kph) const { return fahrenheit_ ? std::to_string(static_cast<int>(kph / 1.609 + 0.5)) + " mph" : std::to_string(kph) + " km/h"; }
    [[nodiscard]] std::string wet(double mm) const {
        char s[24];
        if (fahrenheit_) std::snprintf(s, sizeof(s), "%.2f in", mm / 25.4);
        else std::snprintf(s, sizeof(s), mm < 10 ? "%.1f mm" : "%.0f mm", mm);
        return s;
    }

    // ── Places ───────────────────────────────────────────────────────────────

    [[nodiscard]] size_t find(const std::string& city) const {
        size_t i = 0;
        while (i < places_.size() && places_[i].city != city) ++i;
        return i;
    }
    // "" is the desktop's. `then`: what to do with the answer instead.
    void ask(const std::string& city, bool fresh = false, std::function<void(Place)> then = {}) {
        auto* bus = XApplication::getBus();
        if (!bus) return;
        asked_at_ = std::time(nullptr);
        WeatherReportRequest req{};
        req.fresh_ = fresh ? 1 : 0;
        std::memcpy(req.city_, city.data(), std::min(city.size(), sizeof(req.city_) - 1));
        if (fresh) say("Asking again…");
        bus->Call("com.freebsdx.Weather", static_cast<uint32_t>(WeatherOpcode::Report), {reinterpret_cast<const uint8_t*>(&req), sizeof(req)},
                  [this, city, then = std::move(then)](const XBusMessage& m) {
                      WeatherReportReply r{};
                      std::memcpy(&r, m.payload_, sizeof(r));
                      r.city_[sizeof(r.city_) - 1] = '\0';
                      const auto fd = XApplication::getBus()->takeIncomingFd();
                      Place p{r.city_, {}, r.when_, r.old_ != 0, true};
                      struct stat st{};
                      if (r.when_ && fd.isValid() && ::fstat(fd.get(), &st) == 0 && st.st_size > 0 && st.st_size <= (1 << 20)) {
                          std::string json(static_cast<size_t>(st.st_size), '\0');
                          if (::pread(fd.get(), json.data(), json.size(), 0) == st.st_size) p.report = weather::read(json, r.when_);
                      }
                      if (then) { then(std::move(p)); return; }
                      const size_t i = city.empty() ? 0 : find(city);
                      if (i >= places_.size()) return;
                      if (i == 0)                            // (the desktop's, and one of the others too: once is enough)
                          for (size_t k = 1; k < places_.size(); ++k)
                              if (places_[k].city == p.city) { places_.erase(places_.begin() + static_cast<long>(k)); if (at_ >= k) at_ = at_ == k ? 0 : at_ - 1; save(); break; }
                      if (!p.report && places_[i].report && (i || p.city.empty() || p.city == places_[0].city)) {   // (not when the desktop has gone to another place)
                          places_[i].old = true; show(); return; }
                      places_[i] = std::move(p);
                      show();
                  });
    }
    // Here is where this computer is said to be: a place's position (from its report), or
    // forgotten (two NaNs), and wttr.in guesses it again from the connection.
    static constexpr uint32_t kGpsGet = 0x03, kGpsSet = 0x04;
    static constexpr uint8_t kGpsManual = 2;
    void makeHere() {
        if (at_ >= places_.size() || !places_[at_].report || !places_[at_].report->located) return;
        setHere(places_[at_].report->lat, places_[at_].report->lon, places_[at_].city);
    }
    void setHere(double lat, double lon, const std::string& name) {
        uint8_t at[16];
        std::memcpy(at, &lat, 8);
        std::memcpy(at + 8, &lon, 8);
        XApplication::getBus()->Call("com.freebsdx.GPS", kGpsSet, {at, sizeof at}, [this, name](const XBusMessage& m) {
            const bool set = m.payload_[0] && m.payload_[1] == kGpsManual;
            if (!name.empty() && !set) { note("Here couldn't be changed."); return; }
            here_set_ = set;
            for (auto& p : places_)
                if (p.city == "auto") p.report.reset();
            askAll();
            show();
            note(name.empty() ? fbx::xkit::tr("Here is guessed from the connection again.") : fbx::xkit::trf("Here is “{0}” now.", {name}));
        });
    }
    void askAll() {
        ask("");
        for (size_t i = 1; i < places_.size(); ++i) ask(places_[i].city);
    }
    [[nodiscard]] std::string saved() const {
        std::string s;
        for (size_t i = 1; i < places_.size(); ++i) s += (s.empty() ? "" : "|") + places_[i].city;
        return s;
    }
    void save() const { AppSettings::save("places", saved()); }

    void add() {
        const std::string city = field_->text();
        if (city.find_first_not_of(' ') == std::string::npos) return;
        if (places_.size() >= kMostPlaces || saved().size() + city.size() + 1 > kMostSaved) { say("There's no room for more places. Remove one first."); return; }
        looking_ = city;
        said("");
        ask(city, false, [this, city](Place p) {
            if (looking_ == city) looking_.clear();
            if (!p.report) { say(fbx::xkit::trf("There's no weather for “{0}”. Is it spelled right, and is there a connection?", {city})); return; }
            if (const size_t i = find(p.city); i < places_.size()) at_ = i;
            else { places_.push_back(std::move(p)); at_ = places_.size() - 1; save(); }
            field_->setText("");
            show();
        });
    }
    void remove() {
        if (at_ == 0 || at_ >= places_.size()) return;
        places_.erase(places_.begin() + static_cast<long>(at_));
        at_ = std::min(at_, places_.size() - 1);
        save();
        show();
    }
    void toDesktop() {
        if (at_ == 0 || at_ >= places_.size()) return;
        WeatherSetLocationRequest req{};
        std::strncpy(req.city_, places_[at_].city.c_str(), sizeof(req.city_) - 1);
        XApplication::getBus()->Call("com.freebsdx.Weather", static_cast<uint32_t>(WeatherOpcode::SetLocation), {reinterpret_cast<const uint8_t*>(&req), sizeof(req)}, nullptr);
        std::swap(places_[0], places_[at_]);
        at_ = 0;
        save();
        show();
        say(fbx::xkit::trf("The desktop shows the weather of “{0}” now.", {shown(places_[0].city)}));
    }

    // ── The window ───────────────────────────────────────────────────────────

    void say(const std::string& s) { status_->setText(fbx::xkit::tr(s)); XApplication::requestFrame(); }

    // Of what's shown; while a place is being looked for, that's what is said.
    void said(const std::string& s) {
        if (std::time(nullptr) < kept_until_) return;       // (a note just said stays a while)
        say(looking_.empty() ? s : fbx::xkit::trf("Looking for “{0}”…", {looking_}));
    }
    void note(const std::string& s) { kept_until_ = std::time(nullptr) + 5; say(s); }

    void show() {
        const auto now = static_cast<int64_t>(std::time(nullptr));
        unit_text_->setText(fbx::xkit::tr(fahrenheit_ ? "In °F" : "In °C"));
        unit_->setAccessibilityLabel(fbx::xkit::tr(fahrenheit_ ? "Show degrees Celsius" : "Show degrees Fahrenheit"));
        std::vector<ListRow> rows;
        for (const auto& p : places_) rows.push_back({p.city.empty() ? "…" : shown(p.city), ListRow::Icon::None, p.report ? degrees(p.report->temp) : "", false});
        list_->setRows(std::move(rows));
        at_ = std::min(at_, places_.size() - 1);
        list_->setCurrent(at_);
        fill_footer_();
        main_->clearChildren();
        const Place& p = places_[at_];
        if (!p.report) {
            main_->addChild(label(p.asked ? fbx::xkit::trf("There's no weather for “{0}” yet.", {shown(p.city)}) : "Asking…", textSize(TextRole::Subtitle), kText));
            if (p.asked) main_->addChild(label("It comes over the network. “Refresh” tries again.", textSize(TextRole::Body), kDim));
            said("");
            return;
        }
        const weather::Report& r = *p.report;
        const bool dark = weather::dark(r, now);
        const auto days = weather::daysFrom(r, now);
        const bool over = now - p.when > 6 * 3600;           // (what was "now" isn't any more)

        auto big = std::make_shared<FlexColumn>(Widgets{label(shown(p.city), textSize(TextRole::LargeTitle), kOnSky, 600), label(r.near, textSize(TextRole::Body), kOnSkyDim),
                                                        label(over ? fbx::xkit::trf("At {0}", {stamp(p.when)}) : described(r.code, r.text), textSize(TextRole::Subtitle), kOnSky)});
        big->setGap(4);
        auto temps = std::make_shared<FlexColumn>(Widgets{label(degrees(r.temp), textSize(TextRole::Hero), kOnSky, 300), label(fbx::xkit::trf("Feels like {0}", {degrees(r.feels)}), textSize(TextRole::Body), kOnSkyDim)});
        temps->setCrossAxisAlignment(CrossAxisAlignment::End);
        auto head = std::make_shared<FlexRow>(Widgets{big, gap(), label(weather::icon(r.code, dark), textSize(TextRole::Hero), kOnSky), temps});
        head->setGap(16);
        head->setPadding(18);
        head->setCrossAxisAlignment(CrossAxisAlignment::Center);
        head->setBorderRadius(radius::card);
        head->setKeepColors(true);                           // (the sky's, in either theme)
        head->setBackgroundColor(dark ? Color{0.12f, 0.15f, 0.3f, 1.0f} : r.temp.c >= 28 ? Color{0.5f, 0.27f, 0.12f, 1.0f} : r.temp.c >= 15 ? Color{0.17f, 0.36f, 0.56f, 1.0f} : Color{0.16f, 0.3f, 0.46f, 1.0f});
        main_->addChild(head);

        auto fact = [&](const std::string& what, const std::string& is) { return card({label(is, textSize(TextRole::Subtitle), kText, 600), label(what, textSize(TextRole::Caption), kDim)}); };
        const weather::Day* today = days.empty() ? nullptr : &days.front();
        Widgets facts{fact(r.wind_from.empty() ? fbx::xkit::tr("Wind") : fbx::xkit::trf("Wind, {0}", {r.wind_from}), wind(r.wind_kph)), fact("Humidity", std::to_string(r.humidity) + "%")};
        if (today) {
            facts.insert(facts.begin(), fact("Rain", std::to_string(today->rain) + "%"));
            facts.push_back(fact("Sunrise", asSet(today->sunrise)));
            facts.push_back(fact("Sunset", asSet(today->sunset)));
        }
        facts.push_back(fact("UV index", std::to_string(r.uv)));
        main_->addChild(evenly(std::move(facts)));

        if (const auto hours = weather::next(r, now, 8); !hours.empty()) {
            main_->addChild(label("Next hours", textSize(TextRole::Body), kDim, 600));
            Widgets in;
            for (const auto& h : hours) {
                const auto day = std::find_if(r.days.begin(), r.days.end(), [&](const weather::Day& d) { return h.at >= d.at && h.at < d.at + 86400; });
                const std::string t = weather::clock(h.at);
                const bool night = day != r.days.end() && !day->sunrise.empty() && !day->sunset.empty() && (t < day->sunrise || t >= day->sunset);
                in.push_back(card({label(t == "00:00" ? weather::weekday(h.at).substr(0, 3) : asSet(t), textSize(TextRole::Caption), kDim), label(weather::icon(h.code, night), textSize(TextRole::Title), kText),
                                   label(degrees(h.temp), textSize(TextRole::Subtitle), kText, 600), label(std::to_string(h.rain) + "%", textSize(TextRole::Caption), h.rain >= 30 ? ThemeRole::AccentText : kDim),
                                   label(wind(h.wind_kph), textSize(TextRole::Caption), kDim)}));
            }
            main_->addChild(evenly(std::move(in)));
        }
        if (!days.empty()) {
            main_->addChild(label("Days", textSize(TextRole::Body), kDim, 600));
            Widgets in;
            for (const auto& d : days) {
                const bool is_today = now + r.offset >= d.at;
                auto cell = [](const std::shared_ptr<Widget>& w, float width) { auto b = std::make_shared<FlexRow>(Widgets{w}); b->setFixedSize(width * textScale(), 0); return b; };
                auto row = std::make_shared<FlexRow>(Widgets{cell(label(is_today ? "Today" : weather::weekday(d.at), textSize(TextRole::Subtitle), kText, 600), 100), cell(label(weather::icon(d.code, false), textSize(TextRole::Title), kText), 34),
                                                             label(described(d.code, d.text), textSize(TextRole::Body), kDim), gap(), cell(label(std::to_string(d.rain) + "%  " + (d.mm > 0 ? wet(d.mm) : ""), textSize(TextRole::Body), d.rain >= 30 ? ThemeRole::AccentText : kDim), 96),
                                                             cell(label(wind(d.wind_kph), textSize(TextRole::Body), kDim), 64), cell(label(degrees(d.high), textSize(TextRole::Subtitle), kText, 600), 34), cell(label(degrees(d.low), textSize(TextRole::Subtitle), kDim), 34)});
                row->setPadding(12);
                row->setGap(8);
                row->setCrossAxisAlignment(CrossAxisAlignment::Center);
                row->setBackgroundColor(kCard);
                row->setBorderRadius(radius::card);
                in.push_back(row);
            }
            auto col = std::make_shared<FlexColumn>(std::move(in));
            col->setGap(6);
            col->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
            main_->addChild(col);
        } else {
            main_->addChild(label("The days it told about are over.", textSize(TextRole::Body), kDim));
        }
        said(fbx::xkit::trf(p.old ? "No connection. This is from {0}" : "From wttr.in, {0}", {stamp(p.when)}));
    }

    // "21:40", or with its day if that isn't today.
    // The sky in the desktop's language, by wttr.in's (WWO) code; its own words otherwise.
    static std::string described(int code, const std::string& english) {
        if (!fbx::xkit::korean()) return english;
        static const std::pair<int, const char*> kKo[] = {
            {113, "맑음"}, {116, "구름 조금"}, {119, "흐림"}, {122, "매우 흐림"}, {143, "옅은 안개"}, {176, "곳에 따라 비"},
            {179, "곳에 따라 눈"}, {182, "곳에 따라 진눈깨비"}, {185, "곳에 따라 어는 이슬비"}, {200, "곳에 따라 뇌우"}, {227, "날림눈"},
            {230, "눈보라"}, {248, "안개"}, {260, "어는 안개"}, {263, "곳에 따라 약한 이슬비"}, {266, "약한 이슬비"}, {281, "어는 이슬비"},
            {284, "강한 어는 이슬비"}, {293, "곳에 따라 약한 비"}, {296, "약한 비"}, {299, "때때로 비"}, {302, "비"}, {305, "때때로 강한 비"},
            {308, "강한 비"}, {311, "약한 어는 비"}, {314, "어는 비"}, {317, "약한 진눈깨비"}, {320, "진눈깨비"}, {323, "곳에 따라 약한 눈"},
            {326, "약한 눈"}, {329, "곳에 따라 눈"}, {332, "눈"}, {335, "곳에 따라 많은 눈"}, {338, "많은 눈"}, {350, "싸락눈"},
            {353, "약한 소나기"}, {356, "소나기"}, {359, "폭우"}, {362, "약한 진눈깨비 소나기"}, {365, "진눈깨비 소나기"},
            {368, "약한 눈 소나기"}, {371, "눈 소나기"}, {374, "약한 우박"}, {377, "우박"}, {386, "곳에 따라 천둥을 동반한 약한 비"},
            {389, "천둥을 동반한 비"}, {392, "곳에 따라 천둥을 동반한 약한 눈"}, {395, "천둥을 동반한 눈"}};
        for (const auto& [c, ko] : kKo) if (c == code) return ko;
        return english;
    }
    // "18:05" by the user's choice of hours.
    static std::string asSet(const std::string& t) {
        const auto m = fbx::xkit::clockFrom(t);
        return m ? fbx::xkit::clockText(*m, XApplication::hour12()) : "—";
    }
    static std::string stamp(int64_t when) {
        const std::time_t t = when, now = std::time(nullptr);
        std::tm a{}, b{};
        char s[40] = "";
        if (!::localtime_r(&t, &a) || !::localtime_r(&now, &b)) return s;
        const bool today = a.tm_yday == b.tm_yday && a.tm_year == b.tm_year;
        if (fbx::xkit::korean()) return fbx::xkit::localTime(a, "", today ? fbx::xkit::kClock : fbx::xkit::kWeekday | fbx::xkit::kClock, XApplication::hour12());
        if (!today) std::strftime(s, sizeof(s), "%A, ", &a);
        return s + fbx::xkit::clockText(a.tm_hour * 60 + a.tm_min, XApplication::hour12());
    }

    std::vector<Place> places_;
    size_t at_ = 0;
    bool fahrenheit_ = false;
    int64_t minute_ = 0, asked_at_ = 0;
    std::function<void()> fill_footer_;
    std::shared_ptr<TextInputWidget> field_;
    std::shared_ptr<ListViewWidget> list_;
    std::shared_ptr<FlexColumn> main_;
    std::shared_ptr<FlexRow> footer_;
    std::shared_ptr<TextWidget> status_, unit_text_;
    std::string looking_;                                    // a place asked for with “Add”, until it's answered
    std::shared_ptr<ButtonWidget> unit_, desktop_, remove_, make_here_, guess_here_;
    bool here_set_ = false;
    int64_t kept_until_ = 0;                                // (note's)                                 // (Here is a place the person chose)
};

}  // namespace

int main() {
    ::tzset();                                              // (before the sandbox)
    Weather app;
    const auto root = app.build();
    return XApplication::Run(root, "/tmp/freebsdx.sock", false, false, [&app](XBusClient& bus) { app.start(bus); });
}
