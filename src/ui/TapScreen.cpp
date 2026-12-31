#include "TapScreen.hpp"
#include "../Project.hpp"
#include "Look.hpp"

using namespace geode::prelude;
using namespace love;

TapScreen* TapScreen::open(Done done) {
    auto ret = new TapScreen();
    if (!ret->init(std::move(done))) { delete ret; return nullptr; }
    ret->autorelease();
    CCDirector::get()->getRunningScene()->addChild(ret, 400);
    return ret;
}

TapScreen::~TapScreen() { this->stopSong(); }

bool TapScreen::init(Done done) {
    if (!CCLayer::init()) return false;
    auto& project = Project::get();
    m_done = std::move(done);
    m_start = project.songStart;
    m_beat = 60.0 / std::clamp(project.song.bpm, 30.0, 400.0);
    m_origin = project.song.firstBeat - m_start;
    m_length = project.song.length - m_start;

    FMODAudioEngine::sharedEngine()->stopAllMusic(true);
    auto system = FMODAudioEngine::sharedEngine()->m_system;
    auto u8 = project.songPath.u8string();
    std::string path(u8.begin(), u8.end());
    if (system->createSound(path.c_str(), FMOD_CREATESTREAM | FMOD_ACCURATETIME | FMOD_LOOP_OFF, nullptr, &m_sound) != FMOD_OK) return false;
    if (system->playSound(m_sound, nullptr, true, &m_channel) != FMOD_OK) return false;
    m_channel->setVolume(FMODAudioEngine::sharedEngine()->m_musicVolume);

    auto win = CCDirector::get()->getWinSize();
    this->addChild(CCLayerGradient::create({64, 14, 66, 250}, {14, 4, 24, 250}));

    m_logo = CCSprite::create("logo.png"_spr);
    m_logo->setPosition({win.width / 2, win.height * .68f});
    m_logo->setScale(.8f);
    this->addChild(m_logo);

    m_big = look::label("", .9f);
    m_big->setPosition({win.width / 2, win.height * .42f});
    this->addChild(m_big);
    m_modeLabel = look::label("Auto", .7f, look::pink);
    m_modeLabel->setPosition({win.width / 2, win.height * .42f});
    this->addChild(m_modeLabel);
    m_lane = CCDrawNode::create();
    this->addChild(m_lane);
    m_info = look::label("", .35f, look::soft);
    m_info->setPosition({win.width / 2, win.height * .14f});
    this->addChild(m_info);
    auto help = look::label("Click / Space: tap or hold    1-8: game mode    0: auto    Backspace: redo last 2 bars    Enter: finish    Esc: cancel", .5f, look::soft, "chatFont.fnt");
    help->limitLabelWidth(win.width - 24, .55f, .1f);
    help->setPosition({win.width / 2, 14});
    this->addChild(help);

    this->setTouchEnabled(true);
    this->addEventListener(KeyboardInputEvent(), [this](KeyboardInputData& key) {
        return this->onKey(key) ? ListenerResult::Stop : ListenerResult::Propagate;
    }, -1000);
    this->startAt(-m_beat * 4);
    this->scheduleUpdate();
    return true;
}

void TapScreen::stopSong() {
    if (m_channel) m_channel->stop();
    if (m_sound) m_sound->release();
    m_channel = nullptr;
    m_sound = nullptr;
}

void TapScreen::onExit() { this->stopSong(); CCLayer::onExit(); }

void TapScreen::startAt(double t) {
    m_channel->setPaused(true);
    m_channel->setPosition(unsigned(std::max(0.0, m_start + std::max(0.0, t)) * 1000), FMOD_TIMEUNIT_MS);
    m_anchor = Clock::now() - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(t));
    m_running = false;
    m_lastBeat = -1000000;
}

double TapScreen::clock() const { return std::chrono::duration<double>(Clock::now() - m_anchor).count(); }

double TapScreen::tapClock() const {
    return clock() - Mod::get()->getSettingValue<int64_t>("tap-offset") / 1000.0;
}

void TapScreen::update(float dt) {
    if (m_closing) return;
    double now = clock();
    if (!m_running && now >= 0) {
        m_running = true;
        m_channel->setPaused(false);
    } else if (m_running) {
        // FMOD's position moves in steps, so follow it gently instead of reading it directly.
        unsigned int ms = 0;
        bool playing = false;
        m_channel->isPlaying(&playing);
        if (!playing) return close(true);
        m_channel->getPosition(&ms, FMOD_TIMEUNIT_MS);
        double off = (ms / 1000.0 - m_start) - now;
        double fix = std::abs(off) > .12 ? off : off * .03;
        m_anchor -= std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(fix));
        now = clock();
    }

    int beat = int(std::floor((now - m_origin) / m_beat));
    if (now < 0) beat = int(std::floor(now / m_beat)); // the count-in counts down to the start
    if (beat != m_lastBeat) {
        m_lastBeat = beat;
        m_pulse = 1;
    }
    m_pulse = std::max(0.f, m_pulse - dt * 4);
    m_logo->setScale(.8f + .07f * m_pulse + (m_down ? .06f : 0));
    m_big->setString(now < 0 ? std::to_string(int(std::ceil(-now / m_beat))).c_str() : "");
    m_modeLabel->setVisible(now >= 0);
    m_info->setString(fmt::format("{}:{:02} / {}:{:02}    {} taps    {:.6g} BPM",
        int(std::max(0.0, now)) / 60, int(std::max(0.0, now)) % 60, int(m_length) / 60, int(m_length) % 60,
        m_take.taps.size(), 60 / m_beat).c_str());
    this->draw(now);
}

void TapScreen::draw(double now) {
    auto win = CCDirector::get()->getWinSize();
    float const y = win.height * .27f, head = win.width * .7f, perSec = win.width * .17f;
    auto col = [](ccColor3B c, float a) { return ccColor4F{c.r / 255.f, c.g / 255.f, c.b / 255.f, a}; };
    m_lane->clear();
    m_lane->drawSegment({0, y}, {win.width, y}, 20, {1, .45f, .8f, .12f});
    double from = now - head / perSec, to = now + (win.width - head) / perSec;
    for (int k = int(std::ceil((from - m_origin) / m_beat)); m_origin + k * m_beat < to; ++k) {
        float x = head + float((m_origin + k * m_beat - now) * perSec);
        m_lane->drawSegment({x, y - 20}, {x, y + 20}, k % 4 == 0 ? 1.f : .4f, {1, .8f, .95f, k % 4 == 0 ? .5f : .25f});
    }
    auto modeAt = [&](double t) { Mode m = Mode::Auto; for (auto const& k : m_take.modes) if (k.t <= t) m = k.mode; return m; };
    auto bar = [&](double a, double b, float alpha) {
        if (b < from) return;
        float x0 = head + float((a - now) * perSec), x1 = head + float((b - now) * perSec);
        m_lane->drawSegment({x0, y}, {std::max(x1, x0 + 1), y}, 8, col(look::modeColor(modeAt(a)), alpha));
    };
    for (size_t i = 0; i < m_take.taps.size(); ++i) {
        auto const& tap = m_take.taps[i];
        bool open = m_down && i + 1 == m_take.taps.size();
        bar(tap.t, open ? tapClock() : tap.end(), open ? 1.f : .85f);
    }
    m_lane->drawSegment({head, y - 26}, {head, y + 26}, 1.5f, {1, 1, 1, .95f});
}

void TapScreen::hold(bool down) {
    if (down == m_down || m_closing) return;
    double t = tapClock();
    if (down) {
        if (t < 0) return;
        m_take.taps.push_back({t, 0});
    } else if (!m_take.taps.empty()) {
        m_take.taps.back().dur = std::max(.02, t - m_take.taps.back().t);
    }
    m_down = down;
}

void TapScreen::setMode(Mode mode) {
    double t = std::max(0.0, tapClock());
    std::erase_if(m_take.modes, [&](ModeMark const& m) { return m.t >= t; });
    m_take.modes.push_back({t, mode});
    m_mode = mode;
    m_modeLabel->setString(look::modeName(mode));
    m_modeLabel->setColor(look::modeColor(mode));
    m_modeLabel->stopAllActions();
    m_modeLabel->setScale(1.f);
    m_modeLabel->runAction(CCEaseBackOut::create(CCScaleTo::create(.25f, .7f)));
}

void TapScreen::rewind() {
    this->hold(false);
    double t = clock() - m_beat * 8;
    if (t < m_beat) t = -m_beat * 4;
    std::erase_if(m_take.taps, [&](Tap const& tap) { return tap.t >= t; });
    std::erase_if(m_take.modes, [&](ModeMark const& m) { return m.t >= t && m.t > 0; });
    m_mode = m_take.modes.empty() ? Mode::Auto : m_take.modes.back().mode;
    m_modeLabel->setString(look::modeName(m_mode));
    m_modeLabel->setColor(look::modeColor(m_mode));
    this->startAt(t);
}

bool TapScreen::onKey(KeyboardInputData const& key) {
    using Action = KeyboardInputData::Action;
    if (key.key == KEY_Space || key.key == KEY_Up || key.key == KEY_W) {
        if (key.action != Action::Repeat) this->hold(key.action == Action::Press);
        return true;
    }
    if (key.action != Action::Press || m_closing) return true;
    if (key.key >= KEY_Zero && key.key <= KEY_Eight) this->setMode(Mode(key.key - KEY_Zero));
    else if (key.key >= KEY_NumPad0 && key.key <= KEY_NumPad8) this->setMode(Mode(key.key - KEY_NumPad0));
    else if (key.key == KEY_Backspace) this->rewind();
    else if (key.key == KEY_Enter || key.key == KEY_NumEnter) this->close(true);
    else if (key.key == KEY_Escape) this->close(false);
    return true;
}

void TapScreen::close(bool save) {
    if (m_closing) return;
    this->hold(false);
    m_closing = true;
    this->stopSong();
    this->unscheduleUpdate();
    if (save && !m_take.taps.empty()) {
        m_take.end = std::max(0.0, clock());
        Project::get().take = m_take;
    } else save = false;
    // Not while a touch or key event is still being handled by this node.
    queueInMainThread([self = Ref(this), save] {
        auto done = std::move(self->m_done);
        self->removeFromParent();
        if (done) done(save);
    });
}

void TapScreen::registerWithTouchDispatcher() {
    CCTouchDispatcher::get()->addTargetedDelegate(this, -1000, true);
}
bool TapScreen::ccTouchBegan(CCTouch*, CCEvent*) { this->hold(true); return true; }
void TapScreen::ccTouchEnded(CCTouch*, CCEvent*) { this->hold(false); }
void TapScreen::ccTouchCancelled(CCTouch*, CCEvent*) { this->hold(false); }
