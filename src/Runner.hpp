#pragma once
#include "core/Builder.hpp"
#include "core/Dressing.hpp"
#include <Geode/Geode.hpp>
#include <optional>

// Drives GD's own editor playtest: presses the recorded taps, lets the real physics
// move the player, and builds the level around where the player actually goes.
class Runner {
public:
    enum class Phase { Idle, Build, Check, Watch };
    struct Report { size_t taps = 0, objects = 0, removed = 0; double match = 0; bool stopped = false; };
    using Done = std::function<void(Report)>;

    static Runner& get() { static Runner r; return r; }

    // plan is asked for a fresh timeline on every attempt
    using Planner = std::function<love::Timeline(love::Settings const&)>;
    void build(LevelEditorLayer* editor, Planner plan, love::Settings cfg, bool realTime, Done done);
    void watch(Done done);
    void removeLayout();
    void editorClosed();

    bool canWatch() const { return m_phase == Phase::Idle && !m_inputs.empty(); }
    bool hasLayout() const { return !m_objects.empty(); }
    bool active(GJBaseGameLayer* layer) const { return m_phase != Phase::Idle && layer == m_editor; }
    bool injecting() const { return m_injecting; }
    int updatesPerFrame() const;

    // Called from hooks
    void step();
    void hit(PlayerObject* player);
    void playtestStopped();

private:
    struct Placed { love::Put put; geode::Ref<GameObject> object; };
    void start(Phase phase);
    void startBuild();
    void stop();
    void ended();
    void finish(bool stopped);
    GameObject* create(love::Put const& put);
    void press(bool down);
    void banner(std::string const& text);

    Phase m_phase = Phase::Idle;
    LevelEditorLayer* m_editor = nullptr;
    std::optional<love::LiveBuilder> m_builder;
    love::Timeline m_line;
    Planner m_plan;
    love::Settings m_cfg;
    love::Step m_step;
    std::vector<geode::Ref<GameObject>> m_temp;
    std::vector<Placed> m_objects;
    std::vector<love::PlayerSample> m_path;
    std::vector<love::InputEvent> m_inputs;
    std::vector<love::Point> m_hits;
    std::vector<love::Put> m_live, m_extra;
    Report m_report;
    Done m_done;
    double m_zero = -1, m_lastTime = -1;
    size_t m_input = 0, m_sample = 0, m_good = 0, m_compared = 0;
    int m_pass = 0, m_try = 0;
    bool m_realTime = false, m_injecting = false, m_ending = false, m_stopping = false, m_ignoreDamage = false;
    geode::Ref<cocos2d::CCLabelBMFont> m_banner = nullptr;
};
