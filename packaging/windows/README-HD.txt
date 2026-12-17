OpenOMF HD (unofficial)
=======================

This is an unofficial HD remaster build of OpenOMF, the open source remake of One Must Fall 2097. It plays exactly
like OpenOMF: the fights, the timing, the hit boxes and the tournament are the original ones. What is new is how the
game is drawn, with the OpenGL3-HD renderer:

  - widescreen arenas (16:9, up to 21:9)
  - smooth motion between the game's ticks, at any refresh rate
  - sparks, dust and explosions, and a smoother screen shake
  - arena light, soft shadows and glow
  - embers, sparks, dust and sand in the arenas, and glowing hazards
  - parallax backgrounds, where an HD pack has background layers
  - a sharp HUD at your screen's resolution, in the corners of widescreen
  - HD art from an HD pack, where a pack has it (no HD art is included yet)

The original game data (One Must Fall 2097, released as freeware) is included.


First start
-----------
The game starts with the OpenGL3-HD renderer in a window that fits your screen. If your graphics card cannot run it,
the game uses the classic OpenGL3 renderer instead. Both need OpenGL 3.3.

The HD options are in CONFIGURATION > HD OPTIONS: HD ART, WIDESCREEN, SMOOTH MOTION and HUD (CLASSIC or HD).
HD OPTIONS > EFFECTS has PARTICLES, SHAKE, LIGHTING, SHADOWS, BLOOM, PARALLAX and AMBIENT.
The renderer (API: OpenGL3-HD or the classic OpenGL3), the window size (RES) and FULLSCREEN are in
CONFIGURATION > VIDEO OPTIONS.


Where your files are
--------------------
Settings, saved games, recordings and the log are in %APPDATA%\OpenOMF (type it in the Explorer's address bar).
Uninstalling the game leaves them there; delete the folder to remove them too.

HD packs: put the pack's folder (with atlas.tsv) at %APPDATA%\OpenOMF\hd.


Windows SmartScreen
-------------------
This build is not signed, so Windows may say that it "protected your PC" the first time. Choose "More info" and then
"Run anyway" if you trust where you downloaded it.


Licenses
--------
OpenOMF is MIT licensed (LICENSE). The other LICENSE.* files are those of the libraries it includes.
Source code of this build: https://github.com/Ivo9746/openomf (branches hd/*). OpenOMF: https://github.com/omf2097/openomf
