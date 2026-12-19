#pragma once

#include <cstdint>

class FlashPlayer;
class FlashResource;
class FlashSprite;
struct FlashDisplayListEntry;
struct edFlashInput;

namespace SwitchMenu {
    constexpr unsigned kInputToken = 0x8000;
    enum class Screen {
        General,
        Help,
        Popup,
        Pause,
        Garage,
        Dealer,
        Vehicles,
        Entry,
        Ranking
    };
    enum Key : unsigned {
        Idle,
        Left,
        Right,
        Up,
        Down,
        Accept,
        Back,
        X,
        Y,
        L,
        R,
        Reverse
    };

    struct State {
        FlashPlayer *player = nullptr;
        Screen page = Screen::General;
        Key command = Idle;
        uint64_t serial = 0;
        bool touch = false, cursor = false;
        unsigned inspectionHeld = 0;
        bool routePreview = false, fromStick = false;
        float routeX = 0, routeY = 0, routeZoom = 0, routeSpeed = 0;
        uint32_t nativeKey = 0;
        float x = 0.5f, y = 0.5f;
    };
    inline State input;
    inline FlashSprite *dialog = nullptr;
    inline bool canMoveCar = false;

    bool mapDialog( FlashSprite &root, FlashPlayer &player, uint32_t &key,
                    bool x, bool y );
    void process( FlashSprite &root, FlashResource &flash, float time );
    void hover( FlashResource &flash,
                FlashDisplayListEntry &entry,
                edFlashInput *mouse,
                bool inDialog );
} // namespace SwitchMenu
