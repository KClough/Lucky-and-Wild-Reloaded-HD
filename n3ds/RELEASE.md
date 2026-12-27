Four Namco arcade games for the New Nintendo 3DS with stereoscopic 3D on the top screen (3D slider): a work in progress, based on [LUCKYnWILD's Lucky & Wild Reloaded HD](https://github.com/LUCKYnWILD/Lucky-and-Wild-Reloaded-HD). **No game data is included**, and none of the games' program code: it is read from your own ROM set while you play.

You need a New 3DS, New 3DS XL or New 2DS XL with custom firmware. The original 3DS / 3DS XL / 2DS has not been tested. For sound you also need `/3ds/dspfirm.cdc` (dumped with DSP1).

Each game comes twice; pick one:

- `.cia` puts the game on the HOME menu: install it with FBI
- `.3dsx` starts from the Homebrew Launcher: copy it to `/3ds/`

Both read your own MAME ROM sets (zip files) from the SD card:

| Game | Files | Folder |
|---|---|---|
| Steel Gunner | `sgunner.zip`, `namcoc65.zip` | `/3ds/sgunner/` |
| Steel Gunner 2 | `sgunner2.zip`, `namcoc68.zip` | `/3ds/sgunner2/` |
| Burning Force | `burnforc.zip`, `namcoc65.zip`, `ordyne.zip` | `/3ds/burnforc/` |
| Lucky & Wild | `luckywld.zip`, `namcoc68.zip` | `/3ds/luckywld/` |

One player only. START inserts a coin and starts; START+SELECT quits. The other controls are in the [Steel Gunner and Burning Force notes](https://github.com/KClough/Lucky-and-Wild-Reloaded-HD/blob/steel-gunner/n3ds/STEEL-GUNNER.md#controls) and the [Lucky & Wild notes](https://github.com/KClough/Lucky-and-Wild-Reloaded-HD/blob/steel-gunner/n3ds/README.md#controls).

What has been tested:

- On a New 3DS: the `.cia` of all four games installs and plays well. The `.3dsx` files from this release have not been tried on a console.
- In the Azahar emulator: all four at full speed with the 3D slider up, with the same RAM contents as the translated builds.

None has been played from start to finish. Please report problems as [GitHub issues](https://github.com/KClough/Lucky-and-Wild-Reloaded-HD/issues).
