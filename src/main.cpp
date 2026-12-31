#include "Project.hpp"
#include "Runner.hpp"
#include "ui/Menu.hpp"
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>

using namespace geode::prelude;

struct $modify(LoveEditorUI, EditorUI) {
    struct Fields { CCMenu* menu = nullptr; };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;
        Runner::get().editorClosed(); // anything left from the previous level
        Project::get().open(editor);

        auto sprite = CCSprite::create("open.png"_spr);
        limitNodeSize(sprite, {33, 33}, 1, .01f);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(LoveEditorUI::onLoveLayouts));
        button->setID("open-button"_spr);
        auto menu = CCMenu::create();
        menu->setID("menu"_spr);
        menu->addChild(button);
        menu->setPosition(CCDirector::get()->getWinSize() + CCPoint{-1000, 0});
        this->addChild(menu, 10);
        m_fields->menu = menu;
        // Once every other mod has added its buttons too.
        queueInMainThread([self = Ref(this)] { self->findSpot(); });
        return true;
    }

    // Lines the button up with the editor's own, in the first place nothing else is using.
    void findSpot() {
        auto win = CCDirector::get()->getWinSize();
        float const size = 33;
        std::vector<CCRect> taken{{win.width / 2 - 62, win.height - 40, 146, 40}}; // the scroll bar
        auto scan = [&](auto&& scan, CCNode* node) -> void {
            for (auto child : CCArrayExt<CCNode*>(node->getChildren())) {
                if (child == m_fields->menu || !child->isVisible()) continue;
                if (typeinfo_cast<CCMenuItem*>(child) || typeinfo_cast<Button*>(child)) {
                    auto box = child->boundingBox();
                    auto a = node->convertToWorldSpace(box.origin);
                    auto b = node->convertToWorldSpace(box.origin + box.size);
                    taken.push_back({std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)});
                } else scan(scan, child);
            }
        };
        scan(scan, this);
        std::vector<CCPoint> spots;
        for (float x : {179.f, 220.f}) spots.push_back({x, win.height - 18}); // beside the eye button
        for (float down : {77.f, 118.f, 159.f}) for (float x : {22.5f, 64.f, 105.f, 147.f}) spots.push_back({x, win.height - down});
        auto pick = spots.back();
        for (auto spot : spots) {
            CCRect box{spot.x - size / 2, spot.y - size / 2, size, size};
            if (std::any_of(taken.begin(), taken.end(), [&](CCRect const& t) { return t.intersectsRect(box); })) continue;
            pick = spot;
            break;
        }
        m_fields->menu->setPosition(pick);
    }

    void onLoveLayouts(CCObject*) {
        if (m_editorLayer->m_playbackMode != PlaybackMode::Not) return;
        LoveMenu::open(m_editorLayer);
    }

    void showUI(bool show) {
        EditorUI::showUI(show);
        if (m_fields->menu) m_fields->menu->setVisible(show);
    }
};

struct $modify(LoveBaseLayer, GJBaseGameLayer) {
    void update(float dt) {
        auto& runner = Runner::get();
        if (!runner.active(this)) return GJBaseGameLayer::update(dt);
        int const n = runner.updatesPerFrame();
        if (n == 1) return GJBaseGameLayer::update(dt);
        for (int i = 0; i < n && runner.active(this); ++i) GJBaseGameLayer::update(1 / 60.f);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (Runner::get().active(this)) Runner::get().step();
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        // The player's own clicks would spoil the run.
        if (Runner::get().active(this) && !Runner::get().injecting()) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

struct $modify(LoveEditorLayer, LevelEditorLayer) {
    void playerTookDamage(PlayerObject* player) {
        if (Runner::get().active(this)) return Runner::get().hit(player);
        LevelEditorLayer::playerTookDamage(player);
    }

    void onStopPlaytest() {
        LevelEditorLayer::onStopPlaytest();
        if (Runner::get().active(this)) Runner::get().playtestStopped();
    }
};
