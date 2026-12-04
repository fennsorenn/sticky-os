#ifdef SEED_APPS

#include "AppHostActivity.h"

#include <Logging.h>

void AppHostActivity::onEnter() {
  Activity::onEnter();
  LOG_INF("APPS", "'%s' to front", app->app->name);
  {
    RenderLock lock;
    seedapps::setCurrent(app);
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
  LOG_DBG("APPS", "event %lu (%ld,%ld) code %lu", (unsigned long)ev.type, (long)ev.x, (long)ev.y,
          (unsigned long)ev.code);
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
  if (mappedInput.wasScreenLongPress(x, y)) dispatch({STICKY_EV_LONG_PRESS, x, y, 0});
  if (mappedInput.wasScreenTapped(x, y)) dispatch({STICKY_EV_TAP, x, y, 0});

  int sx = 0;
  int sy = 0;
  switch (mappedInput.wasSwipe(&sx, &sy)) {
    case MappedInputManager::SwipeDir::Left:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_LEFT});
      break;
    case MappedInputManager::SwipeDir::Right:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_RIGHT});
      break;
    case MappedInputManager::SwipeDir::Up:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_UP});
      break;
    case MappedInputManager::SwipeDir::Down:
      dispatch({STICKY_EV_SWIPE, sx, sy, STICKY_SWIPE_DOWN});
      break;
    default:
      break;
  }

  deliverQueued();
  if (seedapps::redrawPending()) requestUpdate();
}

void AppHostActivity::render(RenderLock&&) {
  const int mode = seedapps::takeRedrawRequest();
  seedapps::beginDraw();
  if (app->app->on_draw) {
    app->app->on_draw();
  } else {
    renderer.clearScreen(0xFF);
  }
  seedapps::endDraw();
  // "Full" uses the half refresh: it clears ghosting at a third of the full waveform's time.
  renderer.displayBuffer(firstRender || mode == 2 ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  firstRender = false;
}

#endif  // SEED_APPS
