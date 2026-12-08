package org.develz.crawl;

import android.content.Context;
import android.util.AttributeSet;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.widget.LinearLayout;

import org.libsdl.app.SDLActivity;

public class DCSSKeyboardSidebar extends DCSSKeyboardBase implements View.OnTouchListener {

    private static final String TAG_KEYBOARD_CONTROL = "999";

    private View spaceTopLeft;
    private View spaceTopRight;
    private View spaceMiddleLeft;
    private View spaceMiddleRight;
    private View spaceBottomLeft;
    private View spaceBottomRight;
    private SDLActivity fatherSDLActivity;

    private float initialY;
    private boolean isSliding;
    private static final int SLIDE_THRESHOLD = 30;

    public DCSSKeyboardSidebar(Context context) {
        this(context, null, 0);
    }

    public DCSSKeyboardSidebar(Context context, AttributeSet attrs) {
        this(context, attrs, 0);
    }

    public DCSSKeyboardSidebar(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);

    LayoutInflater.from(context).inflate(R.layout.keyboard_extra_sidebar, this, true);
    setOnTouchListener(this);

        spaceTopLeft = findViewById(R.id.space_top_left);
        spaceTopRight = findViewById(R.id.space_top_right);
        spaceMiddleLeft = findViewById(R.id.space_middle_left);
        spaceMiddleRight = findViewById(R.id.space_middle_right);
        spaceBottomLeft = findViewById(R.id.space_bottom_left);
        spaceBottomRight = findViewById(R.id.space_bottom_right);

        initKey(R.id.key_extra_7);
        initKey(R.id.key_extra_5);
        initKey(R.id.key_extra_1);
        initKey(R.id.key_enter);
        initKey(R.id.key_Q);
        initKey(R.id.key_e);
        initKey(R.id.key_q);
        initKey(R.id.key_r);
        initKey(R.id.key_a);
        initKey(R.id.key_z);
        initKey(R.id.key_t);
        initKey(R.id.key_F);
        initKey(R.id.key_minus);
        initKey(R.id.key_plus);
        initKey(R.id.key_escape);
    }

    @Override
    public void initSDL(SDLActivity newSDL) {
        fatherSDLActivity = newSDL;
    }

    @Override
    public void initKeyboard(int keyboardOption, int size) {
        super.initKeyboard(keyboardOption, size + 10);
        resetSpaces();
    }

    @Override
    public void onClick(View v) {
        if (v == null) {
            return;
        }
        Object tag = v.getTag();
        if (tag == null) {
            return;
        }
        if (TAG_KEYBOARD_CONTROL.equals(tag.toString()) && fatherSDLActivity != null) {
            fatherSDLActivity.jniKeyboardControl(1);
        } else {
            super.onClick(v);
        }
    }

    @Override
    public boolean onTouch(View v, MotionEvent event) {
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                initialY = event.getRawY();
                isSliding = false;
                break;
            case MotionEvent.ACTION_MOVE:
                float currentY = event.getRawY();
                if (Math.abs(currentY - initialY) > SLIDE_THRESHOLD) {
                    isSliding = true;
                }
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                if (isSliding && fatherSDLActivity != null) {
                    float deltaY = event.getRawY() - initialY;
                    if (deltaY > 0) {
                        fatherSDLActivity.jniKeyboardControl(0);
                    } else {
                        fatherSDLActivity.jniKeyboardControl(1);
                    }
                }
                isSliding = false;
                break;
            default:
                break;
        }
        return false;
    }

    private void resetSpaces() {
        setSpaceWeight(spaceTopLeft, 0);
        setSpaceWeight(spaceTopRight, 0);
        setSpaceWeight(spaceMiddleLeft, 0);
        setSpaceWeight(spaceMiddleRight, 0);
        setSpaceWeight(spaceBottomLeft, 0);
        setSpaceWeight(spaceBottomRight, 0);
    }

    private void setSpaceWeight(View space, float weight) {
        if (space == null) return;
        LinearLayout.LayoutParams params = (LinearLayout.LayoutParams) space.getLayoutParams();
        params.weight = weight;
        space.setLayoutParams(params);
    }

    @Override
    protected void updateLayout(View v) {
        // Sidebar layout does not swap sub-keyboards.
    }
}
