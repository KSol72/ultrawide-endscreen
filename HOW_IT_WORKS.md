# How Ultrawide Endscreen works

This explains the code for someone who is new to C++. The code itself was written by an AI (Claude).

## The idea in one paragraph

At the end of a level, the camera stops when the end wall reaches the right edge of the screen. On an ultrawide monitor that edge is far outside the middle 16:9 part that ends up in the recording. This mod lets the camera go a bit further, until the wall is at the right edge of the 16:9 part. That opens a gap on the right that only the player sees, and the mod can fill it with black or with an image.

## Words you need

- **Function**: a piece of code with a name, like `updateCamera`.
- **Hook**: Geode lets a mod put its own function in front of one of the game's functions. In the code, a hook looks like `class $modify(PlayLayer) { ... }`. Writing `PlayLayer::resetLevel();` inside it runs the original.
- **Node**: anything that can be on the screen. Nodes are inside other nodes, and a node moves together with the one it is in.
- **Z order**: which node is in front. Higher numbers are in front of lower ones.
- **Crop**: the middle part of the screen that is left in the recording.
- **Level units**: the game's own measure inside a level. One block is 30 units.

## The files

| File | What it does |
|---|---|
| `src/main.cpp` | The hooks, and the nodes for the black area and the image |
| `src/EndWall.hpp` | Only math: when does the game decide how high the end wall is |
| `src/Placement.hpp` | Only math: where the image and the black area go |
| `src/LevelSpace.hpp` | A node that is drawn at a place in the level, but in front of everything in it |
| `mod.json` | Name, version, settings, and which other mods this one uses |
| `CMakeLists.txt` | Tells the compiler what to build |
| `.github/workflows/build.yml` | Builds the mod on GitHub |
| `.github/workflows/platforms.yml` | Started by hand: tries to build the mod for Mac, iOS and Android |

## Every hook

| Hook | Why it is needed |
|---|---|
| `GJBaseGameLayer::updateCamera` | The function in which the game decides where the camera stops. Moves that limit |
| `PlayLayer::updateVisibility` | The function in which the game shows the end wall and sets its height. An ultrawide screen sees the wall earlier than a 16:9 one, so it would get another height. The mod sets it again when the 16:9 part comes near the wall |
| `PlayLayer::playEndAnimationToPos` | The camera glides to this position when the level is beaten. Corrects its height if the level ends before the 16:9 part came near the wall |
| `PlayLayer::resetLevel` | Forgets what was remembered about the wall when a new attempt starts |

Every hook calls the original every time.

## The temporary change in `updateCamera`

The game calculates the limit as "level length minus the visible width". It does that in the middle of a long function, and there is no variable for the limit itself. So the mod makes `m_levelLength` bigger, runs the game's function, and puts the exact old value back.

This is safe because:

- The percentage uses the same variable, but isn't calculated inside `updateCamera`.
- Nothing can come in between, because the game does all of this on one thread.
- The hook uses `Priority::VeryLate`, which means it runs closest to the game's own code. Other mods' `updateCamera` hooks run around it and only see the real level length.

## The image

`WallImage` uses `LazySprite`, a part of Geode that opens pictures in the background so that the level doesn't stutter. Geode can't open GIFs. The mod ImagePlus adds that to the game for all mods, so the same few lines work for PNG, JPG and GIF, with and without transparency. If the file can't be opened, `LazySprite` calls a function with the reason, and the mod shows a message.

The image is never bigger than the gap, so it can't get into the recording.

## Other mods it uses

| Mod | Needed? | Why |
|---|---|---|
| ImagePlus | Yes | Opens and plays GIFs. Older versions of this mod did that with a lot of their own code |

## What could break it

- **A Geometry Dash update** that changes how the camera limit is calculated.
- **A mod that also moves the camera at the end of a level.** Both would change the same thing, and the result would depend on which one runs last.
- **Very big GIFs.** ImagePlus loads every picture of a GIF at once.

## Questions a reviewer could ask

**Can this be used to cheat?**
No. It shows a bit of space behind the end wall, where the level is already over. The player, the percentage and the end of the level stay the same.

**Why not move the camera after `updateCamera` instead?**
The game limits and smooths the camera inside that function. Moving it afterwards would skip the limit, and the smooth movement would start from the wrong place in the next frame.

**What is `getHiddenWidth` for?**
It says how much of the screen is not in the recording. On a normal 16:9 monitor it is 0, and then every hook only runs the original.

**What are `Z_ORDER` 3 and `BEFORE_LEVEL` -2?**
The game puts the level and its ground at -1 to 2, and the "Level Complete" text at 9. So 3 is in front of the level but behind the text, and -2 runs before the level is drawn.

**Why does the trail have to be removed?**
The icon flies into the wall and fades out there. Its trail stays, but normally it is outside the screen. With the camera further to the right, it would be visible.

**Why does the code count image versions?**
The setting can be changed while a level is open. The node compares its number with the current one before it is drawn, and loads the new image if they differ.

**What happens in platformer levels?**
They have no end wall (`m_endPortal` is empty), so the mod does nothing.

**What does `Ref<CCNode> const keep = image` do?**
A node is deleted when nothing uses it anymore. While the image moves from one parent to another, `Ref` keeps it alive.
