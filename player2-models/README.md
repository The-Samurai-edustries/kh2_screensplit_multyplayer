# Give player 2 their own model

Player 2 can look like anyone you have a **Sora model mod** for, and player 1 stays Sora. It works in every world and every Drive Form.

## What you need

- The co-op mod from this page, **E-Dustries build .49 or newer**.
- [OpenKH's Mods Manager](https://openkh.dev/) with Panacea, set up for KH2 (its setup wizard does this).
- A mod that changes how **Sora** looks, for example one that turns Sora into Roxas. Mods that only change another character (the Riku in your
  party, a boss) don't fit, because player 2 moves like Sora.
- [Python 3](https://www.python.org/downloads/) for the easy way.

## The easy way

1. Find the Sora mod's folder: `openkh/mods/kh2/...`. It's the one with a `mod.yml` in it.
2. Drag that folder onto **`Drag a Sora mod here.bat`** (in this folder).
3. A new mod appears next to it, with "(player 2)" at the end of its name. The old one isn't changed.
4. In the Mods Manager, tick the new mod and **untick the old one**, or player 1 wears it too.
5. Press **Build**, start the game, and let player 2 join.

## Example: player 2 as Roxas

With the [Roxas Mod](https://github.com/Napstio/Roxas-Mod) by TieuLink, Napstio, Mikote, Soraiko and Gemini. It has Roxas for every world and every form.

1. In the Mods Manager, click **Mods**, **Install a new mod** and type `Napstio/Roxas-Mod`. It's a big one: about 6 GB on your disk, and player 2's
   copy is another 1 GB.
2. Open `openkh/mods/kh2/Napstio` and drag the folder `Roxas-Mod` onto **`Drag a Sora mod here.bat`**.
3. Back in the Mods Manager, tick **Roxas Mod 3.16 (player 2)**. The number can be newer.
4. Should player 1 stay Sora? Then untick the normal **Roxas Mod**.
5. Press **Build**, start the game, and player 2 holds LB + RB (L1 + R1) to join.

Player 2 gets Roxas' looks and his face next to the health bar. The moves are Sora's, and the mod's menus, texts and story changes stay out.

## Two different mods, one for each player

Make the "(player 2)" copy of the mod for player 2, and tick that copy **and** the normal mod for player 1. For example Roxas on player 1 and a Sora with
other clothes on player 2. Use **build .58 or newer** for this: with older ones the game crashes as soon as player 2 joins, if player 1's mod also
changes Sora's moves, like the Roxas Mod does.

## By hand

It's one rule: **Sora's files start with `P_`, player 2's start with `P2_`.** Copy the mod, then rename its files and folders like this, and do the
same inside `mod.yml`:

| Sora's file | Player 2's file |
|---|---|
| `obj/P_EX100.mdlx` | `obj/P2_EX100.mdlx` |
| `obj/P_EX100.a.us` | `obj/P2_EX100.a.us` |
| `remastered/obj/P_EX100.mdlx/-0.dds` | `remastered/obj/P2_EX100.mdlx/-0.dds` |

## Which file is which look

The name is `P2_EX100` + world + form + `.mdlx`:

| World | | Form | |
|---|---|---|---|
| normal | (nothing) | normal | (nothing) |
| Halloween Town | `_NM` | Valor | `_BTLF` |
| Christmas Town | `_XM` | Wisdom | `_MAGF` |
| Space Paranoids | `_TR` | Master | `_TRIF` |
| Timeless River | `_WI` | Final | `_ULTF` |
| | | Anti | `_HTLF` |
| | | Limit | `_KH1F` |

For example, Valor Form in Halloween Town is `P2_EX100_NM_BTLF.mdlx`. The lion in the Pride Lands is `P2_LK100.mdlx`.

You don't need all of them:

- **No file for a world?** Player 2 wears their normal look there.
- **No file for a form?** Player 2 looks like Sora while in that form.
- **No lion file?** Player 2 is Sora's lion.

## The face next to the health bar

It's a picture in the `.a.us` file that belongs to the model, so `P2_EX100.a.us` is player 2's normal face. Without that file it's Sora's face. For your
own face in the other worlds too, copy `P2_EX100.a.us` and its `remastered` folder to `P2_EX100_NM.a.us` and so on. Use the normal world's version for
that: the other worlds' files cut the picture up differently.

## It doesn't work?

- **Player 2 is still Sora:** press Build again and restart the game. The mod looks for `P2_` files only when the game starts. The file `kh2coop.log` in
  the game folder says how many it found (`p2_look: 7 modelos propios`). From build .57, if it says `0`, the same line names the folder it looked in:
  that should be the `kh2\obj` folder inside OpenKH's `mod` folder, with your `P2_` files in it.
- **Player 2 is Sora only in one area:** walk through a door. The model is loaded with the area.
- **The `p2_look` setting does nothing:** right, player 2's own models replace it.
- **Both players have the look:** the old mod is still ticked.
- **The game crashes when player 2 joins, and player 1 has a mod too:** get build .58 or newer. If it still crashes, send us `kh2coop.log`.
- **The face or hair turns grey when they blink or fight, or the crown is white:** the Sora mod is from before March 2025, when OpenKH changed the order of
  a model's HD pictures. The script spots that and fixes it in player 2's copy, so make the copy again with the newest script. It needs an OpenKH from
  March 2025 or newer. The original mod isn't changed, so player 1 still has the problem.

Please only share models you're allowed to share.
