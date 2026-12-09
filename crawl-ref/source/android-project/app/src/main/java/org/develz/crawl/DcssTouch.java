package org.develz.crawl;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.ViewConfiguration;

import org.libsdl.app.SDLActivity;

/** Routes each touchscreen sequence according to where the first finger lands. */
public final class DcssTouch {
    public static final String WHEEL = "touch_wheel";
    public static final String BAR = "touch_quick_bar";
    public static final String WHEEL_SIZE = "touch_wheel_size";
    public static final String BAR_SIZE = "touch_bar_size";
    public static final int DEFAULT_ICON_SIZE = 100;
    public static final int DEFAULT_WHEEL_SIZE = 150;
    public static final String SLOTS = "touch_wheel_slots";
    public static final String DEFAULT_SLOTS = "03169572";

    // Shared with tiles_mobile.cc.
    private static final int PLAYFIELD = 0, PLAYER = 1, QUICK_BAR = 2, KEYS = 3, SKILLS = 4;
    private static final int START = 0, MOVE = 1, RELEASE = 2, CANCEL = 3;
    private static final int NO_DIRECTION = -1;
    private static final int REPEAT_DELAY_MS = 400, REPEAT_INTERVAL_MS = 110;
    private static final int[] DIRECTIONS = {
        KeyEvent.KEYCODE_F6, KeyEvent.KEYCODE_F9, KeyEvent.KEYCODE_F8,
        KeyEvent.KEYCODE_F7, KeyEvent.KEYCODE_F4, KeyEvent.KEYCODE_F1,
        KeyEvent.KEYCODE_F2, KeyEvent.KEYCODE_F3
    };

    private final Runnable holdWheel = () -> openWheel();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final float slop, swipeDistance, wheelDistance, keyboardDistance, edgeSize;
    private boolean active, multiTouch, moved, overlay, keyboardEdge, repeated;
    private boolean primaryMouse;
    private int surfaceWidth, surfaceHeight;
    private int owner, direction = NO_DIRECTION;
    private float downX, downY, skillScrollY, scrollY0, scrollY1;

    private final Runnable repeat = new Runnable() {
        @Override
        public void run() {
            if (direction == NO_DIRECTION)
                return;
            sendDirection();
            repeated = true;
            handler.postDelayed(this, REPEAT_INTERVAL_MS);
        }
    };

    public DcssTouch(Context context) {
        float density = context.getResources().getDisplayMetrics().density;
        slop = ViewConfiguration.get(context).getScaledTouchSlop();
        swipeDistance = Math.max(slop * 2, 25 * density);
        wheelDistance = Math.max(slop, 12 * density);
        keyboardDistance = Math.max(swipeDistance, 32 * density);
        edgeSize = 24 * density;
    }

    public static native void configure(boolean wheel, boolean bar, String slots,
                                        int wheelSize, int barSize);
    private static native int zoneAt(float relativeX, float relativeY);
    private static native void postGesture(int phase, int owner, float relativeX, float relativeY);

    public void cancel() {
        if (overlay)
            postGesture(CANCEL, owner, 0, 0);
        clear();
        primaryMouse = false;
    }

    private void clear() {
        handler.removeCallbacks(holdWheel);
        handler.removeCallbacks(repeat);
        active = multiTouch = overlay = moved = repeated = false;
        direction = NO_DIRECTION;
    }

    private int zoneAt(float x, float y, int width, int height) {
        return zoneAt(x / Math.max(1, width), y / Math.max(1, height));
    }

    private void post(int phase, float x, float y) {
        postGesture(phase, owner, x / Math.max(1, surfaceWidth),
                    y / Math.max(1, surfaceHeight));
    }

    private void openWheel() {
        if (active && owner == PLAYER && !overlay) {
            overlay = true;
            post(START, downX, downY);
        }
    }

    public boolean handlePrimaryMouse(MotionEvent event, int width, int height) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            if ((event.getButtonState() & MotionEvent.BUTTON_PRIMARY) == 0
                    || zoneAt(event.getX(), event.getY(), width, height) == PLAYFIELD
                       && event.getY() < height - edgeSize)
                return false;
            onTouch(event, width, height);
            primaryMouse = true;
            return true;
        }
        if (!primaryMouse)
            return false;
        onTouch(event, width, height);
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL)
            primaryMouse = false;
        return true;
    }

    public boolean onTouch(MotionEvent event, int width, int height) {
        float x = event.getX();
        float y = event.getY();
        switch (event.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            cancel();
            active = true;
            downX = x;
            downY = skillScrollY = y;
            surfaceWidth = width;
            surfaceHeight = height;
            owner = zoneAt(x, y, width, height);
            keyboardEdge = owner == KEYS || (owner != PLAYER && owner != SKILLS && y >= height - edgeSize);
            if (owner == KEYS)
                owner = QUICK_BAR;
            if (owner == QUICK_BAR) {
                overlay = true;
                post(START, x, y);
            } else if (owner == PLAYER) {
                handler.postDelayed(holdWheel, ViewConfiguration.getLongPressTimeout());
            } else if (owner == SKILLS) {
                SDLActivity.onNativeMouse(0, MotionEvent.ACTION_MOVE, x, y);
            }
            break;
        case MotionEvent.ACTION_POINTER_DOWN:
            cancel();
            multiTouch = true;
            scrollY0 = event.getY(0);
            scrollY1 = event.getY(1);
            break;
        case MotionEvent.ACTION_MOVE:
            if (multiTouch) {
                if (event.getPointerCount() >= 2)
                    scroll(event);
            } else if (active) {
                update(x, y);
            }
            break;
        case MotionEvent.ACTION_POINTER_UP:
            if (event.getPointerCount() > 2) {
                int lifted = event.getActionIndex();
                scrollY0 = event.getY(lifted == 0 ? 1 : 0);
                scrollY1 = event.getY(lifted <= 1 ? 2 : 1);
            }
            break;
        case MotionEvent.ACTION_UP:
            if (active)
                finish(event, x, y);
            clear();
            break;
        case MotionEvent.ACTION_CANCEL:
            cancel();
            break;
        default:
            break;
        }
        return true;
    }

    private void scroll(MotionEvent event) {
        float y0 = event.getY(0);
        float y1 = event.getY(1);
        float dy0 = y0 - scrollY0;
        float dy1 = y1 - scrollY1;
        scrollY0 = y0;
        scrollY1 = y1;
        if (dy0 * dy1 > 0)
            SDLActivity.onNativeMouse(0, MotionEvent.ACTION_SCROLL, 0, (dy0 + dy1) * 0.05f);
    }

    private void update(float x, float y) {
        float dx = x - downX;
        float dy = y - downY;
        double distance = Math.hypot(dx, dy);
        moved |= distance > slop;
        if (owner == SKILLS && moved) {
            float delta = y - skillScrollY;
            skillScrollY = y;
            SDLActivity.onNativeMouse(0, MotionEvent.ACTION_SCROLL, 0, delta / (2 * slop));
            return;
        }
        if (owner == PLAYER && distance >= wheelDistance)
            openWheel();
        if (overlay) {
            post(MOVE, x, y);
            return;
        }
        if (owner != PLAYFIELD)
            return;

        if (keyboardEdge && dy < 0 && -dy > Math.abs(dx))
            setDirection(NO_DIRECTION);
        else
            setDirection(directionFor(dx, dy, distance));
    }

    private int directionFor(float dx, float dy, double distance) {
        double minDistance = direction == NO_DIRECTION ? swipeDistance : swipeDistance * 0.72;
        if (distance < minDistance)
            return NO_DIRECTION;
        double sector = Math.atan2(dy, dx) * 4 / Math.PI;
        if (direction != NO_DIRECTION
                && Math.abs(Math.IEEEremainder(sector - direction, 8)) < 0.65)
            return direction;
        return ((int)Math.round(sector) + 8) % DIRECTIONS.length;
    }

    private void setDirection(int next) {
        if (direction == next)
            return;
        handler.removeCallbacks(repeat);
        direction = next;
        if (direction != NO_DIRECTION)
            handler.postDelayed(repeat, REPEAT_DELAY_MS);
    }

    private void sendDirection() {
        int key = DIRECTIONS[direction];
        SDLActivity.onNativeKeyDown(key);
        SDLActivity.onNativeKeyUp(key);
    }

    private void finish(MotionEvent event, float x, float y) {
        update(x, y);
        float rise = downY - y;
        if (keyboardEdge && !repeated && rise >= keyboardDistance && rise > Math.abs(x - downX)) {
            if (overlay)
                postGesture(CANCEL, owner, 0, 0);
            SDLActivity.jniKeyboardControl(2);
        } else if (overlay) {
            post(RELEASE, x, y);
        } else if (direction != NO_DIRECTION) {
            if (!repeated)
                sendDirection();
        } else if (!moved && !repeated) {
            int button = event.getEventTime() - event.getDownTime()
                >= ViewConfiguration.getLongPressTimeout()
                ? MotionEvent.BUTTON_SECONDARY : MotionEvent.BUTTON_PRIMARY;
            SDLActivity.onNativeMouse(button, MotionEvent.ACTION_DOWN, downX, downY);
            SDLActivity.onNativeMouse(0, MotionEvent.ACTION_UP, downX, downY);
        }
    }
}
