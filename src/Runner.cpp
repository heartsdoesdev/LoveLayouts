#include "Runner.hpp"
#include "core/Knowledge.hpp"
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
    s.vy = p->m_yVelocity * 54; // the game counts in its own unit: a jump is 11.18, or 604 a second
    s.half = p->m_vehicleSize < 0.9f ? 9.f : 15.f;
    s.ground = p->m_isOnGround;
    s.flipped = p->m_isUpsideDown;
    s.dashing = p->m_isDashing;
    s.mode = p->m_isShip ? Mode::Ship : p->m_isBird ? Mode::Ufo : p->m_isBall ? Mode::Ball
        : p->m_isDart ? Mode::Wave : p->m_isRobot ? Mode::Robot : p->m_isSpider ? Mode::Spider
        : p->m_isSwing ? Mode::Swing : Mode::Cube;
    if (s.mode == Mode::Spider) { // smaller than the rest, 27 instead of 30
        float const real = p->getObjectRect().size.height / 2, usual = s.half * .9f;
        s.half = std::abs(real - usual) < 1.2f ? real : usual;
    }
    return s;
}

int Runner::updatesPerFrame() const {
    if (m_phase == Phase::Watch || (m_realTime && m_phase != Phase::Settle)) return 1;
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
    m_settler.reset();
    m_level = {};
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
    m_lifted = m_strayed = m_drifted = false;
    m_real.clear();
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
    banner(phase == Phase::Watch ? "Watching" : label(0));
    m_editor->m_editorUI->onPlaytest(nullptr);
    if (updatesPerFrame() > 1) FMODAudioEngine::sharedEngine()->stopAllMusic(true);
}

std::string Runner::label(int percent) const {
    auto const step = m_phase == Phase::Build ? "Step 1/3: route" : m_phase == Phase::Settle ? "Step 2/3: platforms" : "Step 3/3: test run";
    return m_try ? fmt::format("{} {}% (try {})", step, percent, m_try + 1) : fmt::format("{} {}%", step, percent);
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
    // Shapes are drawn with a thin line on each side. Only if that line is really there to stand on.
    if (auto line = m_editor->createObject(id::Line, {0, 3000}, true)) {
        m_thick = line->getObjectRect().size.height;
        m_lines = line->m_objectType == GameObjectType::Solid && m_thick > .1f && m_thick < 10;
        log::info("line: type {}, {} x {}, used {}", int(line->m_objectType), line->getObjectRect().size.width, m_thick, m_lines);
        m_editor->removeObject(line, true);
    }
    for (int i = 0; i < 3; ++i) if (auto s = size(id::Saw[i]); s.width > 8 && s.width < 100) m_cfg.hit.saw[i] = s.width / 2;
    log::info("spike {} x {}, saws {} {} {}", spike.width, spike.height, m_cfg.hit.saw[0], m_cfg.hit.saw[1], m_cfg.hit.saw[2]);
}

GameObject* Runner::create(Put const& put) {
    auto make = [&](int id) {
        CCPoint at{put.x, put.y + m_base};
        if (put.snap) {
            // The same nudge the editor gives spikes, pads and so on, to seat them in their cell.
            auto nudge = offsetForKey(id);
            float const turn = -CC_DEGREES_TO_RADIANS(put.rot);
            at = at + CCPoint{nudge.x * std::cos(turn) - nudge.y * std::sin(turn), nudge.x * std::sin(turn) + nudge.y * std::cos(turn)};
        } else if (id == id::Line) { // seat it on the outer edge of its cell
            float const up = 15 - m_thick / 2, side = 15 * put.wide - m_thick / 2;
            at = at + (put.rot == 90 ? CCPoint{side, 0} : put.rot == 180 ? CCPoint{0, -up} : put.rot == 270 ? CCPoint{-side, 0} : CCPoint{0, up});
        }
        return m_editor->createObject(id, at, true);
    };
    auto obj = make(put.id);
    if (put.base) { // restyled: make sure it still does the same job, or use the plain one
        auto const wanted = put.base == id::Block ? GameObjectType::Solid
            : put.base == id::Slope || put.base == id::WideSlope ? GameObjectType::Slope : GameObjectType::Hazard;
        if (!obj || obj->m_objectType != wanted) {
            if (m_odd.insert(put.id).second) log::warn("object {} has type {}, using {} instead", put.id, obj ? int(obj->m_objectType) : -1, put.base);
            if (obj) m_editor->removeObject(obj, true);
            obj = make(put.base);
        }
    }
    if (!obj) return nullptr;
    if (put.rot != 0) {
        obj->setRotation(put.rot);
        // Dash orbs go by the angle they had when the run began. This one arrives later, so tell it now.
        if (put.id == id::OrbDash) {
            obj->m_startRotationX = obj->m_startRotationY = put.rot;
            obj->updateStartValues();
        }
    }
    if (put.wide != 1 && !(put.id == id::Line && (put.rot == 90 || put.rot == 270))) obj->updateCustomScaleX(put.wide);
    if (obj && put.scale != 1) {
        obj->updateCustomScaleX(put.scale);
        obj->updateCustomScaleY(put.scale);
    }
    // The normal camera on every gamemode portal: bandFor() knows where that puts the floor and the ceiling.
    for (int m = 1; m <= 8; ++m)
        if (put.id == id::portal(Mode(m)))
            if (auto portal = typeinfo_cast<EffectGameObject*>(obj)) portal->m_cameraIsFreeMode = false;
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
    // The bottom of the map is out of bounds, except where it is the floor the game closes a gamemode in with.
    // After a few tries with no luck it will do for a cube as well: it's only ground.
    bool const open = p.mode == love::Mode::Cube || p.mode == love::Mode::Robot;
    if (m_lifted && open && m_try < kTries / 2 && p.y - p.half < kGround + 1) hit(m_editor->m_player1);
    if (m_ending) return;

    double end;
    if (m_phase == Phase::Build) {
        m_builder->tick(p, m_step);
        for (auto const& put : m_step.puts)
            if (auto obj = create(put)) m_temp.push_back(obj);
        for (bool down : m_step.input) press(down);
        end = m_builder->end();
    } else {
        if (m_phase == Phase::Settle && m_settler) {
            m_now.clear();
            m_settler->tick(p, m_now);
            if (!m_now.empty()) place(m_now);
        }
        for (; m_input < m_inputs.size() && m_inputs[m_input].t <= now + 1e-6; ++m_input)
            press(m_inputs[m_input].down);
        while (m_sample + 1 < m_path.size() && m_path[m_sample + 1].t <= now + 1e-6) ++m_sample;
        if (m_phase == Phase::Settle) m_real.push_back(p);
        ++m_compared;
        if (!m_drifted && std::abs(m_path[m_sample].y - p.y) > 2) {
            m_drifted = true;
            log::info("drifts at {:.2f}s: wanted {:.0f},{:.1f} dashing {}, got {:.0f},{:.1f} dashing {}, mode {} half {:.1f}", now,
                m_path[m_sample].x, m_path[m_sample].y, m_path[m_sample].dashing, p.x, p.y, p.dashing, int(p.mode), p.half);
        }
        if (std::abs(m_path[m_sample].y - p.y) < 12 && std::abs(m_path[m_sample].x - p.x) < 12) ++m_good;
        else {
            if (!m_strayed) log::info("strays at {:.2f}s: wanted {:.0f},{:.1f} vy {:.1f} mode {} ground {}, got {:.0f},{:.1f} vy {:.1f} mode {} ground {}", now,
                m_path[m_sample].x, m_path[m_sample].y, m_path[m_sample].vy, int(m_path[m_sample].mode), m_path[m_sample].ground, p.x, p.y, p.vy, int(p.mode), p.ground);
            m_strayed = true;
            if (m_snag < 0) m_snag = now;
        }
        end = m_path.back().t;
    }
    if (now >= end) {
        m_ending = true;
        // Not from inside the physics loop.
        queueInMainThread([this] { if (m_phase != Phase::Idle && m_ending) ended(); });
    } else if (m_phase != Phase::Watch && int(now * 240) % 60 == 0) {
        banner(label(std::min(100, int(std::lround(100 * now / end)))));
    }
}

// Something already in the level that the player could have run into there. No retry gets past that.
GameObject* Runner::theirs(love::Point at) const {
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        auto const type = obj->m_objectType;
        if (type != GameObjectType::Hazard && type != GameObjectType::AnimatedHazard && type != GameObjectType::Solid && type != GameObjectType::Slope) continue;
        auto const& box = obj->getObjectRect();
        if (std::abs(box.getMidX() - at.x) > box.size.width / 2 + 20 || std::abs(box.getMidY() - m_base - at.y) > box.size.height / 2 + 20) continue;
        if (std::find(m_temp.begin(), m_temp.end(), obj) != m_temp.end()) continue;
        if (std::any_of(m_objects.begin(), m_objects.end(), [&](auto const& o) { return o.object == obj; })) continue;
        return obj;
    }
    return nullptr;
}

void Runner::hit(PlayerObject* player) {
    if (m_hits.empty() || std::abs(m_hits.back().x - player->getPositionX()) > 4)
        m_hits.push_back({player->getPositionX(), player->getPositionY() - m_base});
    if (m_snag < 0) m_snag = std::max(0.0, m_lastTime);
    // Nothing but the route itself exists yet, so this can't be tidied away later.
    if ((m_phase == Phase::Build || m_phase == Phase::Settle) && !m_ending && !m_realTime && m_try + 1 < kTries) {
        m_ending = true;
        queueInMainThread([this] {
            if ((m_phase != Phase::Build && m_phase != Phase::Settle) || !m_ending) return;
            note("died");
            auto const other = m_hits.empty() ? nullptr : theirs(m_hits.front());
            if (other) log::info("  that's object {} at {:.0f},{:.0f}, which was already in the level", other->m_objectID, other->getPositionX(), other->getPositionY());
            stop();
            if (other) {
                m_report.blocked = std::max(1.f, m_hits.front().x);
                return finish(true);
            }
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
    // Still nothing after half the tries? Then don't trust the thin lines to stand on.
    restyle(pieces, m_cfg, m_lines && m_try < kTries / 2);
    for (auto const& p : pieces) if (auto obj = create(p)) m_objects.push_back({p, obj});
}

void Runner::note(char const* what) {
    log::info("try {} phase {} pass {}: {}, match {:.1f}%, {} hits, snag {:.2f}s, {} objects", m_try + 1, int(m_phase), m_pass, what,
        m_compared ? 100.0 * m_good / m_compared : 100.0, m_hits.size(), m_snag, m_objects.size());
    for (size_t i = 0; i < std::min<size_t>(m_hits.size(), 3); ++i) {
        std::string around;
        for (auto const& o : m_objects) if (std::abs(o.put.x - m_hits[i].x) < 50 && std::abs(o.put.y - m_hits[i].y) < 50)
            around += fmt::format(" {}@{:.0f},{:.0f}/{:.0f}", o.put.id, o.put.x, o.put.y, o.put.rot);
        log::info("  hit at {:.1f},{:.1f} near{}", m_hits[i].x, m_hits[i].y, around);
    }
}

void Runner::ended() {
    stop();
    if (m_phase == Phase::Watch) return finish(false);
    note("ended");

    if (m_phase == Phase::Build) {
        // Swap everything placed mid-run for clean platforms, and see how the taps really play on those.
        for (auto& obj : m_temp) m_editor->removeObject(obj, true);
        m_temp.clear();
        m_path = m_builder->path();
        m_inputs = m_builder->inputs();
        m_level = lay(m_path, m_builder->puts(), m_inputs, m_line, m_cfg);
        m_builder.reset();
        m_settler.emplace(m_path, m_level);
        return start(Phase::Settle);
    }

    if (m_phase == Phase::Settle) {
        double const match = m_compared ? 100.0 * m_good / m_compared : 0;
        // Any run that survives is a level, but the first few tries hold out for the one that was planned.
        if ((!m_hits.empty() || (match < 97 && m_try < 3)) && retry()) return;
        m_settler.reset();
        m_fixed = m_objects.size();
        if (m_real.size() > 10) m_path = std::move(m_real);
        dress(m_path, m_level, m_inputs, m_line, m_cfg);
        if (auto& w = m_level.windows; !w.empty()) {
            m_report.tier = knowledge().closest(w, m_line.end);
            std::nth_element(w.begin(), w.begin() + ptrdiff_t(w.size() / 2), w.end());
            m_report.window = w[w.size() / 2] * 1000.0 / 240;
        }
        place(m_level.pieces);
        return start(Phase::Check);
    }

    m_report.match = m_compared ? 100.0 * m_good / m_compared : 0;
    // First move whatever got in the way back a little. Only drop it if that didn't help.
    bool const drop = m_pass >= 2;
    if (size_t const moved = m_hits.empty() || m_pass >= 4 ? 0 : relax(m_level.pieces, m_hits, drop)) {
        if (drop) m_report.removed += moved;
        for (size_t i = m_fixed; i < m_objects.size(); ++i) m_editor->removeObject(m_objects[i].object, true);
        m_objects.resize(m_fixed);
        place(m_level.pieces);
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
    if (phase == Phase::Build || phase == Phase::Settle) {
        for (auto& obj : m_temp) m_editor->removeObject(obj, true);
        m_temp.clear();
        m_builder.reset();
        for (auto& o : m_objects) m_editor->removeObject(o.object, true); // only ever half a level
        m_objects.clear();
    } else if (phase == Phase::Check && !m_objects.empty()) {
        // One entry on the undo stack for the whole layout.
        auto all = CCArray::create();
        for (auto& o : m_objects) all->addObject(o.object);
        m_editor->m_undoObjects->addObject(UndoObject::createWithArray(all, UndoCommand::Paste));
        m_editor->m_editorUI->updateButtons();
    }
    if (phase == Phase::Check) {
        std::string played;
        int last = -1;
        for (auto const& q : m_path) if (int(q.mode) != last) { last = int(q.mode); played += fmt::format(" {}@{:.2f}", last, q.t); }
        log::info("gamemodes played:{}", played);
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
    m_settler.reset();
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
