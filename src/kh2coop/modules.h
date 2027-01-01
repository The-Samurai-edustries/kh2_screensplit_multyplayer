// KH2-Coop — module interfaces. Each module installs its own hooks and gets a per-frame tick from the
// core (on the game thread, at the start of the render task list, before the engine's RenderPrep).
#pragma once
#include "common.h"

// ---------------------------------------------------------------- split screen (split.cpp)
namespace split {
bool Install();
void Frame();          // F8 toggle, F5 layout, keep the dual-camera mode alive
void Shutdown();       // back to single camera (called from the loader thread, hooks still on)
void ShutdownAfterHooks();  // restore projection matrices once hooks are disabled
bool Running();        // dual-camera render mode active
bool Wanted();
bool Stacked();        // split, player 1 on top and player 2 below
void BeginP2View();   // camera 2 current while player 2's object updates
void EndP2View();
bool P2CameraForward(float& fx, float& fz);   // camera 2 view direction in XZ (unit); false if not set up
}

// ---------------------------------------------------------------- player-2 input (input.cpp)
namespace input {
struct P2State {
    float stickX = 0, stickY = 0;   // -1..1, y = forward
    float camX = 0;                 // right stick / camera keys, -1..1 (positive = orbit right)
    float camY = 0;                 // right stick vertical, -1..1 (positive = up)
    bool  stickActive = false;
    WORD  buttons = 0;              // XInput layout: A 0x1000, B 0x2000, X 0x4000, Y 0x8000, Back 0x20
    WORD  pressed = 0;              // pressed on the last poll
    WORD  pressedAccum = 0;         // pressed since last consumed (see TakePressed)
};
bool Install();
void Frame();                       // poll XInput user 1 + keyboard stand-ins
const P2State& P2();
bool Joined();             // a controller has joined as player 2
WORD TakePressed();                 // returns and clears pressedAccum
void SwapPads();                    // exchange engine pad 0 and pad 1 (used around the P2 Sora update)
void Shutdown();
}

// ---------------------------------------------------------------- second Sora (party.cpp)
namespace party {
bool Install();
void Frame();
uintptr_t P2Sora();                 // live second YS::SORA, or 0
bool ClearFormRoom(const char* when);   // nothing alive may stand on player 2's form room when the next form is loaded over it
bool InP2Update();          // inside the second Sora's object update
uintptr_t Updating();       // object whose update is running (diagnostics)
bool P2Scope();             // building or updating player 2's Sora
bool IsP2Object(uintptr_t o);     // player 2's Sora, also while it is being built
uint32_t P2FormId(int form);      // object id of player 2's Sora in a form (with its outfit)
void Shutdown();            // core unload: player 2 leaves (waits for the game thread)
}

// ---------------------------------------------------------------- player 2's own models (looks.cpp)
namespace looks {
bool Install();
bool Any();                 // a mod brings P2_*.mdlx files
uint32_t For(uint32_t id);  // player 2's own version of one of Sora's object ids, 0 = none
bool OwnMoves(uintptr_t objentry, char (&path)[96]);    // that entry has a moves file of its own (obj/P2_*.mset)
}

// ---------------------------------------------------------------- both players in Drive forms (forms.cpp)
namespace forms {
bool Install();
void Frame();
void Shutdown();
uint32_t ZoneRoom(uint32_t outfitRoom, bool coop);   // bytes to add to Sora's room for the zone being loaded
bool OwnRoom();
bool InBaseOutfit(const char* name);
int PrioAt(uintptr_t address);
bool RoomRange(uintptr_t& lo, uintptr_t& hi);        // where player 2's form files go in this zone              // player 2's forms have a room of their own in this zone
bool Fits(uint32_t bytes);                            // this area is not known to be too small for that much more
bool ZoneForm();                                     // zone load, player 2 in a form: true = loaded into its own room
void ZoneRequested();                                // Sora's files of that zone have been asked for
bool LoadForm(uint32_t objId);                       // form change task: true = loaded into player 2's own room
void FormBuilt(uintptr_t p2, int form);
bool OwnForm(uintptr_t p2);                          // in a form that doesn't hold the game's form lock
bool Acquire(const char* name, int priority, bool p2, uintptr_t& address);   // true = handled
}

// ---------------------------------------------------------------- Goofy driven by player 2 (friend.cpp)
namespace friendctl {
bool Install();
void Frame();
bool RikuFight();                   // Final Xemnas: the fight needs Riku, so player 2 plays him instead of a second Sora
bool Rescue();                      // Xemnas holds Sora: the game gives player 1's controller to Riku
uintptr_t Goofy();                  // live Goofy, or Riku in RikuFight (validated every frame), or 0
bool Controlled();                  // player 2 currently owns Goofy (AI off)
void Refresh();                     // re-validate / re-scan Goofy
}

// ---------------------------------------------------------------- HUD (hud.cpp)
namespace hud {
bool Install();
void Rebind();  // player 2's gauge shows the Sora it has now
uintptr_t PieceIn(uintptr_t lo, uintptr_t hi, uintptr_t& at);   // a 2D piece of the HUD that points into this memory
void Frame();   // player 2's gauge: create with the HUD, bind to the second Sora; split placement
void Shutdown();
}

// ---------------------------------------------------------------- off-screen marker for player 2 (marker.cpp)
namespace marker {
bool InScene();   // an event is running and hides player 1's HUD
bool Install();
void Frame();
void Forget();     // the battle HUD goes away and takes the marker with it
int DrawPriority(int prio);   // HUD registration: raises the marker above the gauges, leaves everything else alone
void Shutdown();
}

// ---------------------------------------------------------------- player 2's battle voice (voice.cpp)
namespace voice {
bool Install();
void Frame();      // loads the world's voice file and points player 2's Sora at it
void Shutdown();
}

// ---------------------------------------------------------------- player 2's command menu (cmdmenu.cpp)
namespace cmdmenu {
bool Install();
void BindP2(uintptr_t p2);       // give the second Sora its own FIELD_COMMAND (after its constructor)
void UnbindP2(uintptr_t p2);     // before the second Sora is destroyed
void Adopt(uintptr_t p2);        // a second Sora still on P1's menu (core reload) gets P2's
void Enter();                    // P2's HUD context on (nests)
void Leave();
void SetInP1Update(bool on);
bool IsP1Menu(uintptr_t o);        // a piece of player 1's command menu
bool OwnsHudObject(uintptr_t o);
bool Choosing();                 // player 2 has a submenu or the shortcuts open
void PlaceRoot(uintptr_t o);     // the menu's root sprite, placed for the current screen (split or shared)
bool InP2Code();                 // player 2's update or menu code is running
int PoolOf(uintptr_t o);   // diagnostics
}

// ---------------------------------------------------------------- player 2's magic effects (magic.cpp)
namespace magic {
bool Install();
bool P2CureRunning();        // the script running now is the heal part of player 2's Cure
bool P2CureRecent();         // ... or it was in the last seconds
}

// ---------------------------------------------------------------- boss picker, a testing tool (boss.cpp)
namespace boss {
bool Install();
void Frame();
const uint8_t* Pads();   // a test's pretend controllers, or null: byte 0 = in use, from byte 4 two XINPUT_GAMEPAD
}

// ---------------------------------------------------------------- diagnostics (debug.cpp, debug builds only)
namespace debugtools {
bool Install();
void Frame();
void Shutdown();
}
