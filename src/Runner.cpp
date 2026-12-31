#include "Runner.hpp"
#include <Geode/binding/Standalones.hpp>
#include <algorithm>
#include <cmath>
#include <unordered_set>

using namespace geode::prelude;
using namespace love;

static PlayerSample sample(PlayerObject* p, double t) {
    PlayerSample s;
    s.t = t;
    s.x = p->getPositionX();
    s.y = p->getPositionY();
    s.vy = p->m_yVelocity;
    s.half = p->m_vehicleSize < 0.9f ? 9.f : 15.f;
    s.ground = p->m_isOnGround;
    s.flipped = p->m_isUpsideDown;
    s.dashing = p->m_isDashing;
    s.mode = p->m_isShip ? Mode::Ship : p->m_isBird ? Mode::Ufo : p->m_isBall ? Mode::Ball
        : p->m_isDart ? Mode::Wave : p->m_isRobot ? Mode::Robot : p->m_isSpider ? Mode::Spider
        : p->m_isSwing ? Mode::Swing : Mode::Cube;
    return s;
}

int Runner::updatesPerFrame() const {
    if (m_phase == Phase::Watch || m_realTime) return 1;
    return std::max(1, int(Mod::get()->getSettingValue<int64_t>("build-speed")));
}

void Runner::build(LevelEditorLayer* editor, Timeline line, Settings cfg, bool realTime, Done done) {
    if (m_phase != Phase::Idle) return;
    m_editor = editor;
    m_cfg = cfg;
    m_report = {};
    m_done = std::move(done);
    m_realTime = realTime;
    m_objects.clear(); // an earlier layout stays in the level, but is no longer ours
    m_line = std::move(line);
    m_report.taps = m_line.taps.size();
    m_rerolls = {};
    m_try = 0;
    measureHazards();
    startBuild();
}

void Runner::startBuild() {
    m_inputs.clear();
    m_path.clear();
    m_live.clear();
    m_extra.clear();
    m_pass = 0;
    m_report.removed = 0;
    m_report.window = 0;
    m_builder.emplace(m_line, m_cfg, m_rerolls);
    start(Phase::Build);
}

void Runner::watch(Done done) {
    if (!canWatch()) return;
    m_done = std::move(done);
    start(Phase::Watch);
}

void Runner::start(Phase phase) {
    m_phase = phase;
    m_zero = m_lastTime = -1;
    m_input = m_sample = m_good = m_compared = 0;
    m_hits.clear();
    m_snag = -1;
    m_lifted = false;
    m_ending = false;
    m_ignoreDamage = m_editor->m_ignoreDamage;
    m_editor->m_ignoreDamage = false;
    if (!m_banner) {
        m_banner = CCLabelBMFont::create("", "bigFont.fnt");
        m_banner->setScale(0.45f);
        m_banner->setColor({255, 150, 220});
        auto win = CCDirector::get()->getWinSize();
        m_banner->setPosition(win.width / 2, win.height - 24);
        CCDirector::get()->getRunningScene()->addChild(m_banner, 500);
    }
    banner(phase == Phase::Build ? "Building..." : phase == Phase::Check ? "Test run..." : "Watching");
    m_editor->m_editorUI->onPlaytest(nullptr);
    if (updatesPerFrame() > 1) FMODAudioEngine::sharedEngine()->stopAllMusic(true);
}

void Runner::banner(std::string const& text) {
    if (m_banner) m_banner->setString(text.c_str());
}

// What spikes and saws really do in this version of the game, instead of taking it on trust.
void Runner::measureHazards() {
    auto size = [&](int id) -> CCSize {
        std::vector<Put> one{Put{id, 0, 0}};
        restyle(one, m_cfg, false);
        auto obj = m_editor->createObject(one[0].id, {0, 3000}, true);
        if (!obj) return {};
        auto s = obj->getObjectRect().size;
        if (obj->m_objectRadius > 0) s.width = s.height = obj->m_objectRadius * 2;
        m_editor->removeObject(obj, true);
        return s;
    };
    auto spike = size(id::Spike);
    if (spike.width > 2 && spike.width < 30) m_cfg.hit.spikeW = spike.width / 2;
    if (spike.height > 2 && spike.height < 30) m_cfg.hit.spikeH = spike.height / 2;
    for (int i = 0; i < 3; ++i) if (auto s = size(id::Saw[i]); s.width > 8 && s.width < 100) m_cfg.hit.saw[i] = s.width / 2;
}

GameObject* Runner::create(Put const& put) {
    auto make = [&](int id) {
        CCPoint at{put.x, put.y + m_base};
        if (put.snap) {
            // The same nudge the editor gives spikes, pads and so on, to seat them in their cell.
            auto nudge = offsetForKey(id);
            float const turn = -CC_DEGREES_TO_RADIANS(put.rot);
            at = at + CCPoint{nudge.x * std::cos(turn) - nudge.y * std::sin(turn), nudge.x * std::sin(turn) + nudge.y * std::cos(turn)};
        }
        return m_editor->createObject(id, at, true);
    };
    auto obj = make(put.id);
    if (put.base) { // restyled: make sure it still does the same job, or use the plain one
        auto const wanted = put.base == id::Block ? GameObjectType::Solid
            : put.base == id::Slope || put.base == id::WideSlope ? GameObjectType::Slope : GameObjectType::Hazard;
        if (!obj || obj->m_objectType != wanted) {
            if (obj) m_editor->removeObject(obj, true);
            obj = make(put.base);
        }
    }
    if (obj && obj->m_objectID != put.id) return obj; // the plain stand-in needs none of what follows
    if (obj && put.base == id::Block) {
        bool const sideways = put.rot == 90 || put.rot == 270;
        // The straight outline is only a thin line. Seat it on the outer edge of its cell, wherever this version puts it.
        if (float const thick = obj->getObjectRect().size.height; thick < 25) {
            float const out = 15 - thick / 2, along = 15 * put.wide - thick / 2, y = put.y + m_base;
            obj->setPosition(put.rot == 90 ? CCPoint{put.x + along, y} : put.rot == 270 ? CCPoint{put.x - along, y}
                : CCPoint{put.x, y + (put.rot == 180 ? -out : out)});
            obj->m_startPosition = obj->getPosition();
            if (!sideways && put.wide != 1) obj->updateCustomScaleX(put.wide);
        } else if (put.wide != 1) sideways ? obj->updateCustomScaleY(put.wide) : obj->updateCustomScaleX(put.wide);
    }
    if (obj && put.rot != 0) obj->setRotation(put.rot);
    if (obj && put.scale != 1) {
        obj->updateCustomScaleX(put.scale);
        obj->updateCustomScaleY(put.scale);
    }
    // Free camera on every gamemode portal.
    for (int m = 1; m <= 8; ++m)
        if (put.id == id::portal(Mode(m)))
            if (auto portal = typeinfo_cast<EffectGameObject*>(obj)) portal->m_cameraIsFreeMode = true;
    if (obj && put.flipX) obj->setFlipX(true);
    return obj;
}

void Runner::press(bool down) {
    m_injecting = true;
    m_editor->handleButton(down, int(PlayerButton::Jump), true);
    m_injecting = false;
}

void Runner::step() {
    if (m_ending || !m_editor->m_player1) return;
    double now = m_editor->m_gameState.m_levelTime;
    if (m_zero < 0) m_zero = now;
    now -= m_zero;
    if (now <= m_lastTime) return; // same tick, called twice
    m_lastTime = now;
    auto p = sample(m_editor->m_player1, now);
    if (m_phase == Phase::Build && m_input == 0) {
        // The run starts standing on the ground, which shows exactly where that is.
        m_base = p.y - p.half - kGround;
        m_input = 1;
    }
    p.y -= m_base;
    m_lifted |= p.y > kGround + 170;
    if (m_lifted && p.y - p.half < kGround + 1) hit(m_editor->m_player1); // the bottom of the map is out of bounds
    if (m_ending) return;

    double end;
    if (m_phase == Phase::Build) {
        m_builder->tick(p, m_step);
        for (auto const& put : m_step.puts)
            if (auto obj = create(put)) m_temp.push_back(obj);
        for (bool down : m_step.input) press(down);
        end = m_builder->end();
    } else {
        for (; m_input < m_inputs.size() && m_inputs[m_input].t <= now + 1e-6; ++m_input)
            press(m_inputs[m_input].down);
        while (m_sample + 1 < m_path.size() && m_path[m_sample + 1].t <= now + 1e-6) ++m_sample;
        ++m_compared;
        if (std::abs(m_path[m_sample].y - p.y) < 12 && std::abs(m_path[m_sample].x - p.x) < 12) ++m_good;
        else if (m_snag < 0) m_snag = now;
        end = m_path.back().t;
    }
    if (now >= end) {
        m_ending = true;
        // Not from inside the physics loop.
        queueInMainThread([this] { if (m_phase != Phase::Idle && m_ending) ended(); });
    } else if (m_phase != Phase::Watch && int(now * 240) % 60 == 0) {
        banner(fmt::format("{} {}%", m_phase == Phase::Build ? "Building" : "Test run", int(100 * now / end)));
    }
}

void Runner::hit(PlayerObject* player) {
    if (m_hits.empty() || std::abs(m_hits.back().x - player->getPositionX()) > 4)
        m_hits.push_back({player->getPositionX(), player->getPositionY() - m_base});
    if (m_snag < 0) m_snag = std::max(0.0, m_lastTime);
    // Only the pieces the build itself put down exist yet, so this can't be tidied away later.
    if (m_phase == Phase::Build && !m_ending && !m_realTime && m_try + 1 < kTries) {
        m_ending = true;
        queueInMainThread([this] {
            if (m_phase != Phase::Build || !m_ending) return;
            stop();
            for (auto& obj : m_temp) m_editor->removeObject(obj, true);
            m_temp.clear();
            retry();
        });
    }
}

// Keep the part that worked and build on from shortly before the snag. False when out of tries.
bool Runner::retry() {
    if (m_realTime || ++m_try >= kTries) return false;
    for (auto& o : m_objects) m_editor->removeObject(o.object, true);
    m_objects.clear();
    m_rerolls.snag(std::max(0.0, m_snag));
    startBuild();
    return true;
}

void Runner::stop() {
    m_stopping = true;
    m_editor->m_editorUI->onStopPlaytest(nullptr);
    m_stopping = false;
    m_editor->m_ignoreDamage = m_ignoreDamage;
}

void Runner::place(std::vector<Put> pieces) {
    restyle(pieces, m_cfg, true);
    for (auto const& p : pieces) if (auto obj = create(p)) m_objects.push_back({p, obj});
}

void Runner::ended() {
    stop();
    if (m_phase == Phase::Watch) return finish(false);

    if (m_phase == Phase::Build) {
        // Swap everything placed mid-run for clean copies, plus corridors and spikes.
        for (auto& obj : m_temp) m_editor->removeObject(obj, true);
        m_temp.clear();
        m_path = m_builder->path();
        m_inputs = m_builder->inputs();
        auto made = dress(m_path, m_builder->puts(), m_inputs, m_line, m_cfg);
        m_live = std::move(made.fixed);
        m_extra = std::move(made.pieces);
        if (auto& w = made.windows; !w.empty()) {
            std::nth_element(w.begin(), w.begin() + ptrdiff_t(w.size() / 2), w.end());
            m_report.window = w[w.size() / 2] * 1000.0 / 240;
        }
        m_builder.reset();
        place(m_live);
        m_fixed = m_objects.size();
        place(m_extra);
        return start(Phase::Check);
    }

    m_report.match = m_compared ? 100.0 * m_good / m_compared : 0;
    // First move whatever got in the way back a little. Only drop it if that didn't help.
    bool const drop = m_pass >= 2;
    if (size_t const moved = m_hits.empty() || m_pass >= 4 ? 0 : relax(m_extra, m_hits, drop)) {
        if (drop) m_report.removed += moved;
        for (size_t i = m_fixed; i < m_objects.size(); ++i) m_editor->removeObject(m_objects[i].object, true);
        m_objects.resize(m_fixed);
        place(m_extra);
        ++m_pass;
        return start(Phase::Check);
    }
    if ((!m_hits.empty() || m_report.match < 97) && retry()) return;
    finish(false);
}

void Runner::finish(bool stopped) {
    auto const phase = m_phase;
    m_phase = Phase::Idle;
    m_ending = false;
    if (m_banner) { m_banner->removeFromParent(); m_banner = nullptr; }
    if (phase == Phase::Build) {
        for (auto& obj : m_temp) m_editor->removeObject(obj, true);
        m_temp.clear();
        m_builder.reset();
    } else if (phase == Phase::Check && !m_objects.empty()) {
        // One entry on the undo stack for the whole layout.
        auto all = CCArray::create();
        for (auto& o : m_objects) all->addObject(o.object);
        m_editor->m_undoObjects->addObject(UndoObject::createWithArray(all, UndoCommand::Paste));
        m_editor->m_editorUI->updateButtons();
    }
    m_report.objects = m_objects.size();
    m_report.stopped = stopped;
    if (auto done = std::exchange(m_done, nullptr)) done(m_report);
}

void Runner::playtestStopped() {
    if (m_phase == Phase::Idle || m_stopping) return;
    m_editor->m_ignoreDamage = m_ignoreDamage;
    m_ending = true;
    queueInMainThread([this] { if (m_phase != Phase::Idle) finish(true); });
}

void Runner::removeLayout() {
    if (m_phase != Phase::Idle || m_objects.empty()) return;
    // Skip anything the player already deleted or undid.
    std::unordered_set<CCObject*> alive;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) alive.insert(obj);
    m_editor->m_editorUI->deselectAll();
    auto gone = CCArray::create();
    for (auto& o : m_objects) if (alive.contains(o.object.data())) gone->addObject(o.object);
    if (gone->count()) {
        m_editor->m_undoObjects->addObject(UndoObject::createWithArray(gone, UndoCommand::DeleteMulti));
        for (auto obj : CCArrayExt<GameObject*>(gone)) m_editor->removeObject(obj, true);
    }
    m_objects.clear();
    m_inputs.clear();
    m_editor->m_editorUI->updateButtons();
}

void Runner::editorClosed() {
    m_phase = Phase::Idle;
    m_done = nullptr;
    m_temp.clear();
    m_objects.clear();
    m_inputs.clear();
    m_builder.reset();
    m_banner = nullptr;
    m_ending = false;
    m_editor = nullptr;
}
