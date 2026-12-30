## 1.2.6-alpha
- Levels load faster now, this can be turned off in the settings
- The objects of a level are created while its page is open, so there is a lot less left to load after pressing play
- Fixed levels taking twice as long to load with some other mods installed
- Shaders are now prepared while the game is starting, so the first level after an update doesn't take a lot longer anymore
- Fixed other mods not being able to find the progress bar and the percentage label
- Fixed objects being out of place after their group has been scaled up a lot
- Fixed bright and dark patches in levels with shader triggers
- Fixed animated objects sometimes showing the wrong image for one frame
- Fixed the back of some portals having the wrong color
- Fixed the order of overlapping objects in groups that move before they get on the screen

## 1.2.5-alpha
- Fixed area triggers with a negative offset moving objects the game doesn't move
- Fixed rotated objects showing up slightly too late or too early at the edges of the screen
- Fixed groups that turn slowly far into a level being slightly out of place
- Fixed mirror portals not always putting back the rotation of objects that have been turned by more than half a turn

## 1.2.4-alpha
- Fixed objects near the right edge of the screen being slightly out of place while the camera zooms
- Fixed the glow of objects that were black when they came onto the screen
- Fixed layering issues between objects that are turned on while they're already on the screen
- Fixed the rotation of objects after a custom enter effect has been stopped
- Fixed blending objects showing up one frame too early after an area tint

## 1.2.3-alpha
- Fixed the detail part of some blocks showing up behind the blocks next to them
- Fixed groups with triggers in them ending up in the wrong place after a silent move trigger
- Fixed speed portals moving sideways with their groups

## 1.2.2-alpha
- Changed the name of the mod in the mod list

## 1.2.1-alpha
- New versions are now downloaded when the game starts, this can be turned off in the settings

## 1.2.0-alpha
- Rewrote the renderer, the game now takes care of all the triggers itself
- Added support for area, advanced follow and follow player Y triggers
- Added enter effects, edge fading, skewing and mirror portals
- Area triggers and custom enter effects are now handled by the GPU
- Animated objects are now drawn by the GPU
- This version has its own id now, so updates of the original mod don't replace it
- Added a button to the pause menu, it opens a popup where Bismuth and the debug tools can be turned on and off
- Removed the warning at the start of every level
- Fixed particles, animated objects, labels, coins, keys and breakable blocks
- Fixed rotating objects with a detail color
- Fixed HSV pulses, pulse order and the lighter color channel
- Fixed layering issues between objects
- Fixed decoration disappearing with start positions and checkpoints
- Fixed the level showing up behind the end screen
- Fixed objects disappearing near the edges of the screen while the camera is rotated and with some shaders
- Colors, pulses, HSV and opacity now end up with exactly the same values as in the game
- Fixed objects being slightly out of place when a group is scaled up a lot or rotated far into a level
- Fixed objects fading at the edges of the screen in levels that turn enter effects off
- Fixed objects being too transparent when they have the same group twice
- Fixed the parts of an object splitting up for a moment at the end of an enter effect
- Animated objects and black objects now show up again at exactly the same time as in the game
- Fixed the size and the color of the back of teleport portals
- Fixed big, scaled and rotated objects fading too early or too late at the edges of the screen
- Fixed objects staying visible for a moment right outside of the screen
- Fixed custom enter effects being rotated by one degree
- Fixed blending being used for blocks that never blend
- Fixed objects that are rotated by a group staying rotated after a mirror portal
- Fixed area fade effects while the game is paused
- Fixed the color of portals and other objects when the back of a portal is on the screen before them
- Fixed the glow of objects that turn black while they are blending
- Fixed the opacity of some child sprites being slightly off
- Fixed a few decoration objects staying visible for too long at the edges of the screen
- Fixed objects jumping to another enter effect when the level changes it while they are still moving
- Fixed a crash in difference mode
- Difference mode now writes down which objects look different, together with images of the worst places
- Greatly reduced CPU usage and loading times
- Restarting is faster in levels with a lot of objects
- Parts of the level that are far away from the screen get skipped in huge levels
- The transparent parts around all sprites get left out now, the edges of spikes don't look jagged anymore
- Fixed a lag spike when pressing P
- Fixed possible crashes when a level is opened before the previous one is gone and in levels with invalid groups
- Fixed a memory leak when leaving a level
- Removed the core count setting, OpenCL isn't needed anymore

## 1.1.1-alpha
- Optimized scale trigger logic
- Fixed lag frames caused by blending changes by predicting them

## 1.1.0-alpha
- Added scale trigger support
- Fixed scaling keyframes
- Fixed silent move triggers
- Added small compute shader optimizations

## 1.0.4-alpha
- Fixed glow LBG and glow not being affected by HSV
- Fixed blending objects sometimes being incorrectly layered
- Fixed bugs with rotating objects

## 1.0.3-alpha
- Fixed invisible object not having perfect opacity

## 1.0.2-alpha
- Fixed lighter color channel
- Fixed disable rotation
- Fixed problem P key isn't being registed

## 1.0.1-alpha
- Removed warning notification when running with Bismuth disabled

## 1.0.0-alpha
- Added advanced object culling & processing compute shader
- Ported to 2.2091
- Many bug fixes

## 0.1.0-alpha
- Added rotate trigger support
- Added follow trigger support
- Added shader sprite optimization
- Added seperate batch node optimization
- Added index culling optimization
- Fixed Intel (and AMD?) GPU crashes

## 0.0.1-alpha.1
- Added renderer
- Added color trigger support
- Added alpha trigger support
- Added move trigger support
- Added toggle trigger support
- Added object HSV
- Objects now rotate
- Pulsating objects now pulse to audio scale