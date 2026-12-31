#include "IntelPage.hpp"
#include "../Learned.hpp"
#include "../Project.hpp"
#include "../core/Knowledge.hpp"
#include "Look.hpp"
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/binding/LocalLevelManager.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/Toggler.hpp>

using namespace geode::prelude;

namespace {
// Only a scrambled form of the password is kept. It keeps people out of the page, not out of the code.
constexpr char kSalt[] = "48f266ec77bffdda912e6306";
constexpr char kLock[] = "3be2c72060c0ba8e2f8cf087dcc06d9b62885fef95a8e86b0cd3c61472cd4d23";
constexpr int kRounds = 60000;
bool s_open = false;
int s_wrong = 0;
std::chrono::steady_clock::time_point s_until;

// Levels picked as examples of good gameplay.
struct Starter { int id; float at; };
constexpr Starter kStarters[] = {{123680258, 1.f}, {127323087, 1.f}, {119544028, 1.f}, {119550490, 1.f}, {126242564, 1.f}, {142896409, 1.f}};

std::string clock(float seconds) { return fmt::format("{}:{:02}", int(seconds) / 60, int(seconds) % 60); }

CCNode* cardAt(CCNode* on, CCRect r) {
    auto bg = NineSlice::create("square02b_001.png");
    bg->setColor({120, 30, 104});
    bg->setOpacity(95);
    bg->setScale(.4f);
    bg->setContentSize(r.size / .4f);
    bg->setPosition(r.origin + r.size / 2);
    on->addChild(bg);
    return bg;
}

class LockPopup : public Popup {
public:
    static void open(std::function<void()> done) {
        auto ret = new LockPopup();
        if (!ret->init(std::move(done))) { delete ret; return; }
        ret->autorelease();
        ret->show();
    }
private:
    std::function<void()> m_done;
    TextInput* m_word = nullptr;
    CCLabelBMFont* m_note = nullptr;

    bool init(std::function<void()> done) {
        if (!Popup::init(250, 132, "panel.png"_spr)) return false;
        m_done = std::move(done);
        auto title = look::label("Administrator", .5f, look::pink);
        title->setPosition({125, 110});
        m_mainLayer->addChild(title);
        m_word = TextInput::create(180, "Password");
        m_word->setPasswordMode(true);
        m_word->setMaxCharCount(64);
        m_word->setPosition({125, 76});
        m_word->setEnterCallback([this](std::string const&) { this->check(); });
        m_mainLayer->addChild(m_word);
        m_note = look::label("", .28f, look::soft);
        m_note->setPosition({125, 52});
        m_mainLayer->addChild(m_note);
        auto go = Button::createWithNode(look::face("Unlock", {92, 26}, true), [this](auto*) { this->check(); });
        go->setPosition({125, 28});
        m_mainLayer->addChild(go);
        return true;
    }
    void check() {
        auto const now = std::chrono::steady_clock::now();
        if (now < s_until) {
            auto left = std::chrono::duration_cast<std::chrono::seconds>(s_until - now).count() + 1;
            return m_note->setString(fmt::format("Too many tries. Wait {} seconds.", left).c_str());
        }
        if (love::scramble(kSalt, m_word->getString(), kRounds) != kLock) {
            if (++s_wrong >= 5) { s_wrong = 0; s_until = now + std::chrono::seconds(60); }
            m_word->setString("");
            return m_note->setString("Wrong password");
        }
        s_open = true;
        s_wrong = 0;
        auto done = m_done;
        this->onClose(nullptr);
        done();
    }
};

// The levels already on this computer.
class SavedPicker : public Popup {
public:
    static void open() {
        auto ret = new SavedPicker();
        if (!ret->init()) { delete ret; return; }
        ret->autorelease();
        ret->show();
    }
private:
    ScrollLayer* m_list = nullptr;
    TextInput* m_find = nullptr;
    CCLabelBMFont* m_note = nullptr;
    std::vector<Ref<GJGameLevel>> m_levels;

    bool init() {
        if (!Popup::init(330, 252, "panel.png"_spr)) return false;
        auto title = look::label("Learn from a saved level", .45f, look::pink);
        title->setPosition({165, 232});
        m_mainLayer->addChild(title);
        auto take = [&](CCArray* from) {
            if (from) for (auto level : CCArrayExt<GJGameLevel*>(from)) if (level && !std::string(level->m_levelString).empty()) m_levels.push_back(level);
        };
        take(GameLevelManager::get()->getSavedLevels(false, 0));
        take(LocalLevelManager::get()->m_localLevels);
        m_find = TextInput::create(260, "Search by name, creator or ID");
        m_find->setScale(.8f);
        m_find->setPosition({165, 206});
        m_find->setCallback([this](std::string const&) { this->fill(); });
        m_mainLayer->addChild(m_find);
        cardAt(m_mainLayer, {{16, 30}, {298, 158}});
        m_list = ScrollLayer::create(CCSize{290, 150});
        m_list->setPosition({20, 34});
        m_mainLayer->addChild(m_list);
        m_note = look::label("", .26f, look::soft);
        m_note->setPosition({165, 18});
        m_mainLayer->addChild(m_note);
        this->fill();
        return true;
    }
    void fill() {
        constexpr size_t most = 80;
        std::string const want = utils::string::toLower(m_find->getString());
        std::vector<GJGameLevel*> hits;
        size_t all = 0;
        for (auto& level : m_levels) {
            auto const text = utils::string::toLower(fmt::format("{} {} {}", std::string(level->m_levelName), std::string(level->m_creatorName), level->m_levelID.value()));
            if (text.find(want) == std::string::npos) continue;
            if (++all <= most) hits.push_back(level);
        }
        auto content = m_list->m_contentLayer;
        content->removeAllChildren();
        float const high = std::max(150.f, float(hits.size()) * 24);
        content->setContentSize({290, high});
        float y = high - 12;
        for (auto level : hits) {
            auto name = look::label(level->m_levelName, .32f);
            name->setAnchorPoint({0, .5f});
            name->limitLabelWidth(130, .32f, .1f);
            name->setPosition({6, y});
            content->addChild(name);
            auto by = look::label(level->m_levelType == GJLevelType::Editor ? "yours" : std::string(level->m_creatorName), .24f, look::soft);
            by->setAnchorPoint({0, .5f});
            by->limitLabelWidth(80, .24f, .1f);
            by->setPosition({144, y});
            content->addChild(by);
            auto add = Button::createWithNode(look::face("Learn", {48, 18}, false), [this, level = Ref(level)](auto*) {
                m_note->setString("Reading...");
                learned::study(level, [self = WeakRef<SavedPicker>(this), name = std::string(level->m_levelName)](std::string error) {
                    if (auto f = learned::Fetcher::get().changed) f();
                    if (auto me = self.lock()) { me->m_note->setString((error.empty() ? "Learned from " + name : error).c_str()); me->m_note->limitLabelWidth(290, .26f, .1f); }
                });
            });
            add->setPosition({260, y});
            content->addChild(add);
            y -= 24;
        }
        m_list->scrollToTop();
        m_note->setString(all == 0 ? "Nothing here. Levels have to be downloaded first."
            : all > most ? fmt::format("{} levels, showing the first {}. Search to narrow it down.", all, most).c_str() : fmt::format("{} levels", all).c_str());
    }
};
}

void IntelPage::open(LevelEditorLayer* editor) {
    if (s_open) return show(editor);
    LockPopup::open([editor] { show(editor); });
}
void IntelPage::show(LevelEditorLayer* editor) {
    auto ret = new IntelPage();
    if (!ret->init(editor)) { delete ret; return; }
    ret->autorelease();
    static_cast<Popup*>(ret)->show();
}
IntelPage::~IntelPage() { learned::Fetcher::get().changed = nullptr; }

Button* IntelPage::button(std::string const& text, CCPoint at, CCSize size, bool primary, std::function<void()> action) {
    auto b = Button::createWithNode(look::face(text, size, primary), [action = std::move(action)](auto*) { action(); });
    b->setPosition(at);
    m_mainLayer->addChild(b);
    return b;
}

bool IntelPage::init(LevelEditorLayer* editor) {
    if (!Popup::init(430, 276, "panel.png"_spr)) return false;
    m_editor = editor;
    auto title = look::label("Intelligence", .55f, look::pink);
    title->setPosition({215, 257});
    m_mainLayer->addChild(title);

    cardAt(m_mainLayer, {{14, 66}, {200, 176}});
    m_count = look::label("", .32f, look::pink);
    m_count->setAnchorPoint({0, .5f});
    m_count->setPosition({22, 231});
    m_mainLayer->addChild(m_count);
    m_list = ScrollLayer::create(CCSize{192, 150});
    m_list->setPosition({18, 70});
    m_mainLayer->addChild(m_list);

    cardAt(m_mainLayer, {{222, 66}, {194, 176}});
    m_tierName = look::label("", .34f, look::pink);
    m_tierName->setPosition({319, 230});
    m_mainLayer->addChild(m_tierName);
    auto const& tiers = love::knowledge().tiers;
    for (size_t i = 0; i < tiers.size(); ++i)
        if (std::abs(tiers[i].at - Project::get().cfg.difficulty) < std::abs(tiers[m_tier].at - Project::get().cfg.difficulty)) m_tier = i;
    this->button("<", {236, 230}, {18, 18}, false, [this] { if (m_tier > 0) { --m_tier; this->findings(); } });
    this->button(">", {402, 230}, {18, 18}, false, [this] { if (m_tier + 1 < love::knowledge().tiers.size()) { ++m_tier; this->findings(); } });
    m_facts = CCNode::create();
    m_mainLayer->addChild(m_facts);

    m_id = TextInput::create(116, "Level ID");
    m_id->setCommonFilter(CommonFilter::Uint);
    m_id->setMaxCharCount(10);
    m_id->setScale(.8f);
    m_id->setPosition({64, 50});
    m_mainLayer->addChild(m_id);
    this->button("Add", {137, 50}, {46, 22}, true, [this] { this->addByID(); });
    this->button("Get the top extremes", {235, 50}, {138, 22}, true, [this] { this->starters(); });
    this->button("Saved levels", {360, 50}, {100, 22}, false, [this] { this->saved(); });
    this->button("This level", {80, 22}, {100, 22}, false, [this] { this->thisLevel(); });
    this->button("Import .gmd", {215, 22}, {110, 22}, false, [this] { this->importFile(); });
    this->button("Open its folder", {350, 22}, {110, 22}, false, [] { file::openFolder(Mod::get()->getSaveDir()); });

    learned::Fetcher::get().changed = [this] { this->list(); this->findings(); };
    this->list();
    this->findings();
    return true;
}

void IntelPage::say(std::string const& text, bool good) {
    Notification::create(text, good ? NotificationIcon::Success : NotificationIcon::Error, 3.f)->show();
}

void IntelPage::row(love::Reference const& r, float y) {
    auto content = m_list->m_contentLayer;
    // Rebuilding the list from inside one of its own buttons would delete that button mid-click.
    auto later = [self = WeakRef<IntelPage>(this)](bool rows) {
        queueInMainThread([self, rows] { if (auto me = self.lock()) { if (rows) me->list(); me->findings(); } });
    };
    auto on = Toggler::createWithStandardSprites(.38f, [id = r.id, later](auto*, bool now) {
        if (auto r = love::library().find(id)) r->on = now;
        learned::save();
        later(false);
    });
    on->toggle(r.on);
    on->setPosition({11, y});
    content->addChild(on);
    auto name = look::label(r.name, .32f);
    name->setAnchorPoint({0, .5f});
    name->limitLabelWidth(104, .32f, .1f);
    name->setPosition({24, y + 5});
    content->addChild(name);
    auto more = look::label(fmt::format("{}, {} parts, {} objects", clock(r.seconds), r.sections, r.objects), .2f, look::soft);
    more->setAnchorPoint({0, .5f});
    more->limitLabelWidth(104, .2f, .1f);
    more->setPosition({24, y - 6});
    content->addChild(more);
    // Tapping the difficulty moves it to the next one.
    auto tier = Button::createWithNode(look::face(love::knowledge().at(r.at).name, {44, 16}, false), [id = r.id, later](auto*) {
        auto const& tiers = love::knowledge().tiers;
        if (auto r = love::library().find(id)) {
            auto it = std::find_if(tiers.begin(), tiers.end(), [&](auto const& t) { return t.at > r->at + .01f; });
            r->at = it == tiers.end() ? tiers.front().at : it->at;
        }
        learned::save();
        later(true);
    });
    tier->setPosition({153, y});
    content->addChild(tier);
    auto gone = Button::createWithNode(look::face("x", {14, 16}, false), [id = r.id, name = r.name, later](auto*) {
        createQuickPopup("Forget level", fmt::format("Stop learning from <cp>{}</c>? The level itself stays.", name), "Cancel", "Forget", [id, later](auto*, bool yes) {
            if (!yes) return;
            love::library().remove(id);
            learned::save();
            later(true);
        });
    });
    gone->setPosition({184, y});
    content->addChild(gone);
}

void IntelPage::list() {
    auto const& all = love::library().all();
    size_t const left = learned::Fetcher::get().left();
    m_count->setString((left ? fmt::format("{} levels, {} still coming", all.size(), left) : fmt::format("{} levels learned", all.size())).c_str());
    float const from = m_list->getScrollFromTop();
    m_list->m_contentLayer->removeAllChildren();
    float const high = std::max(150.f, float(all.size()) * 28);
    m_list->m_contentLayer->setContentSize({192, high});
    float y = high - 14;
    for (auto const& r : all) { this->row(r, y); y -= 28; }
    if (from > 0) m_list->scrollToFromTop(std::min(from, high - 150)); else m_list->scrollToTop();
}

void IntelPage::findings() {
    m_facts->removeAllChildren();
    auto const& tier = love::knowledge().tiers[m_tier];
    m_tierName->setString(("At " + tier.name).c_str());
    m_tierName->limitLabelWidth(130, .34f, .1f);
    auto const style = love::library().style(tier.at);
    float y = 210;
    auto line = [&](std::string const& text, cocos2d::ccColor3B color = look::white) {
        auto l = look::label(text, .28f, color);
        l->setAnchorPoint({0, .5f});
        l->limitLabelWidth(178, .28f, .1f);
        l->setPosition({230, y});
        m_facts->addChild(l);
        y -= 15;
    };
    if (style.trust <= 0) {
        line("No levels near this difficulty yet.", look::soft);
        line("The built-in rules are used.", look::soft);
        return;
    }
    // One bar, split by how much time goes to each gamemode.
    float x = 230;
    std::vector<std::pair<float, int>> modes;
    for (int m = 1; m < love::kModes; ++m) {
        float const w = 178 * style.modes[size_t(m)];
        if (w > .5f) {
            auto c = look::modeColor(love::Mode(m));
            auto part = CCLayerColor::create({c.r, c.g, c.b, 255}, w, 10);
            part->setPosition({x, y - 5});
            m_facts->addChild(part);
            x += w;
            modes.push_back({style.modes[size_t(m)], m});
        }
    }
    std::sort(modes.rbegin(), modes.rend());
    y -= 14;
    for (size_t i = 0; i < std::min<size_t>(modes.size(), 6); ++i) {
        auto l = look::label(fmt::format("{} {:.0f}%", look::modeName(love::Mode(modes[i].second)), modes[i].first * 100), .25f, look::modeColor(love::Mode(modes[i].second)));
        l->setAnchorPoint({0, .5f});
        l->setPosition({230 + float(i % 3) * 60, y});
        m_facts->addChild(l);
        if (i % 3 == 2 && i + 1 < std::min<size_t>(modes.size(), 6)) y -= 11;
    }
    y -= 17;
    line(fmt::format("A gamemode lasts about {:.1f} s", style.sectionSeconds));

    std::array<float, love::kOrbKinds> orbs{};
    float sum = 0;
    for (size_t m = 1; m < love::kModes; ++m) for (size_t o = 0; o < orbs.size(); ++o) { orbs[o] += style.orbs[m][o] * style.modes[m]; sum += style.orbs[m][o] * style.modes[m]; }
    constexpr char const* kinds[] = {"yellow", "pink", "red", "blue", "green", "black", "dash"};
    auto best = [&](auto const& from, float total, auto&& name) {
        std::vector<std::pair<float, size_t>> v;
        for (size_t i = 0; i < from.size(); ++i) if (from[i] > .02f * total) v.push_back({from[i] / total, i});
        std::sort(v.rbegin(), v.rend());
        std::string text;
        for (size_t i = 0; i < std::min<size_t>(v.size(), 3); ++i) text += fmt::format("{}{} {:.0f}%", i ? ", " : "", name(v[i].second), v[i].first * 100);
        return text;
    };
    if (sum > 0) line("Orbs: " + best(orbs, sum, [&](size_t i) { return kinds[i]; }));
    constexpr char const* speeds[] = {"0.5x", "1x", "2x", "3x", "4x"};
    line("Speed: " + best(style.speeds, 1.f, [&](size_t i) { return speeds[i]; }));
    line(fmt::format("Mini {:.0f}% of the time", style.mini * 100));
    line(fmt::format("{:.1f} gravity portals every 10 s", style.gravityPerSecond * 10));
    line(tier.measured ? fmt::format("Clicks: about {:.0f} ms, counted in real levels", tier.typical * 1000 / 240) : fmt::format("Clicks: about {:.0f} ms, a guess", tier.typical * 1000 / 240));
    line(fmt::format("{} level{} decide{} {:.0f}% of it", style.levels, style.levels == 1 ? "" : "s", style.levels == 1 ? "s" : "", style.trust * 100), look::pink);
}

void IntelPage::addByID() {
    auto id = numFromString<int>(m_id->getString());
    if (!id || id.unwrap() <= 0) return this->say("Type a level ID first", false);
    m_id->setString("");
    learned::Fetcher::get().add(id.unwrap(), -1);
    this->list();
}
void IntelPage::starters() {
    int fresh = 0;
    for (auto const& s : kStarters) if (!love::library().find(fmt::format("gd-{}", s.id))) { learned::Fetcher::get().add(s.id, s.at); ++fresh; }
    if (!fresh) this->say("You already have all of them", true);
    this->list();
}
void IntelPage::saved() { SavedPicker::open(); }

void IntelPage::thisLevel() {
    love::Reference r;
    r.name = m_editor->m_level->m_levelName;
    r.id = "own-" + r.name;
    r.source = "made on this computer";
    r.at = float(love::knowledge().tiers[m_tier].at);
    learned::study(std::string(m_editor->getLevelString()), r, [self = WeakRef<IntelPage>(this), name = r.name](std::string error) {
        if (auto me = self.lock()) { me->say(error.empty() ? "Learned from " + name : error, error.empty()); me->list(); me->findings(); }
    });
}

void IntelPage::importFile() {
    file::FilePickOptions options;
    options.filters.push_back({"Geometry Dash levels", {"*.gmd"}});
    m_pick.spawn(file::pickMany(std::move(options)), [this](file::PickManyResult result) {
        if (result.isErr()) return this->say("Import failed", false);
        for (auto const& path : result.unwrap()) {
            auto data = file::readString(path);
            if (!data) { this->say("That file can't be read", false); continue; }
            learned::studyFile(data.unwrap(), float(love::knowledge().tiers[m_tier].at), [self = WeakRef<IntelPage>(this)](std::string error) {
                if (auto me = self.lock()) { me->say(error.empty() ? "Learned from the file" : error, error.empty()); me->list(); me->findings(); }
            });
        }
    });
}
