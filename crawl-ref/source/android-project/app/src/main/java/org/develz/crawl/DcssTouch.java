package org.develz.crawl;

import android.content.res.Resources;
import android.view.MotionEvent;

import org.libsdl.app.SDLActivity;

/**
 * CRAWL mobile UI -- long-press + slide gesture.
 *
 * The native side only understands keyboard and mouse events, so this class
 * turns "hold, then slide" into a synthetic middle-button drag. Everything
 * else (what the radial menu contains, how it is drawn) lives in
 * source/tiles_mobile.cc.
 *
 * Middle button is used because crawl's SDL layer translates it but nothing
 * in the game consumes it.
 */
public final class DcssTouch {

    // How long the finger must rest before a slide counts as a gesture.
    private static final long HOLD_MS = 400L;

    // Minimum travel (dp) after the hold before the wheel opens. Below this
    // the gesture is still a plain long-press, which stays "describe".
    private static final float OPEN_DP = 16f;

    private static float openDist;
    private static boolean opened;
    private static long downTime;
    private static float downX;
    private static float downY;

    private DcssTouch() {
    }

    /**
     * @return true when the event was consumed by the gesture layer.
     */
    public static boolean onTouch(MotionEvent event) {
        if (openDist == 0f)
            openDist = OPEN_DP * Resources.getSystem().getDisplayMetrics().density;

        // Two fingers is scrolling, never a wheel.
        if (event.getPointerCount() > 1) {
            cancel();
            return false;
        }

        switch (event.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            downTime = event.getEventTime();
            downX = event.getX();
            downY = event.getY();
            opened = false;
            return false;

        case MotionEvent.ACTION_MOVE:
            if (opened) {
                send(MotionEvent.ACTION_MOVE, event.getX(), event.getY());
                return true;
            }
            if (event.getEventTime() - downTime >= HOLD_MS
                && dist(event.getX(), event.getY()) > openDist)
            {
                opened = true;
                // Centre the wheel on the point that was held down.
                send(MotionEvent.ACTION_DOWN, downX, downY);
                send(MotionEvent.ACTION_MOVE, event.getX(), event.getY());
                return true;
            }
            return false;

        case MotionEvent.ACTION_UP:
            if (opened) {
                opened = false;
                SDLActivity.onNativeMouse(0, MotionEvent.ACTION_UP,
                                          event.getX(), event.getY());
                return true;
            }
            return false;

        case MotionEvent.ACTION_CANCEL:
            if (opened) {
                cancel();
                return true;
            }
            return false;

        default:
            return false;
        }
    }

    // Release at the wheel centre: the native side reads that as "cancel".
    private static void cancel() {
        if (!opened)
            return;
        opened = false;
        SDLActivity.onNativeMouse(0, MotionEvent.ACTION_UP, downX, downY);
    }

    private static void send(int action, float x, float y) {
        SDLActivity.onNativeMouse(MotionEvent.BUTTON_TERTIARY, action, x, y);
    }

    private static float dist(float x, float y) {
        final float dx = x - downX;
        final float dy = y - downY;
        return (float)Math.sqrt(dx * dx + dy * dy);
    }
}
