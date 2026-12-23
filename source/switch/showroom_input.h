#pragma once

// Written by the active SHOPS movie. Vehicle cameras ignore the axes
// outside the showroom, including test drives and the purchase dialog.
namespace SwitchShowroom {
    enum class View { None, Exterior, Interior };
    // Committed view: only ever changed at the end of a Flash tick, so the
    // camera (which ticks on the physics thread) never sees a transient
    // None frame.
    inline View view = View::None;
    // View confirmed by inspection() during the current Flash tick.
    inline View pending = View::None;
    inline float horizontal = 0, vertical = 0;
    inline float yaw = 0, pitch = 0;
    inline unsigned pressed = 0, held = 0;
    inline float zoom = 0, magnification = 1.f;
} // namespace SwitchShowroom
