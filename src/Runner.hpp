#pragma once
#include "core/Builder.hpp"
#include "core/Dressing.hpp"
#include <Geode/Geode.hpp>
#include <optional>
#include <set>

// Drives GD's own editor playtest: presses the recorded taps, lets the real physics
// move the player, and builds the level around where the player actually goes.
class Runner {
public:
    enum class Phase { Idle, Build, Settle, Check, Watch };
    struct Report { size_t taps = 0, objects = 0, removed = 0; double match = 0, window = 0; std::string tier; bool stopped = false; float blocked = 0; }; // blocked: x of something of yours in the way
    using Done = std::function<void(Report)>;

    static Runner& get() { static Runner r; return r; }

    void build(LevelEditorLayer* editor, love::Timeline line, love::Settings cfg, bool realTime, Done done);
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
    bool retry();
    static constexpr int kTries = 12;
    void stop();
    GameObject* theirs(love::Point at) const;
    void ended();
    void finish(bool stopped);
    GameObject* create(love::Put const& put);
    void place(std::vector<love::Put> pieces);
    void measureHazards();
    void press(bool down);
    void banner(std::string const& text);
    std::string label(int percent) const;
    void note(char const* what);

    Phase m_phase = Phase::Idle;
    LevelEditorLayer* m_editor = nullptr;
    std::optional<love::LiveBuilder> m_builder;
    love::Timeline m_line;
    love::Settings m_cfg;
    love::Step m_step;
    std::vector<geode::Ref<GameObject>> m_temp;
    std::vector<Placed> m_objects;
    std::vector<love::PlayerSample> m_path;
    std::vector<love::InputEvent> m_inputs;
    std::vector<love::Point> m_hits;
    love::Rerolls m_rerolls;
    float m_base = 0; // how far this level's ground sits from where the generator thinks it is
    bool m_lifted = false;
    double m_snag = -1; // when this run first went wrong
    love::Dressed m_level;
    std::optional<love::Settler> m_settler;
    std::vector<love::Put> m_now;
    std::vector<love::PlayerSample> m_real; // the path as played on the finished platforms
    std::set<int> m_odd;
    float m_thick = 1.5f;
    bool m_lines = true, m_strayed = false, m_drifted = false;
    Report m_report;
    Done m_done;
    double m_zero = -1, m_lastTime = -1;
    size_t m_input = 0, m_sample = 0, m_good = 0, m_compared = 0;
    size_t m_fixed = 0; // how many of the objects are what the run stands on; the rest may move
    int m_pass = 0, m_try = 0;
    bool m_realTime = false, m_injecting = false, m_ending = false, m_stopping = false, m_ignoreDamage = false;
    geode::Ref<cocos2d::CCLabelBMFont> m_banner = nullptr;
};
