#include <Geode/Geode.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <cmath>
#include <random>
#include <set>

using namespace geode::prelude;

namespace {

// All decoration goes to this editor layer, so it is easy to hide or delete.
constexpr int DECO_LAYER = 10;
// Color channels used by the mod.
constexpr int CH_MAIN = 901, CH_GLOW = 902, CH_DARK = 903;

struct Style {
    char const* name;
    ccColor3B bg, ground, main, glow, dark;
    bool outline;    // lines on open block edges
    bool gears;      // rotating saws behind blocks
    bool thorns;     // spikes hanging under blocks
    bool stars;      // small squares in the sky
    bool pillars;    // supports down to the floor
};

Style const STYLES[] = {
    //  name     bg              ground          main            glow            dark
    { "Glow",   {10,10,40},    {20,20,80},    {0,255,255},   {0,150,255},   {10,30,70},  true,  false, false, true,  false },
    { "Hell",   {60,0,0},      {30,0,0},      {255,90,0},    {255,0,0},     {40,0,0},    true,  false, true,  false, true  },
    { "Tech",   {5,25,20},     {10,40,30},    {0,255,120},   {0,180,90},    {10,60,45},  true,  true,  false, false, true  },
    { "Nature", {90,180,230},  {60,120,40},   {110,220,70},  {200,255,150}, {70,100,40}, true,  false, true,  false, true  },
    { "Space",  {8,0,25},      {25,0,50},     {210,130,255}, {140,60,255},  {35,10,70},  true,  true,  false, true,  false },
};

// id, position, color channel, z layer (-3 = behind, 3 = in front), scale
std::string object(int id, float x, float y, int color, int zLayer,
                   float sx = 1.f, float sy = 1.f, float rot = 0.f) {
    // 121 = no touch: decoration never affects gameplay
    return fmt::format(
        "1,{},2,{:.2f},3,{:.2f},6,{:.1f},20,{},21,{},24,{},121,1,128,{:.3f},129,{:.3f};",
        id, x, y, rot, DECO_LAYER, color, zLayer, sx, sy
    );
}

void setColor(LevelEditorLayer* editor, int channel, ccColor3B color, bool blending = false) {
    auto action = editor->m_levelSettings->m_effectManager->getColorAction(channel);
    if (!action) return;
    action->m_color = color;
    action->m_fromColor = color;
    action->m_blending = blending;
}

std::pair<int, int> cellOf(float x, float y) {
    return { static_cast<int>(std::floor(x / 30.f)), static_cast<int>(std::floor(y / 30.f)) };
}

void decorate(LevelEditorLayer* editor, Style const& style) {
    std::vector<CCPoint> blocks;
    std::set<std::pair<int, int>> filled;

    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects)) {
        if (obj->m_editorLayer == DECO_LAYER) {
            FLAlertLayer::create("Auto Deco", "Already decorated. Delete editor layer 10 first.", "OK")->show();
            return;
        }
        if (obj->m_objectType != GameObjectType::Solid) continue;
        auto pos = obj->getPosition();
        blocks.push_back(pos);
        filled.insert(cellOf(pos.x, pos.y));
    }
    if (blocks.empty()) {
        FLAlertLayer::create("Auto Deco", "No blocks found. Make a layout first.", "OK")->show();
        return;
    }
    if (blocks.size() > 3000) {
        FLAlertLayer::create("Auto Deco", "Too many blocks (max 3000).", "OK")->show();
        return;
    }

    setColor(editor, 1000, style.bg);
    setColor(editor, 1001, style.ground);
    setColor(editor, CH_MAIN, style.main);
    setColor(editor, CH_GLOW, style.glow, true);
    setColor(editor, CH_DARK, style.dark);

    std::mt19937 rng(1337);
    auto chance = [&](int percent) { return static_cast<int>(rng() % 100) < percent; };

    std::string out;
    int index = 0;
    for (auto const& p : blocks) {
        auto [cx, cy] = cellOf(p.x, p.y);
        bool up = filled.count({cx, cy + 1});
        bool down = filled.count({cx, cy - 1});
        bool left = filled.count({cx - 1, cy});
        bool right = filled.count({cx + 1, cy});

        // inner panel drawn over the block
        out += object(1, p.x, p.y, CH_DARK, 3, .7f, .7f);

        if (style.outline) {
            if (!up)    out += object(1, p.x, p.y + 14, CH_MAIN, 5, 1.f, .08f);
            if (!down)  out += object(1, p.x, p.y - 14, CH_MAIN, 5, 1.f, .08f);
            if (!left)  out += object(1, p.x - 14, p.y, CH_MAIN, 5, .08f, 1.f);
            if (!right) out += object(1, p.x + 14, p.y, CH_MAIN, 5, .08f, 1.f);
        }
        // soft halo behind the block
        out += object(1, p.x, p.y, CH_GLOW, -1, 1.35f, 1.35f);

        if (style.gears && index % 9 == 0)
            out += object(1705, p.x, p.y, CH_DARK, -3, 1.2f, 1.2f);
        if (style.thorns && !down && p.y > 45 && chance(35))
            out += object(8, p.x, p.y - 27, CH_DARK, -1, .8f, .8f, 180.f);
        if (style.stars && chance(30))
            out += object(1, p.x + (rng() % 120) - 60.f, p.y + 90 + (rng() % 150),
                          CH_MAIN, -3, .12f, .12f, 45.f);
        if (style.pillars && !down && index % 5 == 0) {
            for (float y = p.y - 30; y > 0; y -= 30) {
                if (filled.count(cellOf(p.x, y))) break;
                out += object(1, p.x, y, CH_DARK, -3, .3f, 1.f);
            }
        }
        ++index;
    }

    // pasteObjects creates everything as one step, so one Undo removes it
    editor->m_editorUI->pasteObjects(out, true, false);
    editor->m_editorUI->updateButtons();
    Notification::create("Decorated!", NotificationIcon::Success)->show();
}

// Simple cube layout: spikes and low platforms with safe gaps.
void makeLayout(LevelEditorLayer* editor, int segments) {
    std::mt19937 rng(std::random_device{}());
    float x = std::max(editor->getLastObjectX() + 180.f, 345.f);
    x = std::floor(x / 30.f) * 30.f + 15.f;

    std::string out;
    auto add = [&](int id, float px, float py) {
        out += fmt::format("1,{},2,{},3,{};", id, px, py);
    };

    for (int i = 0; i < segments; ++i) {
        switch (rng() % 3) {
            case 0: // single spike
                add(8, x, 15);
                x += 30;
                break;
            case 1: // double spike
                add(8, x, 15);
                add(8, x + 30, 15);
                x += 60;
                break;
            default: { // platform one block high
                int length = 3 + rng() % 4;
                for (int j = 0; j < length; ++j) add(1, x + 30.f * j, 15);
                x += 30.f * length;
                break;
            }
        }
        x += 30.f * (6 + rng() % 3);
    }
    editor->m_editorUI->pasteObjects(out, true, false);
    editor->m_editorUI->updateButtons();
    Notification::create("Layout created! Playtest it.", NotificationIcon::Success)->show();
}

class DecoPopup : public Popup {
protected:
    LevelEditorLayer* m_editor = nullptr;

    bool init(LevelEditorLayer* editor) {
        if (!Popup::init(360.f, 230.f)) return false;
        m_editor = editor;
        this->setTitle("Auto Deco");

        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        menu->setContentSize(m_size);
        m_mainLayer->addChild(menu);

        auto button = [&](char const* text, CCPoint pos, int tag, SEL_MenuHandler callback) {
            auto item = CCMenuItemSpriteExtra::create(ButtonSprite::create(text), this, callback);
            item->setPosition(pos);
            item->setTag(tag);
            menu->addChild(item);
        };

        button("Short layout", {95, 165}, 10, menu_selector(DecoPopup::onLayout));
        button("Long layout", {260, 165}, 40, menu_selector(DecoPopup::onLayout));

        auto label = CCLabelBMFont::create("Decoration style:", "bigFont.fnt");
        label->setScale(.5f);
        label->setPosition({180, 125});
        m_mainLayer->addChild(label);

        CCPoint const places[] = { {70, 85}, {180, 85}, {290, 85}, {120, 40}, {240, 40} };
        for (int i = 0; i < 5; ++i)
            button(STYLES[i].name, places[i], i, menu_selector(DecoPopup::onStyle));
        return true;
    }

    void onLayout(CCObject* sender) {
        makeLayout(m_editor, sender->getTag());
        this->onClose(nullptr);
    }

    void onStyle(CCObject* sender) {
        decorate(m_editor, STYLES[sender->getTag()]);
        this->onClose(nullptr);
    }

public:
    static DecoPopup* create(LevelEditorLayer* editor) {
        auto popup = new DecoPopup();
        if (popup->init(editor)) {
            popup->autorelease();
            return popup;
        }
        delete popup;
        return nullptr;
    }
};

}

class $modify(AutoDecoPauseLayer, EditorPauseLayer) {
    bool init(LevelEditorLayer* editor) {
        if (!EditorPauseLayer::init(editor)) return false;

        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("AutoDeco"), this,
            menu_selector(AutoDecoPauseLayer::onAutoDeco)
        );
        auto menu = CCMenu::create();
        menu->setID("menu"_spr);
        auto size = CCDirector::get()->getWinSize();
        menu->setPosition({size.width / 2, 25});
        menu->addChild(button);
        this->addChild(menu, 10);
        return true;
    }

    void onAutoDeco(CCObject*) {
        DecoPopup::create(m_editorLayer)->show();
    }
};
