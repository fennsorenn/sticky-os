# App text rotation

Host side of the sdk's `STICKY_TEXT_ROT90/180/270` `draw_text` flags (see
`../sdk/dev-notes/modules/sticky_api.md`). Implemented in `apiDrawText`,
`src/seed/AppRegistry.cpp`. No changes to `GfxRenderer`.

## How it works

1. Read r = `(flags & STICKY_TEXT_ROT_MASK) >> STICKY_TEXT_ROT_SHIFT` clockwise quarter
   turns.
2. Switch the `GfxRenderer` orientation to the one r quarter turns further
   (`quarterTurns` / `orientationForTurns`). Orientations as quarter turns from the
   panel's native one:

   | Orientation | Turns |
   |---|---|
   | LandscapeCounterClockwise | 0 (panel native) |
   | PortraitInverted | 1 |
   | LandscapeClockwise | 2 |
   | Portrait | 3 |

3. Map the anchor (x, y) from the current orientation into the new one via panel
   coordinates (`toPanel` / `fromPanel`, which mirror `GfxRenderer::rotateCoordinates`).
   The anchor stays the text's top-left corner.
4. Draw the text upright in the new orientation, then restore the original orientation.

## Caveat

`toPanel`/`fromPanel` duplicate the renderer's rotation math. If `rotateCoordinates`
changes upstream, these must change with it.
