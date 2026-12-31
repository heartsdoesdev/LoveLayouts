#pragma once
#include "../core/Types.hpp"
#include <Geode/Geode.hpp>
#include <Geode/fmod/fmod.hpp>
#include <chrono>

// Song only, no gameplay: click the pattern you want, number keys switch mode.
class TapScreen : public cocos2d::CCLayer {
public:
    using Done = std::function<void(bool saved)>;
    static TapScreen* open(Done done);
    ~TapScreen() override;

private:
    bool init(Done done);
    void update(float dt) override;
    void onExit() override;
    void registerWithTouchDispatcher() override;
    bool ccTouchBegan(cocos2d::CCTouch*, cocos2d::CCEvent*) override;
    void ccTouchEnded(cocos2d::CCTouch*, cocos2d::CCEvent*) override;
    void ccTouchCancelled(cocos2d::CCTouch*, cocos2d::CCEvent*) override;

    bool onKey(geode::KeyboardInputData const& key);
    void hold(bool down);
    void setMode(love::Mode mode);
    void rewind();
    void close(bool save);
    void stopSong();
    double clock() const;     // seconds since the level start, negative during the count-in
    double tapClock() const;  // same, with the tap offset applied
    void startAt(double t);
    void draw(double now);

    using Clock = std::chrono::steady_clock;
    Clock::time_point m_anchor;
    FMOD::Sound* m_sound = nullptr;
    FMOD::Channel* m_channel = nullptr;
    bool m_running = false, m_down = false, m_closing = false;
    double m_beat = .5, m_origin = 0, m_length = 0, m_start = 0;
    int m_lastBeat = -1000000;
    love::Take m_take;
    love::Mode m_mode = love::Mode::Auto;
    Done m_done;
    cocos2d::CCDrawNode* m_lane = nullptr;
    cocos2d::CCSprite* m_logo = nullptr;
    cocos2d::CCLabelBMFont *m_info = nullptr, *m_modeLabel = nullptr, *m_big = nullptr;
    float m_pulse = 0;
};
