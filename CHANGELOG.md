# Changelog

## 0.2.9

The first release since 0.2. Big battles now run at 24 frames per second on the original 3DS, the game saves by itself, and a rare crash during long loads is gone.

### Speed

Measured on an original 3DS, always in the same large battle, loaded from a save: 20 seconds with a still camera, then 20 seconds of turning it.

| | Before this work | 0.2.9 | Change |
|---|---|---|---|
| Average | 12.6 fps | 24.0 fps | +90% |
| Slowest 5 seconds | 9.4 fps | 23.7 fps | 2.5 times as fast |

24 fps is the most a mission can show, as on PC. "Before" is the unpublished 0.2.8, because this test didn't exist yet when 0.2 came out.

What made the difference:

- People, buildings, ground and the drawing order are handled by code written for the 3DS instead of translated PC code.
- More of the work runs on the second processor core.
- New sprites are added to the picture sheets. The game used to rebuild a whole sheet for each one.
- Memory is flushed directly, without waiting for a system process. That kept the second core busy for about 12 ms in every frame.

### New

- Autosave to slot 8 every 3 minutes, and when the battery gets low. If you had saved there yourself, that save is moved to `save/SLOT8` on the card.
- A SETTINGS page on the bottom screen: autosave, battery saving, a bottom screen that turns itself off, and the frame counter.
- Spells can be switched on and off for charging on the bottom screen.
- A patrol order ends after its second point and an attack order after the first. You can turn the camera while giving them.
- Saving happens in the background, so the game no longer stops for it.

### Fixed

- A crash that could happen when the game stood still for more than 4 seconds, mostly while loading. Version 0.2 has it too.
- Sound effects that came late or not at all in fights.
- Short freezes when a message appeared in a fight.
- Missing music in missions started after the demo had played. This bug is in the original game.
- Loading a save from the bottom screen during a mission.
- Visible stripes in the sky.
- Populous3DS.exe could stop with a certificate error while downloading its tools.

### How it was tested

- The battle above, on an original 3DS, after every round of changes. The numbers come from the last run, which played the battle once and then crashed while loading. That's the crash listed above. 0.2.9 is the same code with the crash fixed, checked in an emulator.
- The rewritten ground code was compared with the original on a PC: 420 recorded calls and 16,040 random ones, with no differences.
- Battle, loading and a normal mission in the Azahar emulator.

### Not tested yet

- 0.2.9 on a New 3DS. The last version played there was 0.2.7.
- A whole campaign with this version.
- 3D on a real console, and any 2DS.
- How much longer the battery lasts with battery saving on.

### Known problem

Loading after a finished level can take more than half a minute on the original 3DS.

## 0.2

The first public release.
