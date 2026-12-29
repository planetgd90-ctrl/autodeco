#include <Geode/Geode.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <algorithm>
#include <cmath>
#include <random>
#include <set>

using namespace geode::prelude;

namespace {

// All decoration goes to this editor layer, so it is easy to hide or delete.
constexpr int DECO_LAYER = 10;
constexpr int CH_MAIN = 901, CH_GLOW = 902, CH_DARK = 903, CH_ACCENT = 904;

enum Feature {
    GEARS = 1, CHAINS = 2, CRYSTALS = 4, CITY = 8, STARS = 16,
    THORNS = 32, BRICKS = 64, CIRCUIT = 128
};

struct Palette { ccColor3B bg, ground, main, glow, dark, accent; };

struct Theme {
    char const* name;
    Palette a, b; // the level switches between them at every game mode portal
    int features;
};

Theme const THEMES[] = {
    {"Neon", {{8,8,35},{15,15,70},{0,255,255},{0,120,255},{8,20,60},{255,0,200}},
             {{30,0,40},{55,0,70},{255,60,220},{170,0,255},{40,5,55},{0,255,255}}, CITY|STARS|CIRCUIT},
    {"Hell", {{55,0,0},{25,0,0},{255,120,0},{255,20,0},{35,0,0},{255,220,0}},
             {{25,0,0},{60,10,0},{255,40,40},{180,0,0},{20,0,0},{255,120,0}}, THORNS|CHAINS|BRICKS},
    {"Tech", {{3,22,18},{8,42,30},{0,255,130},{0,170,90},{6,50,38},{190,255,220}},
             {{5,15,30},{10,30,60},{0,200,255},{0,90,200},{8,28,55},{0,255,160}}, GEARS|CIRCUIT},
    {"Nature", {{95,185,235},{55,125,40},{120,230,70},{210,255,160},{65,100,40},{255,230,90}},
               {{240,150,90},{90,70,30},{255,200,80},{255,160,60},{100,60,30},{150,230,80}}, THORNS|CRYSTALS},
    {"Space", {{6,0,22},{22,0,48},{210,135,255},{135,55,255},{30,8,65},{120,230,255}},
              {{0,8,30},{0,18,60},{120,180,255},{40,90,255},{5,15,55},{255,150,240}}, STARS|GEARS|CRYSTALS},
    {"Ice", {{110,180,235},{50,100,170},{235,250,255},{130,220,255},{50,95,150},{190,240,255}},
            {{20,45,100},{15,35,80},{160,235,255},{80,170,255},{25,55,110},{255,255,255}}, CRYSTALS|STARS},
    {"City", {{35,20,60},{18,12,32},{255,200,90},{255,120,60},{25,18,45},{255,80,130}},
             {{10,15,45},{8,10,28},{120,220,255},{40,120,255},{14,20,48},{255,210,90}}, CITY|STARS|BRICKS},
    {"Factory", {{55,42,30},{35,28,22},{255,180,40},{200,110,0},{45,36,28},{230,230,230}},
                {{40,45,52},{28,30,36},{255,100,40},{180,50,0},{35,38,45},{255,200,60}}, GEARS|CHAINS|BRICKS},
    {"Candy", {{255,150,200},{190,80,150},{255,255,255},{255,110,190},{170,70,140},{130,240,255}},
              {{140,200,255},{80,120,200},{255,255,255},{120,180,255},{75,105,180},{255,160,210}}, CRYSTALS|BRICKS},
    {"Mono", {{25,25,25},{10,10,10},{255,255,255},{160,160,160},{15,15,15},{200,200,200}},
             {{200,200,200},{90,90,90},{0,0,0},{255,255,255},{60,60,60},{30,30,30}}, CHAINS|GEARS|CIRCUIT},
};
constexpr int THEME_COUNT = 10;

int g_sections = 5;

std::string object(int id, float x, float y, int color, int zLayer,
                   float sx = 1.f, float sy = 1.f, float rot = 0.f) {
    // 121 = no touch: decoration never affects gameplay
    return fmt::format(
        "1,{},2,{:.2f},3,{:.2f},6,{:.1f},20,{},21,{},24,{},121,1,128,{:.3f},129,{:.3f};",
        id, x, y, rot, DECO_LAYER, color, zLayer, sx, sy
    );
}

std::string colorTrigger(float x, float y, int channel, ccColor3B c) {
    return fmt::format(
        "1,899,2,{:.2f},3,{:.2f},7,{},8,{},9,{},10,0.4,23,{},20,{};",
        x, y, c.r, c.g, c.b, channel, DECO_LAYER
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

bool isModePortal(int id) {
    return id == 12 || id == 13 || id == 47 || id == 111 || id == 660 || id == 1331;
}

void popup(char const* text) {
    FLAlertLayer::create("Auto Deco", text, "OK")->show();
}

void paste(LevelEditorLayer* editor, std::string const& out) {
    editor->m_editorUI->pasteObjects(out, true, false);
    editor->m_editorUI->deselectAll();
    editor->m_editorUI->updateButtons();
}

void removeDeco(LevelEditorLayer* editor) {
    std::vector<GameObject*> found;
    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects))
        if (obj->m_editorLayer == DECO_LAYER) found.push_back(obj);
    editor->m_editorUI->deselectAll();
    for (auto obj : found) editor->removeObject(obj, true);
    editor->m_editorUI->updateButtons();
}

void decorate(LevelEditorLayer* editor, Theme const& theme) {
    removeDeco(editor); // so styles can be swapped freely

    std::vector<CCPoint> blocks, hazards;
    std::vector<float> portals;
    std::set<std::pair<int, int>> filled;
    float maxX = 0.f;

    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects)) {
        auto pos = obj->getPosition();
        maxX = std::max(maxX, pos.x);
        if (isModePortal(obj->m_objectID)) portals.push_back(pos.x);
        if (obj->m_objectType == GameObjectType::Solid) {
            blocks.push_back(pos);
            filled.insert(cellOf(pos.x, pos.y));
        } else if (obj->m_objectType == GameObjectType::Hazard) {
            hazards.push_back(pos);
        }
    }
    if (blocks.empty() && hazards.empty()) return popup("Nothing to decorate. Make a layout first.");
    if (blocks.size() > 5000) return popup("Too many blocks (max 5000).");

    auto const& p0 = theme.a;
    setColor(editor, 1000, p0.bg);
    setColor(editor, 1001, p0.ground);
    setColor(editor, CH_MAIN, p0.main);
    setColor(editor, CH_GLOW, p0.glow, true);
    setColor(editor, CH_DARK, p0.dark);
    setColor(editor, CH_ACCENT, p0.accent, true);

    std::mt19937 rng(1337);
    auto rnd = [&](int n) { return static_cast<int>(rng() % n); };
    auto has = [&](Feature f) { return (theme.features & f) != 0; };
    std::string out;

    // color change at every game mode portal
    std::sort(portals.begin(), portals.end());
    for (size_t i = 0; i < portals.size(); ++i) {
        auto const& p = i % 2 == 0 ? theme.b : theme.a;
        float x = portals[i], y = 600.f;
        out += colorTrigger(x, y, 1000, p.bg);
        out += colorTrigger(x, y + 30, 1001, p.ground);
        out += colorTrigger(x, y + 60, CH_MAIN, p.main);
        out += colorTrigger(x, y + 90, CH_GLOW, p.glow);
        out += colorTrigger(x, y + 120, CH_DARK, p.dark);
        out += colorTrigger(x, y + 150, CH_ACCENT, p.accent);
    }

    int index = 0;
    for (auto const& p : blocks) {
        auto [cx, cy] = cellOf(p.x, p.y);
        bool up = filled.count({cx, cy + 1});
        bool down = filled.count({cx, cy - 1});
        bool left = filled.count({cx - 1, cy});
        bool right = filled.count({cx + 1, cy});
        bool edge = !up || !down || !left || !right;

        // block body
        out += object(1, p.x, p.y, CH_DARK, 3, .96f, .96f);
        if (has(BRICKS)) {
            out += object(1, p.x, p.y, CH_MAIN, 5, .9f, .035f);
            out += object(1, p.x + ((cy & 1) ? 7 : -7), p.y + 7, CH_MAIN, 5, .035f, .45f);
            out += object(1, p.x + ((cy & 1) ? -7 : 7), p.y - 7, CH_MAIN, 5, .035f, .45f);
        } else if (has(CIRCUIT)) {
            out += object(1, p.x - 4, p.y + (rnd(3) - 1) * 7.f, CH_ACCENT, 5, .5f, .04f);
            out += object(1, p.x + 5, p.y + (rnd(3) - 1) * 7.f, CH_ACCENT, 5, .14f, .14f, 45.f);
        } else {
            out += object(1, p.x, p.y, CH_MAIN, 5, .4f, .4f, 45.f);
            out += object(1, p.x, p.y, CH_DARK, 7, .28f, .28f, 45.f);
        }

        if (!up) {
            out += object(1, p.x, p.y + 14, CH_MAIN, 7, 1.f, .09f);
            out += object(1, p.x, p.y + 17, CH_GLOW, 1, 1.f, .25f);
        }
        if (!down) {
            out += object(1, p.x, p.y - 14, CH_MAIN, 7, 1.f, .09f);
            out += object(1, p.x, p.y - 17, CH_GLOW, 1, 1.f, .25f);
        }
        if (!left) out += object(1, p.x - 14, p.y, CH_MAIN, 7, .09f, 1.f);
        if (!right) out += object(1, p.x + 14, p.y, CH_MAIN, 7, .09f, 1.f);

        if (edge) {
            if (has(GEARS) && index % 11 == 0) {
                float s = 1.f + rnd(3) * .35f;
                out += object(1705, p.x, p.y, CH_GLOW, -1, s * 1.15f, s * 1.15f);
                out += object(1705, p.x, p.y, CH_DARK, -1, s, s);
                out += object(1706, p.x, p.y, CH_MAIN, -1, s * .45f, s * .45f);
            }
            if (has(CHAINS) && !down && index % 7 == 0) {
                for (int i = 1; i <= 2 + rnd(3); ++i)
                    out += object(1, p.x, p.y - 12 - i * 11.f, CH_MAIN, -1, .18f, .34f, i % 2 ? 0.f : 45.f);
            }
            if (has(THORNS) && !down && p.y > 45 && rnd(100) < 30)
                out += object(8, p.x, p.y - 26, CH_DARK, -1, .7f, .7f, 180.f);
            if (has(CRYSTALS) && !up && index % 4 == 0) {
                float h = .6f + rnd(5) * .2f;
                out += object(1, p.x - 6, p.y + 14 + h * 8, CH_ACCENT, 1, .2f, h, -20.f);
                out += object(1, p.x + 5, p.y + 14 + h * 10, CH_MAIN, 1, .24f, h * 1.3f, 14.f);
            }
        }
        ++index;
    }

    for (auto const& p : hazards)
        out += object(1, p.x, p.y, CH_ACCENT, -1, .8f, .8f, 45.f);

    // background across the whole level
    for (float x = 0; x < maxX + 300; x += 90) {
        if (has(CITY)) {
            float h = 2.f + rnd(6);
            out += object(1, x, h * 15, CH_DARK, -3, 2.4f, h);
            out += object(1, x, h * 30, CH_GLOW, -3, 2.4f, .1f);
            for (int i = 1; i < h; i += 2)
                out += object(1, x + (rnd(3) - 1) * 18.f, i * 30.f, CH_ACCENT, -3, .2f, .3f);
        } else {
            float h = 1.f + rnd(3);
            out += object(1, x, h * 20, CH_DARK, -3, h, h, 45.f);
        }
        // floating frames and particles
        float fy = 180.f + rnd(180);
        out += object(1, x + 45, fy, CH_GLOW, -3, 1.6f, 1.6f, 45.f);
        out += object(1, x + 45, fy, CH_DARK, -3, 1.3f, 1.3f, 45.f);
        int count = has(STARS) ? 5 : 2;
        for (int i = 0; i < count; ++i) {
            float s = .06f + rnd(4) * .035f;
            out += object(1, x + rnd(90), 90.f + rnd(260), CH_ACCENT, -1, s, s, 45.f);
        }
    }

    paste(editor, out);
    Notification::create("Decorated!", NotificationIcon::Success)->show();
}

// ---------------- layout generator ----------------

enum Mode { CUBE, SHIP, BALL, UFO, WAVE, SPIDER };

// difficulty: 0 easy, 1 normal, 2 hard, 3 demon
struct Builder {
    std::string out;
    std::mt19937 rng{std::random_device{}()};
    int diff;
    int col; // current column, 1 column = 30 units

    int rnd(int n) { return static_cast<int>(rng() % n); }
    float px(int c) { return c * 30.f + 15.f; }

    void add(int id, int c, float y, float rot = 0.f) {
        out += fmt::format("1,{},2,{},3,{},6,{};", id, px(c), y, rot);
    }
    void block(int c, int row) { add(1, c, row * 30.f + 15.f); }
    void spike(int c, int row = 0) { add(8, c, row * 30.f + 15.f); }
    // portals are stretched vertically so the player cannot miss them
    void portal(int id, int c, float scaleY = 4.f) {
        out += fmt::format("1,{},2,{},3,135,13,1,128,1,129,{};", id, px(c), scaleY);
    }

    void cube(int length) {
        static int const GAP[] = {8, 6, 5, 4};
        int end = col + length;
        while (col < end) {
            switch (rnd(diff == 0 ? 3 : 6)) {
                case 0: spike(col); col += 1; break;
                case 1: spike(col); spike(col + 1); col += 2; break;
                case 2: { // low platform
                    int len = 4 + rnd(4);
                    for (int i = 0; i < len; ++i) block(col + i, 0);
                    if (diff >= 2 && len >= 6) spike(col + len - 2, 1);
                    col += len;
                    break;
                }
                case 3: { // stairs over spikes
                    for (int step = 0; step < 3; ++step) {
                        for (int i = 0; i < 3; ++i) block(col + i, step);
                        col += 3;
                        if (step < 2) { spike(col); spike(col + 1); col += 2; }
                    }
                    break;
                }
                case 4: { // yellow pad over a pit
                    add(35, col, 3.f);
                    for (int i = 1; i <= 3; ++i) spike(col + i);
                    col += 5;
                    break;
                }
                default: { // jump orb over a long pit
                    for (int i = 0; i < 5; ++i) spike(col + i);
                    add(36, col + 2, 75.f);
                    col += 6;
                    break;
                }
            }
            if (diff == 3 && rnd(4) == 0) { col += 4; spike(col); spike(col + 1); spike(col + 2); col += 3; }
            col += GAP[diff] + rnd(2);
        }
    }

    // ship and ufo: pillars from floor and ceiling, ceiling is 10 blocks high
    void flying(int length, bool ufo) {
        static int const GAP[] = {6, 5, 4, 4};
        static int const SPACE[] = {8, 7, 7, 5};
        int gap = GAP[diff] + (ufo ? 1 : 0);
        int low = (10 - gap) / 2;
        int end = col + length;
        for (; col < end; col += SPACE[diff] + (ufo ? 1 : 0)) {
            low = std::clamp(low + rnd(5) - 2, 1, 9 - gap);
            for (int r = 0; r < low; ++r) block(col, r);
            for (int r = low + gap; r < 10; ++r) block(col, r);
            if (diff >= 2) { spike(col, low); add(8, col, (low + gap) * 30.f - 15.f, 180.f); }
        }
    }

    // wave: tunnel that moves half a block per column
    void wave(int length) {
        static int const GAP[] = {6, 5, 4, 3};
        int gap = GAP[diff];
        int low = (10 - gap) / 2, dir = 1, run = 6;
        for (int i = 0; i < length; ++i, ++col) {
            if (i % 2 == 0) {
                if (run <= 0 || low + dir < 1 || low + dir > 9 - gap) {
                    dir = -dir;
                    run = 2 + rnd(3);
                }
                low = std::clamp(low + dir, 1, 9 - gap);
                --run;
            }
            for (int r = 0; r < low; ++r) block(col, r);
            for (int r = low + gap; r < 10; ++r) block(col, r);
        }
    }

    // ball and spider: alternate spikes between floor and ceiling
    void gravity(int length, int rows, int space) {
        bool top = false;
        for (int i = 0; i < length + 4; ++i) block(col + i, rows);
        int end = col + length;
        for (; col < end; col += space + rnd(2), top = !top) {
            if (top) add(8, col, rows * 30.f - 15.f, 180.f);
            else spike(col);
        }
        col = end + 4;
    }

    void build(int sections) {
        static int const BALL_SPACE[] = {12, 10, 9, 8};
        static int const SPIDER_SPACE[] = {9, 8, 6, 5};
        int previous = CUBE;
        cube(40);
        for (int i = 1; i < sections; ++i) {
            int choices = diff == 0 ? 3 : (diff == 1 ? 4 : 6);
            int mode = rnd(choices);
            if (mode == previous) mode = (mode + 1) % choices;

            // reset gravity, then change speed and game mode
            portal(10, col);
            int speed = diff == 0 ? 201 : (diff == 1 ? (rnd(3) == 0 ? 202 : 201) : 202);
            if (diff == 3 && mode == CUBE && rnd(2)) speed = 203;
            portal(speed, col + 1, 6.f);
            static int const PORTAL[] = {12, 13, 47, 111, 660, 1331};
            portal(PORTAL[mode], col + 2);
            col += 14;

            switch (mode) {
                case CUBE: cube(55); break;
                case SHIP: flying(65, false); break;
                case BALL: gravity(60, 8, BALL_SPACE[diff]); break;
                case UFO: flying(60, true); break;
                case WAVE: wave(55); break;
                default: gravity(55, 9, SPIDER_SPACE[diff]); break;
            }
            col += 8;
            previous = mode;
        }
    }
};

void makeLayout(LevelEditorLayer* editor, int diff) {
    float last = 0.f;
    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects))
        last = std::max(last, obj->getPosition().x);
    if (last > 300.f) return popup("The level is not empty. Use a new level for a layout.");

    Builder builder;
    builder.diff = diff;
    builder.col = 14;
    builder.build(g_sections);
    paste(editor, builder.out);
    Notification::create("Layout created! Playtest it.", NotificationIcon::Success)->show();
}

class DecoPopup : public Popup {
protected:
    LevelEditorLayer* m_editor = nullptr;

    bool init(LevelEditorLayer* editor) {
        if (!Popup::init(440.f, 290.f)) return false;
        m_editor = editor;
        this->setTitle("Auto Deco");

        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        menu->setContentSize(m_size);
        m_mainLayer->addChild(menu);

        auto button = [&](char const* text, CCPoint pos, int tag, SEL_MenuHandler callback) {
            auto item = CCMenuItemSpriteExtra::create(ButtonSprite::create(text), this, callback);
            item->setScale(.65f);
            item->m_baseScale = .65f;
            item->setPosition(pos);
            item->setTag(tag);
            menu->addChild(item);
        };
        auto label = [&](char const* text, float y) {
            auto node = CCLabelBMFont::create(text, "bigFont.fnt");
            node->setScale(.4f);
            node->setPosition({220, y});
            m_mainLayer->addChild(node);
        };

        label("Layout length, then difficulty:", 248);
        button("Short", {170, 223}, 3, menu_selector(DecoPopup::onLength));
        button("Long", {270, 223}, 8, menu_selector(DecoPopup::onLength));
        char const* const names[] = {"Easy", "Normal", "Hard", "Demon"};
        for (int i = 0; i < 4; ++i)
            button(names[i], {70.f + i * 100.f, 190}, i, menu_selector(DecoPopup::onLayout));

        label("Decoration style:", 155);
        for (int i = 0; i < THEME_COUNT; ++i) {
            CCPoint pos{52.f + (i % 5) * 84.f, 122.f - (i / 5) * 36.f};
            button(THEMES[i].name, pos, i, menu_selector(DecoPopup::onStyle));
        }
        button("Delete deco", {220, 35}, 0, menu_selector(DecoPopup::onDelete));
        return true;
    }

    void onLength(CCObject* sender) {
        g_sections = sender->getTag();
        Notification::create(g_sections == 3 ? "Length: short" : "Length: long")->show();
    }

    void onLayout(CCObject* sender) {
        int diff = sender->getTag();
        this->onClose(nullptr);
        makeLayout(m_editor, diff);
    }

    void onStyle(CCObject* sender) {
        int theme = sender->getTag();
        auto editor = m_editor;
        this->onClose(nullptr);
        decorate(editor, THEMES[theme]);
    }

    void onDelete(CCObject*) {
        removeDeco(m_editor);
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
