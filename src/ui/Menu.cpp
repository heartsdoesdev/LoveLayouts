#include "Menu.hpp"
#include "../Project.hpp"
#include "../Runner.hpp"
#include "../core/Knowledge.hpp"
#include "IntelPage.hpp"
#include "Look.hpp"
#include "TapScreen.hpp"
#include <Geode/binding/StartPosObject.hpp>

using namespace geode::prelude;

static void info(char const* title, std::string const& text) { FLAlertLayer::create(title, text, "OK")->show(); }

// A newer export from LoveLayouts Intelligence can be dropped into the mod's config folder.
static void loadKnowledge() {
    static bool done = false;
    if (std::exchange(done, true)) return;
    auto text = geode::utils::file::readString(Mod::get()->getConfigDir() / "knowledge.txt");
    if (!text) return;
    if (love::useKnowledge(text.unwrap())) log::info("using knowledge.txt from the config folder");
    else log::warn("knowledge.txt in the config folder can't be read, using the built-in one");
}

void LoveMenu::open(LevelEditorLayer* editor) {
    loadKnowledge();
    auto ret = new LoveMenu();
    if (!ret->init(editor)) { delete ret; return; }
    ret->autorelease();
    ret->show();
}

Button* LoveMenu::button(std::string const& text, CCPoint at, CCSize size, bool primary, std::function<void()> action) {
    auto b = Button::createWithNode(look::face(text, size, primary), [action = std::move(action)](auto*) { action(); });
    b->setPosition(at);
    m_mainLayer->addChild(b);
    return b;
}

TextInput* LoveMenu::field(char const* name, CCPoint at, std::function<void(double)> set) {
    auto l = look::label(name, .3f, look::soft);
    l->setAnchorPoint({0, .5f});
    l->setPosition(at);
    m_mainLayer->addChild(l);
    auto in = TextInput::create(74, "0");
    in->setCommonFilter(CommonFilter::Float);
    in->setScale(.7f);
    in->setPosition(at + CCPoint{88, 0});
    in->setCallback([this, set = std::move(set)](std::string const& s) {
        if (m_filling) return;
        if (auto v = numFromString<double>(s)) set(v.unwrap());
    });
    m_mainLayer->addChild(in);
    return in;
}

void LoveMenu::toggle(char const* name, CCPoint at, bool& value) {
    auto t = Toggler::createWithStandardSprites(.5f, [&value](auto*, bool on) { value = on; });
    t->toggle(value);
    t->setPosition(at);
    m_mainLayer->addChild(t);
    auto l = look::label(name, .3f);
    l->setAnchorPoint({0, .5f});
    l->setPosition(at + CCPoint{14, 0});
    m_mainLayer->addChild(l);
}

void LoveMenu::card(char const* title, CCRect r) {
    auto bg = NineSlice::create("square02b_001.png");
    bg->setColor({120, 30, 104});
    bg->setOpacity(95);
    bg->setScale(.4f);
    bg->setContentSize(r.size / .4f);
    bg->setPosition(r.origin + r.size / 2);
    m_mainLayer->addChild(bg);
    auto l = look::label(title, .4f, look::pink);
    l->setAnchorPoint({0, .5f});
    l->setPosition(r.origin + CCPoint{10, r.size.height - 13});
    m_mainLayer->addChild(l);
}

bool LoveMenu::init(LevelEditorLayer* editor) {
    if (!Popup::init(430, 276, "panel.png"_spr)) return false;
    m_editor = editor;
    auto& p = Project::get();
    p.useLevelSong(editor); // the song may have been changed in GD's own settings

    auto logo = CCSprite::create("logo.png"_spr);
    limitNodeSize(logo, {40, 40}, 1, .01f);
    logo->setPosition({118, 252});
    m_mainLayer->addChild(logo);
    auto title = look::label("Love Studios", .62f, look::pink);
    title->setPosition({226, 256});
    m_mainLayer->addChild(title);
    auto sub = look::label("Layout Maker", .32f, look::soft);
    sub->setPosition({226, 240});
    m_mainLayer->addChild(sub);

    this->button("Intelligence", {368, 252}, {92, 22}, false, [this] { IntelPage::open(m_editor); });

    this->card("1. Song", {{14, 62}, {200, 166}});
    m_song = look::label("", .4f);
    m_song->setPosition({114, 196});
    m_mainLayer->addChild(m_song);
    this->button("Song select", {64, 172}, {88, 24}, false, [this] {
        auto editor = m_editor;
        this->onClose(nullptr);
        LevelSettingsLayer::create(editor->m_levelSettings, editor)->show();
    });
    this->button("Import file", {162, 172}, {88, 24}, false, [this] { this->pickFile(); });
    m_bpm = this->field("BPM", {26, 145}, [](double v) { if (v >= 30 && v <= 400) { Project::get().song.bpm = v; Project::get().ownBeat = true; } });
    m_firstBeat = this->field("First beat (s)", {26, 121}, [](double v) { if (v >= 0) { Project::get().song.firstBeat = v; Project::get().ownBeat = true; } });
    m_from = this->field("Start at (s)", {26, 97}, [](double v) { if (v >= 0) Project::get().songStart = float(v); });
    this->button("Detect", {182, 145}, {48, 20}, false, [this] { Project::get().ownBeat = false; this->analyzeSong(); });
    m_status = look::label("", .28f, look::soft);
    m_status->setPosition({114, 74});
    m_mainLayer->addChild(m_status);

    this->card("2. Click pattern", {{222, 160}, {194, 68}});
    m_pattern = look::label("", .28f, look::soft);
    m_pattern->setPosition({319, 200});
    m_mainLayer->addChild(m_pattern);
    this->button("Tap it out", {272, 178}, {88, 24}, true, [this] { this->tapOut(); });
    this->button("From song", {366, 178}, {88, 24}, false, [this] { this->fromSong(); });

    this->card("3. Layout", {{222, 62}, {194, 92}});
    this->toggle("Auto modes", {238, 122}, p.cfg.autoModes);
    this->toggle("Auto speed", {330, 122}, p.cfg.autoSpeed);
    this->toggle("Snap to beat", {238, 102}, p.cfg.snap);
    this->toggle("Watch build", {330, 102}, p.watchBuild);
    auto easy = look::label("Easy", .26f, look::soft), hard = look::label("Extreme", .26f, look::soft);
    easy->setPosition({243, 82});
    hard->setPosition({396, 82});
    m_tier = look::label("", .3f, look::soft);
    m_tier->setPosition({319, 69});
    m_mainLayer->addChild(m_tier);
    this->showTier();
    m_mainLayer->addChild(easy);
    m_mainLayer->addChild(hard);
    auto slider = SliderNode::create([this](auto*, float v) { Project::get().cfg.difficulty = v; this->showTier(); });
    slider->setMin(0);
    slider->setMax(1);
    slider->setValue(float(p.cfg.difficulty));
    limitNodeSize(slider, {104, 30}, 1, .1f);
    slider->setAnchorPoint({.5f, .5f});
    slider->setPosition({318, 82});
    m_mainLayer->addChild(slider);

    this->button("Generate", {215, 36}, {124, 34}, true, [this] { this->generate(); });
    if (Runner::get().canWatch()) this->button("Watch", {100, 36}, {84, 26}, false, [this] {
        auto editor = m_editor;
        this->onClose(nullptr);
        Runner::get().watch([editor](Runner::Report) { LoveMenu::open(editor); });
    });
    if (Runner::get().hasLayout()) this->button("Remove", {330, 36}, {84, 26}, false, [this] {
        Runner::get().removeLayout();
        auto editor = m_editor;
        this->onClose(nullptr);
        LoveMenu::open(editor);
    });

    this->refresh();
    if (!p.analyzed && !p.songPath.empty()) this->analyzeSong();
    return true;
}

void LoveMenu::showTier() {
    auto const t = love::knowledge().at(Project::get().cfg.difficulty);
    m_tier->setString(fmt::format("{}, about {:.0f} ms a click", t.name, t.typical * 1000 / 240).c_str());
}

void LoveMenu::onExit() {
    if (m_editor) Project::get().save(m_editor);
    Popup::onExit();
}

void LoveMenu::refresh() {
    auto& p = Project::get();
    m_filling = true;
    m_song->setString(p.songPath.empty() ? "Song not downloaded" : p.songName.c_str());
    m_song->limitLabelWidth(180, .4f, .1f);
    m_bpm->setString(fmt::format("{:.6g}", p.song.bpm));
    m_firstBeat->setString(fmt::format("{:.3f}", p.song.firstBeat));
    m_from->setString(fmt::format("{:.6g}", p.songStart));
    m_filling = false;
    m_status->setString(p.analyzing ? "Listening to the song..."
        : p.analyzed ? fmt::format("{}:{:02} long, {} hits found", int(p.song.length) / 60, int(p.song.length) % 60, p.song.onsets.size()).c_str()
        : "Pick a song to start");
    m_pattern->setString(p.take.taps.empty() ? "No taps yet"
        : fmt::format("{} taps, {:.0f} seconds", p.take.taps.size(), p.take.end).c_str());
}

void LoveMenu::analyzeSong() {
    // The menu may be gone by the time this finishes.
    Project::get().analyze([self = WeakRef<LoveMenu>(this)] {
        if (auto menu = self.lock()) menu->refresh();
    });
    this->refresh();
}

void LoveMenu::pickFile() {
    file::FilePickOptions options;
    options.filters.push_back({"Songs", {"*.mp3", "*.ogg", "*.wav", "*.flac"}});
    m_pick.spawn(file::pick(file::PickMode::OpenFile, std::move(options)), [this](file::PickResult result) {
        if (result.isErr()) return info("Import failed", result.unwrapErr());
        auto path = std::move(result).unwrap();
        if (!path) return;
        auto s = path->string();
        auto done = Project::get().importSong(m_editor, std::filesystem::path(std::u8string(s.begin(), s.end())));
        if (done.isErr()) return info("Import failed", done.unwrapErr());
        this->analyzeSong();
    });
}

void LoveMenu::tapOut() {
    auto& p = Project::get();
    if (!p.analyzed) return info("Not ready", p.analyzing ? "Still listening to the song. Give it a second." : "Pick a song first.");
    if (p.songStart >= p.song.length - 2) return info("Start time", "The start time is past the end of the song.");
    auto editor = m_editor;
    this->onClose(nullptr);
    auto screen = TapScreen::open([editor](bool) { LoveMenu::open(editor); });
    if (!screen) { LoveMenu::open(editor); info("Song", "That song couldn't be played."); }
}

void LoveMenu::fromSong() {
    auto& p = Project::get();
    if (!p.analyzed) return info("Not ready", "Pick a song first, then wait for it to be read.");
    p.cfg.seed++;
    p.take = love::autoTake(p.song, p.songStart, p.song.length, p.cfg);
    this->refresh();
}

void LoveMenu::generate() {
    auto& p = Project::get();
    if (p.take.taps.empty()) return info("No taps", "Tap out a pattern first, or use <cp>From song</c>.");
    if (m_editor->m_levelSettings->m_platformerMode) return info("Platformer", "This only works in classic levels.");
    int others = 0;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        if (obj->m_objectID == 31) return info("Start position", "Remove the start positions in this level first. The run has to begin at the very start.");
        ++others;
    }
    if (Runner::get().hasLayout()) {
        Runner::get().removeLayout();
        others = int(m_editor->m_objects->count());
    }
    if (others == 0) return this->run();
    createQuickPopup("Level isn't empty",
        fmt::format("There are <cp>{}</c> objects here already. They can get in the way of the new layout. Build anyway?", others),
        "Cancel", "Build", [self = Ref(this)](auto*, bool yes) { if (yes) self->run(); });
}

void LoveMenu::run() {
    auto& p = Project::get();
    auto editor = m_editor;
    auto settings = editor->m_levelSettings;
    settings->m_songOffset = p.songStart;
    settings->m_startMode = 0;
    settings->m_startSpeed = Speed::Normal;
    p.cfg.seed++;
    auto line = love::makeTimeline(p.take, p.song, p.songStart, p.cfg);
    bool realTime = p.watchBuild;
    this->onClose(nullptr);
    { // what was asked for against what was planned, so the log can show where a gamemode went missing
        std::string asked, planned;
        for (auto const& m : p.take.modes) asked += fmt::format(" {}@{:.2f}", int(m.mode), m.t);
        for (auto const& m : line.modes) planned += fmt::format(" {}@{:.2f}", int(m.mode), m.t);
        log::info("gamemodes asked:{} | planned:{}", asked, planned);
    }
    Runner::get().build(editor, std::move(line), p.cfg, realTime, [editor](Runner::Report r) {
        LoveMenu::open(editor);
        if (r.blocked > 0) return info("Something's in the way", fmt::format("Your level already has something around <cy>block {}</c> that the route runs into.\n<cp>Clear that spot, or use an empty level, and generate again.</c>", int(r.blocked / 30)));
        if (r.stopped) return info("Stopped", r.objects ? "The test run was stopped early. The layout was kept, but it isn't fully checked." : "The build was stopped, so nothing was added.");
        std::string text = fmt::format("<cp>{}</c> taps became <cp>{}</c> objects.\nThe test run followed the plan <cp>{:.0f}%</c> of the way.", r.taps, r.objects, r.match);
        if (r.window > 0) text += fmt::format("\nTypical click window: <cp>{:.0f} ms</c>. Closest to: <cp>{}</c> (estimate).", r.window, r.tier);
        if (r.removed) text += fmt::format("\n{} pieces that got in the way were removed.", r.removed);
        if (r.match < 97) text += "\n<cy>Part of it drifts off course. Generate again for a different version, or fix that spot by hand.</c>";
        info("Layout ready", text);
    });
}
