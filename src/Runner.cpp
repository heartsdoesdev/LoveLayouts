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
    startBuild();
}

void Runner::startBuild() {
    m_inputs.clear();
    m_path.clear();
    m_live.clear();
    m_extra.clear();
    m_pass = 0;
    m_report.removed = 0;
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

void Runner::ended() {
    stop();
    if (m_phase == Phase::Watch) return finish(false);

    if (m_phase == Phase::Build) {
        // Swap everything placed mid-run for clean copies, plus corridors and spikes.
        for (auto& obj : m_temp) m_editor->removeObject(obj, true);
        m_temp.clear();
        m_path = m_builder->path();
        m_inputs = m_builder->inputs();
        m_live = m_builder->puts();
        m_extra = dress(m_path, m_live, m_line, m_cfg);
        m_builder.reset();
        for (auto const* list : {&m_live, &m_extra}) {
            auto pieces = *list;
            restyle(pieces, m_path, m_line, m_cfg);
            for (size_t i = 0; i < pieces.size(); ++i)
                if (auto obj = create(pieces[i])) m_objects.push_back({(*list)[i], obj});
        }
        return start(Phase::Check);
    }

    m_report.match = m_compared ? 100.0 * m_good / m_compared : 0;
    size_t removed = cull(m_extra, m_hits);
    if (removed) {
        std::unordered_set<uint64_t> keep;
        auto key = [](Put const& p) { return uint64_t(uint32_t(int(p.x))) << 32 | uint32_t(int(p.y)) << 12 | uint32_t(p.id); };
        for (auto const* list : {&m_live, &m_extra}) for (auto const& p : *list) keep.insert(key(p));
        std::erase_if(m_objects, [&](Placed& o) {
            if (keep.contains(key(o.put))) return false;
            m_editor->removeObject(o.object, true);
            return true;
        });
        m_report.removed += removed;
        if (++m_pass < 3) return start(Phase::Check);
    } else if ((!m_hits.empty() || m_report.match < 97) && retry()) return;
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
