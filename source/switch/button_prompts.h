#pragma once

class FlashResource;
class FlashSprite;
struct FlashDisplayListEntry;

namespace SwitchPrompts {
    void Initialize();
    void Shutdown();
    struct Panels {
        unsigned primary;
        unsigned dialog = 0;
        unsigned question = 0;
        bool contains( unsigned id ) const {
            return id && ( id == primary || id == dialog || id == question );
        }
    };
    Panels GetPanels( FlashResource &movie );
    bool Draw( FlashResource &movie,
               FlashSprite &clip,
               FlashDisplayListEntry &shape,
               FlashDisplayListEntry *const *parents,
               int depth );
} // namespace SwitchPrompts
