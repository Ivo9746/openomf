# 23 — Automatic HD art (trial)

Status: all robots (`FIGHTR0` to `FIGHTR10`) and all arenas (`ARENA0` to `ARENA4`). Menus, portraits and other scenes are
still original. No hand-made art, no new dependency. The pack is not distributed: it is derived from the game's own art.

```
hdtool remaster <resources> <art dir> 4 FIGHTR0 ARENA0
hdtool validate <resources> <art dir> report.txt --asset FIGHTR0
hdtool pack     <resources> <art dir> <compiled pack> --partial FIGHTR0 ARENA0
```

Both `remaster` and `pack` take any number of names.

## Three filters

| For | Filter | Why |
|---|---|---|
| Robots, and scene images of 32 pixels or more (the big texts) | Plates (`tools/hdtool/facets.c`): fits straight lines to the steps of the pixels and fills the parts with their own colours | The robots were drawn from flat plates |
| Small scene images (lamps, rings) | Smoothing along edges (`tools/hdtool/remaster.c`) | Round shapes; plates make gems of them |
| Arena backgrounds | The same, but changes smaller than 0.12 per pixel are left alone | Otherwise the texture of the stone turns into worms |

The first version used the smoothing filter for everything, with normal maps made from the outline. That made the robots
look molten: corners went round, and the normal maps blew every part up. Automatic art has no normal maps now.

### Loose pixels between two parts

Jaguar has plain edges. Other robots have a row of loose dark or light pixels along many edges, which became notches and
beads. A pixel that has at most one like neighbour and lies between two different parts now goes to one of them, also
when its colour is not in between. This runs twice, so that what is left of a short run goes too. Lines stay, and so do
single pixels within one part (rivets). Shades that differ less than 0.24 (was 0.16) flow into each other, so round
limbs have fewer shards.

## Change in the HD renderer

`hd_sprite.frag` carried palette effects over per **original** pixel, so the old steps showed through smooth art.
Now the pilot colour ramps are read from the live palette directly, and other colours use the original pixel nearby whose
colour is most like the art. Reference images with the 2x test pack changed along softened edges only; measured against
the classic picture they are as close as before.

## All robots and arenas: measured

RTX 3060 Ti (8 GB), Release, 1920x1200, all effects on, 4x art.

| | Without pack | With pack |
|---|---|---|
| FPS (144 Hz display), KREISSACK / THROW_INTERRUPT | 144.0 / 144.1 | 143.9 / 142.9 |
| Slowest frame | 8.1 / 7.8 ms | 19.0 / 137.7 ms |
| Most video memory added | 128 / 127 MB | 670 / 1011 MB |
| Whole run | 17.1 / 18.2 s | 17.6 / 18.9 s |

- The pack is 2.6 GB on disk (RGBA8). Block compression would make it about four times smaller, but needs an encoder.
- The slow frame is the sprite texture of an arena, loaded the first time a hazard shows (`ARENA4` is the largest).
- `validate`: every file passes; the warnings are silhouettes of small images that differ in 15% to 23% of their pixels.
- Twelve RECs with nine robots and four arenas give the same state traces as the references. Thorn and Shredder, in an
  AI match each, give the same trace with and without the pack. `ARENA1` has no REC; it was checked in the scene tour.

## Known limits

- Finely ribbed parts (Shadow's and Katana's limbs) and Flail's machinery look coarser and more jagged than drawn.
- Large round shapes are still slightly angular.

- Small joints (hip, ankle, belt) are made of a few pixels and look angular.
- The big texts have a few splinters in their grey gradients.
- The filter adds no detail that the original does not have.
