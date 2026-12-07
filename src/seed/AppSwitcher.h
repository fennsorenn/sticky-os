#pragma once

// seed: quick switching between recently used apps and the reader, like Android's
// gesture bar: a sideways swipe that starts at the bottom edge. Swipe right goes to the
// previous entry, again within a few seconds further back (the order holds still while
// you step through it), swipe left forward again. Works from Home, the reader and apps.
#ifdef SEED_APPS

class Activity;
class ActivityManager;
class GfxRenderer;
class MappedInputManager;

namespace appswitch {

// The app in apps slot `slot` / the reader came to the front.
void noteApp(int slot);
void noteReader();

// Called by ActivityManager before the activity's loop; true when it took the input
// (and maybe started another activity).
bool handleGesture(ActivityManager& manager, GfxRenderer& renderer, MappedInputManager& input, Activity& current);

}  // namespace appswitch

#endif
