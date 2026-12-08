package org.develz.crawl;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.HorizontalScrollView;
import android.animation.ValueAnimator;
import android.view.animation.DecelerateInterpolator;

/**
 * HorizontalScrollView that snaps scrolling to child width increments (one button width).
 */
public class SnapHorizontalScrollView extends HorizontalScrollView {

    private final Handler handler = new Handler(Looper.getMainLooper());
    private boolean isFlinging = false;
    private Runnable stopMonitorRunnable;

    // Tuning constants
    private static final float FLING_VELOCITY_BOOST = 1.8f; // multiplier for fling velocity (makes inertial scroll faster)
    private static final int SNAP_DURATION_MS = 120; // snap animation duration in milliseconds
    private static final int STOP_MONITOR_DELAY_MS = 30; // polling interval while waiting for fling to stop

    public SnapHorizontalScrollView(Context context) {
        super(context);
        init();
    }

    public SnapHorizontalScrollView(Context context, AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public SnapHorizontalScrollView(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        setSmoothScrollingEnabled(true);
    }

    @Override
    public boolean onTouchEvent(MotionEvent ev) {
        if (ev.getAction() == MotionEvent.ACTION_DOWN) {
            isFlinging = false;
            if (stopMonitorRunnable != null) {
                handler.removeCallbacks(stopMonitorRunnable);
            }
        }

        boolean handled = super.onTouchEvent(ev);
        int action = ev.getAction();

        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            if (!isFlinging) {
                // Not flinging, snap immediately
                snapToChild();
            } else {
                // Flinging, monitor for stop
                startStopMonitor();
            }
        }
        return handled;
    }

    @Override
    public void fling(int velocityX) {
        // Restore inertial fling behavior but boost velocity for faster inertial travel.
        final int boosted = (int) (velocityX * FLING_VELOCITY_BOOST);
        super.fling(boosted);
        isFlinging = true;
        // Start monitoring to snap as soon as scrolling stops.
        startStopMonitor();
    }

    private void startStopMonitor() {
        if (stopMonitorRunnable != null) {
            handler.removeCallbacks(stopMonitorRunnable);
        }
        stopMonitorRunnable = new Runnable() {
            int lastX = Integer.MIN_VALUE;

            @Override
            public void run() {
                int currentX = getScrollX();
                if (currentX == lastX) {
                    // Scrolling has stopped
                    isFlinging = false;
                    snapToChild();
                } else {
                    lastX = currentX;
                    // Check again soon
                    handler.postDelayed(this, STOP_MONITOR_DELAY_MS);
                }
            }
        };
        handler.postDelayed(stopMonitorRunnable, 50);
    }

    private void snapToChild() {
        View child = getChildAt(0);
        if (!(child instanceof ViewGroup)) return;
        ViewGroup container = (ViewGroup) child;
        if (container.getChildCount() == 0) return;

        // Find a representative child width (first non-zero width)
        int childWidth = 0;
        for (int i = 0; i < container.getChildCount(); i++) {
            View v = container.getChildAt(i);
            if (v.getWidth() > 0) {
                childWidth = v.getWidth();
                break;
            }
        }
        if (childWidth <= 0) return;

        int scrollX = getScrollX();
        int targetIndex = (int) Math.round((double) scrollX / childWidth);
        int maxIndex = Math.max(0, container.getChildCount() - 1);
        if (targetIndex < 0) targetIndex = 0;
        if (targetIndex > maxIndex) targetIndex = maxIndex;

        int targetX = targetIndex * childWidth;
        animateScrollTo(targetX, SNAP_DURATION_MS);
    }

    private void animateScrollTo(final int targetX, int durationMs) {
        final int startX = getScrollX();
        if (startX == targetX) return;
        ValueAnimator animator = ValueAnimator.ofInt(startX, targetX);
        animator.setDuration(durationMs);
        animator.setInterpolator(new DecelerateInterpolator());
        animator.addUpdateListener(animation -> scrollTo((int) animation.getAnimatedValue(), 0));
        animator.start();
    }
}
