# DirectADS

Aiming in first person goes straight to the sights. A small ViceHook plugin for GTA VI story mode, game build 1.0.2.1.

- **Aim goes to the sights at once**, on iron sights and scopes. No more aiming first and then pressing `C`.
- **`C` goes to the other aim**, and back. It uses the key your port has set for the right stick click.
- **The weapon moves straight to the sights**, without the animation that raises it first.
- **The zoom is smooth** going in and out.

Third person, vehicles and other characters are left alone.

## Install

You need [ViceHook](https://github.com/0x000NULL/vicehook). Tested with ViceHook 0.36.0 on VODKA-Continued.

1. Close the game.
2. Put `DirectADS.asi` and `DirectADS.ini` in your port's `mods` folder, next to `ViceHook.dll`.
3. Start the game. A message says that DirectADS is on.

To remove it, close the game and delete both files.

## Settings

Edit `DirectADS.ini`, then press `Insert` in the game to load it again.

| Setting | Default | What it does |
| --- | --- | --- |
| `Enabled` | 1 | 0 brings back the game's normal aiming |
| `SmoothZoomMs` | 140 | About how long the zoom takes, in milliseconds. 0 turns smoothing off |
| `SkipRaise` | 1 | 0 brings back the animation that raises the weapon first |

## Good to know

- It changes 26 bytes of the running game's memory. It never writes to game files or saves.
- It checks the game's code first. If a part is different, for example after an update, it leaves that part alone and says so in `ViceHook.log`.
- It has only been tried on VODKA-Continued. Other ports that run ViceHook may work.
- With FSR frame generation on, the marker in red dot sights can glitch. That comes from the generated frames, not from this mod. Turning frame generation off fixes it.
- The code was written with AI help (Claude) and tested in the game by a player.

## Build

With MinGW-w64 (g++) and a POSIX shell:

```sh
sh build.sh                      # builds dist/DirectADS.asi
sh build.sh path/to/image.dll    # also tests it against your own copy of the game's program image
```

The tests run the game's own code from your copy, without starting the game. No game files are included here.

## Licence

MIT. Not affiliated with Rockstar Games, Take-Two Interactive, or the makers of ViceHook and VODKA-Continued.
