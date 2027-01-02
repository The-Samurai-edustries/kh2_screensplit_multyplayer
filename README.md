<p align="center"><img src="docs/images/edustries/banner.jpg" alt="E-Dustries" width="720"></p>

<h1 align="center">KH2FM Co-op: E-Dustries build</h1>

<p align="center"><b>Kingdom Hearts II Final Mix, two players, one screen.</b><br>
<i>E-Dustries: AI helped make this mod, go make better ones.</i></p>

![Both players in Valor Form at the same time, running through the Land of Dragons](docs/images/edustries/both-valor.jpg)

> **The original mod is by [AlphaReisa](https://github.com/AlphaReisa/kh2_screensplit_multyplayer).** They got a second, real
> Sora into this game, which is the hard part. Everything here is built on top of their v0.47-alpha. Go give them a star!

**AI assisted:** the changes in this build were written with Claude and tested by people playing the game.

## Pictures

All from our own play sessions.

| | |
|---|---|
| ![Player 2 in Wisdom Form next to player 1 in Valor Form](docs/images/edustries/wisdom-and-valor.jpg) | ![Both players and Goofy fighting flying Heartless](docs/images/edustries/fighting-together.jpg) |
| **Different Drive Forms at the same time** | **Fighting side by side, with Goofy still around** |
| ![Player 2 in Wisdom Form and player 1 next to a balloon Heartless](docs/images/edustries/wisdom-face.jpg) | ![Player 1 choosing a Drive Form while player 2 waits](docs/images/edustries/form-menu.jpg) |
| **Each player has their own HP, MP and Drive gauge** | **Player 1's own menu, party and Drive Forms still work** |

<details>
<summary><b>Two more from the very end of the game (spoilers!)</b></summary>

| | |
|---|---|
| ![The Roxas fight with one of our own outfits](docs/images/edustries/weddie-boss.jpg) | ![Riku and Sora against Final Xemnas](docs/images/edustries/riku-xemnas.jpg) |
| **The Roxas fight, with Shizue as the boss** | **Final Xemnas: player 2 plays Riku** |

</details>

Player 1 is Samurai, player 2 is Shizue. Their looks are private model mods and **not part of this mod**: without them, player 2
looks like Sora.

## What this build adds

**One shared screen**
- Both players on one screen by default. F8 still splits it, and `split_auto=1` brings back the automatic split.
- Split side by side, or top and bottom with the view zoomed out: **F5** swaps while the screen is split.
- A marker at the screen edge shows where player 2 is while out of view.
- Player 2's menu shows only while they pick magic, items or a form.

**Player 2 is a full player**
- Same level, gear, items and abilities as player 1, copied on every join and every new area.
- At 0 HP player 2 goes down and gets back up after 15 seconds, or right away when healed. No game over.
- Healing one Sora heals the other.
- Aims at their own target.
- Limits, team Limits and their button presses work for player 2. So do reaction commands offered by player 2's own moves.
  Whoever starts a team Limit gets its Triangle presses.
- Cerberus can bite either player. The one he holds gets Evade, Jump and Dog Paddle.
- Both players can be in a Drive Form at the same time, where the game has enough memory for it.
- **Player 2 can have a model of their own**, in every world and form, while player 1 stays Sora: [how to](player2-models/README.md).
- Optional: one of Sora's world outfits for player 2 (`p2_look`), and a voice of their own (`p2_voice`).

**The final boss (spoiler: Final Xemnas)**
- Player 2 plays Riku in that fight, because the fight needs him to finish.
- Riku aims at the nearest enemy and chains his attacks. Player 2 also does the rescue.

**Crashes fixed**
- Changing the Keyblade with player 2 around.
- Magic effects that are already gone.
- A second Drive Form after entering an area in one.
- The follow-up press in Goofy's shield throw team attack.

## Boss Picker

[![The Boss Picker window](docs/images/edustries/boss-picker.png)](boss-picker/README.md)

Pick a boss from a list and you two are in the fight a few seconds later, with a rematch key, a refill, and faster bosses if you want to
suffer. It copies your save first. **[How to use the Boss Picker](boss-picker/README.md)**

Playing alone? The Boss Picker also has **[its own page](https://github.com/The-Samurai-edustries/kh2-boss-picker)** and works without this mod.

## Good to know

- This is an alpha (version **0.47-edustries.59**), so save often.
- Player 2 no longer needs a party member: they are there in the fights where Sora is alone too (Twilight Thorn, Axel, Sephiroth, Roxas,
  Luxord, Xemnas), and in shops and towers. Not on the carpet (Genie Jafar), in vehicles or in Atlantica. `p2_always=0` in `kh2coop.ini`
  turns it off. The idea has a proper thank-you under "Who made this".
- Riku has no Dark Aura for player 2 yet.
- Tested on one PC, with the Steam version named below. Other setups may behave differently.
- Bots played all 56 boss fights, with player 2 wherever player 2 can join, on builds .46 and .47. Build .48 only changed the Final Xemnas fight and
  who can start a team Limit. Build .49 only adds player 2's own models, and .50 has them ready in every area.
  Build .51 fixes player 2's Triangle during team Limits and in Cerberus' bite, and .52 makes
  player 2's HP gauge smaller (`p2_gauge_scale` in `kh2coop.ini` sets the size, 1.0 = as big as player 1's).
  Build .53 brings back player 1's own view in split screen (**F8**). Build .54 lets player 2 play without a party member, and hides
  the lock-on reticle and player 2's HP gauge in cutscenes. Build .55 adds a top and bottom split: **F5** swaps while the screen is split
  (`split_layout`, `split_zoom` and `split_hud_scale` in `kh2coop.ini`). Build .56 fixes two crashes, and .57 finds player 2's own models in
  more setups. Build .58 fixes a crash when both players have a mod and player 1's changes Sora's moves. Build .59 fixes a crash when an
  area loads while player 2 is in a Drive form.

## Get it

**Rather watch? [The setup video](https://youtu.be/xVazhVHA-Zs)** shows every step in 3 minutes: install, joining and split screen.

1. **[Download the latest version](https://github.com/The-Samurai-edustries/kh2_screensplit_multyplayer/releases/latest)** (`KH2-Co-op-....zip`) and unzip it.
2. Close the game. Copy the 3 files from `copy into the game folder` into the folder that has `KINGDOM HEARTS II FINAL MIX.exe`
   (Steam: right-click the game, *Manage*, *Browse local files*).
3. Start the game. Player 2 holds **LB + RB** (L1 + R1) for one second to join.

PlayStation controllers need Steam Input switched on for the game. To remove the mod, delete `dinput8.dll` and everything that starts with `kh2coop`.

**Rather build it yourself?**

```bat
git clone --recursive -b edustries https://github.com/The-Samurai-edustries/kh2_screensplit_multyplayer.git
```

Then follow [Building from source](#building-from-source) below. All settings are explained in
[`dist-template/kh2coop.ini`](dist-template/kh2coop.ini).

Please report problems with this build here, not to AlphaReisa.

## Who made this

- **AlphaReisa**: the original mod, and the reason any of this exists.
- **Samurai (E-Dustries)**: this build, December 2026, made with Claude.
- **Shizue**: player 2, and the one who finds the bugs.

**Thanks to**

- **TCM-Murray**, whose [online co-op mod](https://github.com/TCM-Murray/Kingdom-Hearts-II-Coop-Multiplayer) (GPL v3) shows player 2 in the fights
  Sora has to do alone. Seeing that made us try it in split screen. We took the idea and wrote our own code. Want to play online? Go look at theirs.
- **Tsuda Kageyu** and **Vyacheslav Patkov**, for MinHook and its disassembler, which this mod runs on ([notices](THIRD_PARTY_NOTICES.md)).

> *AI helped make this mod, go make better ones.*

Same license as the original: GPL v3. Take it, change it, make it better.

---

*Below is AlphaReisa's original README. Where it differs from the list above, the list above is right for this build.*

# KH2FM Split-Screen Co-op

**Local two-player split-screen co-op for KINGDOM HEARTS II FINAL MIX (PC, Steam).**
Player 2 joins with a second controller and plays a **second Sora** — a real Sora built by the game itself,
with their own camera, HP/MP gauge, command menu, magic, items and Drive Forms.

![Split screen: player 1 with Goofy on the left, player 2's Sora in Valor Form on the right](docs/images/split-screen.jpg)

*Kingdom Hearts has been one of my favourite series for years, and I always wished I could play KH2 side by
side with a friend — two Keyblades, one couch. This mod is my way of giving something back to the community
that has kept these games alive. I hope you enjoy it as much as I enjoyed making it.* ❤️

> **Status: alpha.** It is playable, but some situations still crash the game (see
> [Known issues](#known-issues)). Save often.

## Features

- **Drop-in / drop-out:** hold **LB + RB** for one second on the second controller to join or leave.
  The controller rumbles to confirm (1 s on join, 2 s on leave). Goofy turns into player 2's Sora in place,
  and back when player 2 leaves.
- **Split screen** with two full cameras; it turns on by itself when player 2 joins and when player 2's Sora
  is in the area. Player 2's right stick orbits camera 2, and their Sora moves relative to camera 2.
- **Independent controls:** each controller drives only its own Sora (Steam Input's virtual duplicate
  controllers are detected and handled).
- **Player 2's own HUD:** HP/MP/Drive gauge and command menu (Attack, Magic, Items, Drive, …) in the right
  half of the screen.
- **Player 2's own data:** HP, MP and Drive/Form gauges are kept separately from player 1's; nothing mixes on
  zone loads or save points.
- **Magic** for both Soras, each with its own spell effects, so both can cast the same spell without breaking
  each other's.
- **Drive Forms** for both Soras. One Form at a time between the two players (the game keeps only one Form
  model in memory). Player 2's Sora stands in for Goofy, so player 1 keeps access to every Form; player 2's
  Forms absorb nobody. Each Sora keeps its own Form across zone changes.
- **Items:** "use on self" and party-member targets work for player 2.

## Video

[![Watch the mod in action on YouTube](https://img.youtube.com/vi/oKtC4CeLrDs/maxresdefault.jpg)](https://youtu.be/oKtC4CeLrDs)

## Screenshots

| Fighting together | Drive Forms for both Soras |
|---|---|
| ![Both Soras fighting Shadows in split screen](docs/images/combat.jpg) | ![Player 2's Sora in Valor Form with its own command menu (Revert)](docs/images/drive-forms.jpg) |

## Requirements

- KINGDOM HEARTS -HD 1.5+2.5 ReMIX- on **Steam**, KINGDOM HEARTS II FINAL MIX
  (tested with the Steam release `KINGDOM HEARTS II FINAL MIX.exe`, SHA-1 `2548f1191fe6587a34947952763ce6bb4f3b5c1a`).
- Two XInput controllers (Xbox controllers, or any controller through Steam Input).
- Works alongside OpenKH / Panacea mods and LuaBackend. **Not tested with the randomizer (GoA ROM).**

## Installation

1. Download the latest release and extract it.
2. Copy `dinput8.dll` and `kh2coop_core.dll` (and optionally `kh2coop.ini`) into the game folder, next to
   `KINGDOM HEARTS II FINAL MIX.exe`
   (usually `...\steamapps\common\KINGDOM HEARTS -HD 1.5+2.5 ReMIX-`).
3. Start the game as usual. The mod writes a log to `kh2coop.log` in the game folder.

To uninstall, delete `dinput8.dll`, `kh2coop_core*.dll`, `kh2coop.ini` and `kh2coop.log`.

## How to play

| Action | Input |
|---|---|
| Player 2 joins / leaves | Hold **LB + RB** for 1 second on the second controller |
| Player 2 camera | Right stick of the second controller |
| Toggle split screen by hand | **F8** (keyboard, game window focused) |
| Swap side by side / top and bottom | **F5** (while the screen is split) |

Player 2's Sora is there in nearly every area, with or without Donald and Goofy. Not in Atlantica, on the carpet or in vehicles.
With `p2_always=0` player 2 only appears where the game brings the party, as in the original mod.

## Configuration

`kh2coop.ini` (optional, next to the game exe):

```ini
[keys]
split=F8        ; toggle split screen by hand
split_layout=F5 ; side by side or top and bottom, while split

[coop]
second_sora=1   ; 1: player 2 plays a second Sora (default), 0: player 2 controls Goofy (legacy)
```

## Known issues

- Some scripted fights with special cameras cancel the split screen until the fight ends.
- Talking to some characters with the split screen on can crash the game; turning the split screen off
  (F8) before the conversation avoids it. Under investigation.
- When both Soras cast Reflect at the same time only one barrier is shown.
- After a game over and continue, player 2 keeps its previous Drive Form.
- Summons for player 2 are untested.

Bug reports are welcome: please attach `kh2coop.log` from the game folder.

## Building from source

Requirements: Visual Studio 2022 Build Tools (MSVC x64).

```bat
git clone --recursive https://github.com/AlphaReisa/kh2_screensplit_multyplayer.git
cd kh2_screensplit_multyplayer
src\kh2coop\build.bat loader   :: build\dinput8.dll   (the loader; copy it to the game folder once)
src\kh2coop\build.bat          :: build\kh2coop_core.dll (the mod)
src\kh2coop\build.bat debug    :: mod with diagnostics (watchpoints, crash log, extra logging)
python src\tools\package.py    :: release zip in dist\
```

The loader hot-reloads the mod: when `kh2coop_core.dll` changes it unloads the old one (player 2 leaves
first) and loads the new one, without restarting the game. By default it loads `kh2coop_core.dll` from the
game folder; for development, put the full path of your build output in `kh2coop_core_path.txt` in the game
folder.

### Project layout

| Path | Contents |
|---|---|
| `src/kh2coop/loader.cpp` | `dinput8.dll` proxy: forwards DirectInput8 and hot-reloads the core |
| `src/kh2coop/core.cpp` | core entry: installs the modules and runs the per-frame tick |
| `src/kh2coop/common.*` | logging, address translation, signature-checked hooks, keys, config, persistent state |
| `src/kh2coop/game.*` | engine interface (named offsets, game functions, handle codec) |
| `src/kh2coop/split.cpp` | split screen and camera 2 |
| `src/kh2coop/input.cpp` | player 2 input (join/leave, XInput, the game's input layer) |
| `src/kh2coop/party.cpp` | the second Sora: spawn, live Goofy swap, save data, Drive Forms |
| `src/kh2coop/looks.cpp` | player 2's own models (`P2_*.mdlx`) |
| `src/kh2coop/cmdmenu.cpp` | player 2's command menu |
| `src/kh2coop/hud.cpp` | player 2's HP/MP gauge |
| `src/kh2coop/magic.cpp` | player 2's magic effects |
| `src/kh2coop/friend.cpp` | legacy mode: player 2 controls Goofy |
| `src/kh2coop/debug.cpp` | diagnostics (debug builds only) |
| `src/tools/` | live analysis tools (Python / PowerShell) |
| `research/` | reverse-engineering notes (Spanish) and Ghidra scripts |

The design rule of the project is to work **through the game's own systems** (its constructors, spawn
paths, HUD, menus and data) rather than overlays or imitations; `research/NOTES.md` documents every address
and finding.

## License

Copyright (C) 2026 AlphaReisa.

This program is free software: you can redistribute it and/or modify it under the terms of the
**GNU General Public License v3.0** (see [LICENSE](LICENSE)). Contributions and forks are welcome; derived
versions must stay open source under the same license.

Third-party components (MinHook, BSD 2-Clause) are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

KINGDOM HEARTS is a trademark of Disney Enterprises, Inc. and Square Enix Co., Ltd. This is an unofficial
fan project, not affiliated with or endorsed by Disney or Square Enix. It contains no game code or assets;
you need a legally owned copy of the game.
