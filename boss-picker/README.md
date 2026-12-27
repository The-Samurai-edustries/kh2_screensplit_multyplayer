# KH2 Boss Picker

Pick any boss in Kingdom Hearts II Final Mix from a list and fight it a few seconds later, alone or with two players.
Made to test the co-op mod, but it's just as good for practice or a boss rush with a friend.

Want it without the co-op mod? Get it from **[its own page](https://github.com/The-Samurai-edustries/kh2-boss-picker)**.

![The Boss Picker window](../docs/images/edustries/boss-picker.png)

## What you need

- The co-op mod from this page, **E-Dustries build .46 or newer**, working in your game (Steam version).
- [Python 3](https://www.python.org/downloads/) for Windows. Nothing else to install.
- A save. Any save works, but a strong one with some Drive Forms is more fun.

## How to use it

1. Close Kingdom Hearts II if it's running, and have Steam open.
2. Double-click **`Boss Picker.bat`**. It starts the game and the window. If it can't find the game, it asks you for the folder.
3. Load a save in the game.
4. Pick a boss and press **Fight this boss**. Player 2 joins as always: hold L1 + R1 (LB + RB).

| Key | What it does |
|---|---|
| F9 | same boss again |
| F10 | next boss |
| F11 | boss almost dead |

The window can also refill HP, MP and Drive, make both players unable to die, and speed the bosses up (**Turbo** and **Hyper**).

**Spoilers:** only early bosses are shown at first. Tick "Show later bosses" for all 57 fights, data battles included.

## Your save is safe

- Every start copies your save into `backups` (inside this folder) first.
- If you save the game during a session, the picker asks afterwards whether you want your old save back.
- The game's own files are never changed. The picker puts one small text file in the game folder and removes it when the game closes.

## Good to know

- Some fights are solo in the story, so player 2 can't join them: Twilight Thorn, Axel, Jafar on the carpet, Sephiroth, Roxas, Luxord, and Xemnas
  before the last fight.
- "Sent. It starts when the game is free" means the game is in a loading screen or a scene. It jumps right after.
- It can't jump while you're a mermaid in Atlantica. Leave that world first.
- PC crashed during a session? Nothing to fix, just start the Boss Picker again.

## How it works

`start.py` finds the game, backs up the save and starts everything. `picker.py` is the window: it writes one line to `kh2coop_boss.txt` in the game
folder, and [`boss.cpp`](../src/kh2coop/boss.cpp) in the mod calls the game's own area jump with the boss's room and event number. The mod answers in
`kh2coop_boss_status.txt`. `turbo.py` turns the game's own speed dial for bosses. `bosses.json` is the list: world, room and event number per fight.

By Samurai (E-Dustries), made with Claude. Tested by people and by bots playing the fights.
