#ifdef SEED_APPS

#include "AppHostActivity.h"

#include <Logging.h>

#include <algorithm>
#include <string>

#include "activities/ActivityResult.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "SeedFiles.h"
#include "SeedLive.h"
#include <cmath>

uint32_t AppHostActivity::framesShown = 0;
bool AppHostActivity::busy = false;

void AppHostActivity::onEnter() {
  Activity::onEnter();
  LOG_INF("APPS", "'%s' to front", app->app->name);
  {
    RenderLock lock;
    seedapps::setCurrent(app);
    if (restoreTickMs) seedapps::restoreTick(restoreTickMs);
    restoreTickMs = 0;
    if (app->app->on_resume) app->app->on_resume();
  }
  firstRender = true;
  requestUpdate();
}

// ActivityManager calls onExit with the render lock already held (exitActivity); taking it
// again here would deadlock the main loop (the mutex is not recursive).
void AppHostActivity::onExit() {
  if (app->app->on_pause) app->app->on_pause();
  seedapps::setCurrent(nullptr);
  Activity::onExit();
}

void AppHostActivity::dispatch(const sticky_event_t& ev) {
  LOG_DBG("APPS", "event %lu (%ld,%ld) code %lu fingers %lu", (unsigned long)ev.type, (long)ev.x, (long)ev.y,
          (unsigned long)ev.code, (unsigned long)ev.fingers);
  if (queueCount == kQueueSize) {
    LOG_ERR("APPS", "input queue full, event dropped");
    return;
  }
  queue[(queueHead + queueCount) % kQueueSize] = ev;
  queueCount++;
}

// App callbacks run on the main loop; the lock keeps them from overlapping on_draw on the
// render task. Only tried: while a refresh runs, events wait in the queue.
void AppHostActivity::deliverQueued() {
  if (queueCount == 0) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  while (queueCount > 0) {
    const sticky_event_t ev = queue[queueHead];
    queueHead = (queueHead + 1) % kQueueSize;
    queueCount--;
    if (app->app->on_event) app->app->on_event(&ev);
  }
}

void AppHostActivity::trackCircle() {
  constexpr int kStepPx = 12;  // path samples closer than this are jitter
  constexpr float kFullTurn = 6.2831853f;
  // The first step fires a bit short of a full turn (hand-drawn circles often
  // are); the rest of that turn carries over, so every later step is one full turn.
  constexpr float kFirstStep = 0.8f * kFullTurn;
  int x = 0;
  int y = 0;
  const int fingers = mappedInput.screenTouchContacts(x, y);
  if (fingers == 0) {
    if (circle.down && circle.samples > 2) {
      LOG_DBG("APPS", "circle contact: %d samples, %d fingers, turned %d deg", circle.samples, circle.fingers,
              static_cast<int>(circle.total * 57.29578f));
    }
    circle.down = false;
    return;
  }
  if (!circle.down) {
    circle = Circle{};
    circle.down = true;
    circle.fingers = fingers;
  }
  // median of the last 3 raw points
  circle.rawX[circle.rawCount % 3] = x;
  circle.rawY[circle.rawCount % 3] = y;
  circle.rawCount++;
  if (circle.rawCount >= 3) {
    const auto median3 = [](const int* v) {
      return std::max(std::min(v[0], v[1]), std::min(std::max(v[0], v[1]), v[2]));
    };
    x = median3(circle.rawX);
    y = median3(circle.rawY);
  }
  if (circle.rawCount == 1) {
    circle.downX = circle.lastX = x;
    circle.downY = circle.lastY = y;
    return;
  }
  if (fingers > circle.fingers) {
    // A finger joined: the centroid jumps, so start the path again.
    circle.fingers = fingers;
    circle.lastX = x, circle.lastY = y;
    circle.haveHeading = false;
    circle.turned = 0.0f;
    return;
  }
  if (fingers < circle.fingers) return;  // lifting one of several fingers: ignore
  const int dx = x - circle.lastX;
  const int dy = y - circle.lastY;
  if (dx * dx + dy * dy < kStepPx * kStepPx) return;
  circle.lastX = x;
  circle.lastY = y;
  const float heading = atan2f(static_cast<float>(dy), static_cast<float>(dx));
  if (circle.haveHeading) {
    float d = heading - circle.heading;
    if (d > 3.14159265f) d -= kFullTurn;
    if (d < -3.14159265f) d += kFullTurn;
    circle.turned += d;
    circle.total += d;
  }
  circle.samples++;
  circle.heading = heading;
  circle.haveHeading = true;
  // Screen y points down, so a growing angle turns clockwise.
  const float need = circle.circled ? kFullTurn : kFirstStep;
  if (circle.turned >= need || circle.turned <= -need) {
    const bool cw = circle.turned > 0;
    circle.turned += cw ? -kFullTurn : kFullTurn;
    circle.circled = true;
    dispatch({STICKY_EV_ROTATE, circle.downX, circle.downY, cw ? STICKY_ROTATE_CW : STICKY_ROTATE_CCW,
              static_cast<uint32_t>(circle.fingers > 1 ? 2 : 1)});
  }
}

void AppHostActivity::openKeyboardIfRequested() {
  std::string title;
  std::string initial;
  uint32_t maxLen = 0;
  int turns = 0;
  if (!seedapps::takeTextRequest(title, initial, maxLen, turns)) return;
  // The keyboard draws in the renderer's orientation and touch maps through it,
  // so turning the orientation turns the whole keyboard toward the player.
  const GfxRenderer::Orientation base = renderer.getOrientation();
  {
    RenderLock lock;  // not while the app's frame is being drawn
    renderer.setOrientation(seedapps::turnedOrientation(base, turns));
  }
  startActivityForResult(
      std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, title, initial, maxLen, InputType::Text),
      [this, base](const ActivityResult& result) {
        {
          RenderLock lock;
          renderer.setOrientation(base);
        }
        const bool entered = !result.isCancelled;
        seedapps::setTextResult(entered ? std::get<KeyboardResult>(result.data).text : std::string());
        dispatch({STICKY_EV_TEXT, 0, 0, entered ? 1u : 0u, 0});
        firstRender = true;  // the keyboard covered the whole screen
      });
}

void AppHostActivity::loop() {
  if (mappedInput.wasBackGesture()) {
    activityManager.goHome();
    return;
  }

  using B = MappedInputManager::Button;
  if (mappedInput.wasPressed(B::Up)) dispatch({STICKY_EV_BUTTON, 0, 0, STICKY_BTN_UP});
  if (mappedInput.wasPressed(B::Down)) dispatch({STICKY_EV_BUTTON, 0, 0, STICKY_BTN_DOWN});
  if (mappedInput.wasPressed(B::Confirm)) dispatch({STICKY_EV_BUTTON, 0, 0, STICKY_BTN_ACTION});

  int x = 0;
  int y = 0;
  trackCircle();
  if (mappedInput.wasScreenLongPress(x, y)) dispatch({STICKY_EV_LONG_PRESS, x, y, 0});
  // A contact that drew circles ends without a tap or swipe.
  if (mappedInput.wasScreenTapped(x, y) && !circle.circled) dispatch({STICKY_EV_TAP, x, y, 0});

  int sx = 0;
  int sy = 0;
  int swipeFingers = 1;
  MappedInputManager::SwipeDir swipe = mappedInput.wasSwipe(&sx, &sy);
  if (swipe == MappedInputManager::SwipeDir::None) {
    swipe = mappedInput.wasMultiFingerSwipe(swipeFingers, &sx, &sy);
    if (swipeFingers != 2) swipe = MappedInputManager::SwipeDir::None;  // only two-finger swipes
  }
  const uint32_t sf = static_cast<uint32_t>(swipeFingers);
  switch (circle.circled ? MappedInputManager::SwipeDir::None : swipe) {
    case MappedInputManager::SwipeDir::Left:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_LEFT, sf});
      break;
    case MappedInputManager::SwipeDir::Right:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_RIGHT, sf});
      break;
    case MappedInputManager::SwipeDir::Up:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_UP, sf});
      break;
    case MappedInputManager::SwipeDir::Down:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_DOWN, sf});
      break;
    default:
      break;
  }

  if (seedfiles::takeChanged()) dispatch({STICKY_EV_FILES, 0, 0, 0, 0});  // the phone changed files
  for (int id = seedapps::takePendingAlarm(app); id >= 0; id = seedapps::takePendingAlarm(app)) {
    dispatch({STICKY_EV_ALARM, 0, 0, static_cast<uint32_t>(id), 0});
  }
  if (seedapps::takeTick()) {
    dispatch({STICKY_EV_TICK, 0, 0, 0, 0});
    seedlive::noteTickDelivered();
  }
  deliverQueued();
  openKeyboardIfRequested();
  if (seedapps::redrawPending()) requestUpdate();
  busy = queueCount > 0 || seedapps::redrawPending();
}

void AppHostActivity::render(RenderLock&&) {
  const int mode = seedapps::takeRedrawRequest();
  const uint32_t t0 = millis();
  seedapps::beginDraw();
  if (app->app->on_draw) {
    app->app->on_draw();
  } else {
    renderer.clearScreen(0xFF);
  }
  seedapps::endDraw();
  if (seedapps::lockOverlay()) seedapps::drawLock(renderer);  // live sleep between glances
  const uint32_t t1 = millis();
  const bool half = (firstRender && !baselineRestored) || mode == 2;
  baselineRestored = false;
  // "Full" uses the half refresh: it clears ghosting at a third of the full waveform's time.
  renderer.displayBuffer(half ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  firstRender = false;
  framesShown++;
  LOG_INF("APPS", "render %dx%d: draw %lu ms, %s refresh %lu ms", renderer.getScreenWidth(),
          renderer.getScreenHeight(), (unsigned long)(t1 - t0), half ? "half" : "fast",
          (unsigned long)(millis() - t1));
}

#endif  // SEED_APPS
