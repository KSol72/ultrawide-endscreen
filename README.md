<img src="logo.png" width="120" alt="Ultrawide Endscreen logo">

# Ultrawide Endscreen

A [Geode](https://geode-sdk.org) mod for Geometry Dash. It makes the end of a level look right when you play on an ultrawide monitor and crop your recording to 16:9 afterwards.

Normally the end wall sticks to the right edge of your screen. On a 21:9 or 32:9 monitor that is far outside a 16:9 crop, so the ending looks off-center in the final video. This mod lets the camera keep going past the wall, so the middle of your screen shows what a 16:9 monitor would show. The camera also stops at the same height as on a 16:9 monitor, even when you fly up or down at the very end.

Only the camera changes. Gameplay, percentages and completion are not affected.

## Settings

| Setting | What it does |
|---|---|
| Recording Aspect Ratio | The shape you crop your videos to: 16:9, 16:10, 4:3 or 21:9 |
| Wall Nudge | Fine-tunes where the end wall stops |
| Entirely Black | Makes everything past the wall black |
| Your Image | Puts your own PNG, JPG or GIF past the wall, outside the crop |
| Image Size, Image Position | How big your image is and where it sits |

Platformer levels have no end wall, so nothing changes there. GIFs are played by ImagePlus, which loads all of their pictures at once, so very long and big ones need a lot of memory.

## Install

You need Windows, Geometry Dash 2.2091, Geode 6.2.0 or newer, and the mod [ImagePlus](https://geode-sdk.org/mods/prevter.imageplus) 1.2.3 or newer.

1. Get ImagePlus from Geode's mod list in the game.
2. Download the `.geode` file of this mod from [Releases](../../releases).
3. Put it in the `geode/mods` folder inside your Geometry Dash folder.
4. Restart the game.

## Code

[HOW_IT_WORKS.md](HOW_IT_WORKS.md) explains every file and every hook.

## Made with AI

The code and icon were made with AI (Claude by Anthropic), based on the ideas and feedback of KSol72.

## Contact

Found a bug? Open an [issue](../../issues) or message **KSol** on Discord.
