# 23 — Automatic HD art (trial)

Status: trial with Jaguar (`FIGHTR0`) and the stadium (`ARENA0`). No hand-made art, no new dependency. The pack is not
distributed: it is derived from the game's own art.

```
hdtool remaster <resources> <art dir> 4 FIGHTR0 ARENA0
hdtool validate <resources> <art dir> report.txt --asset FIGHTR0
hdtool pack     <resources> <art dir> <compiled pack> --partial FIGHTR0 ARENA0
```

## Three filters

| For | Filter | Why |
|---|---|---|
| Robots, and scene images of 32 pixels or more (the big texts) | Plates (`tools/hdtool/facets.c`): fits straight lines to the steps of the pixels and fills the parts with their own colours | The robots were drawn from flat plates |
| Small scene images (lamps, rings) | Smoothing along edges (`tools/hdtool/remaster.c`) | Round shapes; plates make gems of them |
| Arena backgrounds | The same, but changes smaller than 0.12 per pixel are left alone | Otherwise the texture of the stone turns into worms |

The first version used the smoothing filter for everything, with normal maps made from the outline. That made the robots
look molten: corners went round, and the normal maps blew every part up. Automatic art has no normal maps now.

## Change in the HD renderer

`hd_sprite.frag` carried palette effects over per **original** pixel, so the old steps showed through smooth art.
Now the pilot colour ramps are read from the live palette directly, and other colours use the original pixel nearby whose
colour is most like the art. Reference images with the 2x test pack changed along softened edges only; measured against
the classic picture they are as close as before.

## Known limits

- Small joints (hip, ankle, belt) are made of a few pixels and look angular.
- The big texts have a few splinters in their grey gradients.
- The filter adds no detail that the original does not have.
