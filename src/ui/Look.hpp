#pragma once
#include "../core/Types.hpp"
#include <Geode/Geode.hpp>

namespace look {
constexpr cocos2d::ccColor3B pink{255, 150, 220}, soft{235, 200, 228}, white{255, 255, 255};

inline cocos2d::ccColor3B modeColor(love::Mode m) {
    constexpr cocos2d::ccColor3B c[] = {
        {255, 150, 220}, {120, 255, 130}, {255, 120, 200}, {110, 220, 255}, {255, 190, 90},
        {255, 110, 110}, {235, 235, 235}, {190, 130, 255}, {255, 245, 120}};
    return c[int(m)];
}
inline char const* modeName(love::Mode m) {
    constexpr char const* n[] = {"Auto", "Cube", "Ship", "Wave", "UFO", "Ball", "Robot", "Spider", "Swing"};
    return n[int(m)];
}
inline cocos2d::CCLabelBMFont* label(std::string const& text, float scale, cocos2d::ccColor3B color = white, char const* font = "bigFont.fnt") {
    auto l = cocos2d::CCLabelBMFont::create(text.c_str(), font);
    l->setScale(scale);
    l->setColor(color);
    return l;
}
// A pink glass button of a set size. The caption shrinks to fit.
inline cocos2d::CCNode* face(std::string const& text, cocos2d::CCSize size, bool primary) {
    using namespace geode::prelude;
    auto node = CCNode::create();
    node->setContentSize(size);
    node->setAnchorPoint({.5f, .5f});
    auto bg = NineSlice::create(primary ? "button.png"_spr : "button-dark.png"_spr);
    float const k = .6f;
    bg->setScale(k);
    bg->setContentSize(size / k);
    bg->setPosition(size / 2);
    node->addChild(bg);
    auto l = label(text, .5f);
    l->limitLabelWidth(size.width - 14, std::min(.5f, size.height / 48.f), .1f);
    l->setPosition(size.width / 2, size.height / 2 + 1);
    node->addChild(l);
    return node;
}
}
