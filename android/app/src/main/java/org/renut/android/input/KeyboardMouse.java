package org.renut.android.input;

import android.content.Context;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import org.renut.android.R;
import org.renut.android.ui.Language;

/**
 * The keyboard and mouse, together one controller of a player, as in reNut for the PC
 * (src/renut_engine/game/keyboard_input.cpp of masterspike52/reNut): each bound key or mouse
 * button plays a button of the pad, four keys play the left stick (at full strength, half while
 * the walk key is held) and four optional ones the right stick. Every connected keyboard and
 * mouse counts. The mouse buttons play only while the mouse is captured (a click on the game,
 * RuntimeActivity), when the mouse also turns the camera (guest/mouse_camera.cpp).
 */
public final class KeyboardMouse implements ExternalController.Input {
    /** The id {@link ExternalController.Input#deviceId} gives for it: never a real device's. */
    public static final int DEVICE_ID = Integer.MIN_VALUE;

    // Controls: the pad's 14 buttons and 2 triggers in ExternalController's order, then these.
    static final int TRIGGER_START = ExternalController.TRIGGER_START;
    static final int LEFT_UP = 16, LEFT_DOWN = 17, LEFT_LEFT = 18, LEFT_RIGHT = 19, WALK = 20;
    static final int RIGHT_UP = 21, RIGHT_DOWN = 22, RIGHT_LEFT = 23, RIGHT_RIGHT = 24;
    static final int COUNT = 25;

    /** Name of control {@code index}, in the app's language. */
    static String label(int index) {
        if (index < LEFT_UP) return ExternalController.label(index);
        return Language.array(R.array.kbm_labels)[index - LEFT_UP];
    }

    static String mouseLabel(int button) {
        switch (button) {
            case MotionEvent.BUTTON_PRIMARY: return Language.s(R.string.kbm_mouse_left);
            case MotionEvent.BUTTON_SECONDARY: return Language.s(R.string.kbm_mouse_right);
            case MotionEvent.BUTTON_TERTIARY: return Language.s(R.string.kbm_mouse_middle);
            case MotionEvent.BUTTON_BACK: return Language.s(R.string.kbm_mouse_back);
            case MotionEvent.BUTTON_FORWARD: return Language.s(R.string.kbm_mouse_forward);
            default: return Language.s(R.string.kbm_mouse) + " " + Integer.numberOfTrailingZeros(button);
        }
    }

    private static ExternalController.Binding key(int code) { return new ExternalController.Binding(true, code, 1); }
    private static ExternalController.Binding mouse(int button) { return new ExternalController.Binding(false, button, 0); }

    /** The PC's default binds. */
    static ExternalController.Profile automatic() {
        ExternalController.Profile profile = new ExternalController.Profile(COUNT);
        ExternalController.Binding[] b = profile.bindings;
        b[0] = key(KeyEvent.KEYCODE_DPAD_UP);       // D-pad: the arrows
        b[1] = key(KeyEvent.KEYCODE_DPAD_DOWN);
        b[2] = key(KeyEvent.KEYCODE_DPAD_LEFT);
        b[3] = key(KeyEvent.KEYCODE_DPAD_RIGHT);
        b[4] = key(KeyEvent.KEYCODE_ESCAPE);        // Start (Escape also frees the mouse)
        b[5] = key(KeyEvent.KEYCODE_TAB);           // Back
        b[6] = key(KeyEvent.KEYCODE_C);             // L3
        b[7] = key(KeyEvent.KEYCODE_V);             // R3
        b[8] = key(KeyEvent.KEYCODE_Q);             // LB
        b[9] = key(KeyEvent.KEYCODE_R);             // RB
        b[10] = key(KeyEvent.KEYCODE_SPACE);        // A (jump)
        b[11] = mouse(MotionEvent.BUTTON_SECONDARY); // B
        b[12] = mouse(MotionEvent.BUTTON_PRIMARY);  // X
        b[13] = key(KeyEvent.KEYCODE_E);            // Y
        b[14] = key(KeyEvent.KEYCODE_SHIFT_LEFT);   // left trigger
        b[15] = key(KeyEvent.KEYCODE_F);            // right trigger
        b[LEFT_UP] = key(KeyEvent.KEYCODE_W);
        b[LEFT_DOWN] = key(KeyEvent.KEYCODE_S);
        b[LEFT_LEFT] = key(KeyEvent.KEYCODE_A);
        b[LEFT_RIGHT] = key(KeyEvent.KEYCODE_D);
        b[WALK] = key(KeyEvent.KEYCODE_CTRL_LEFT);
        return profile;
    }

    public static ExternalController.Profile load(Context context) {
        ExternalController.Profile profile = ExternalController.read(context, ExternalController.KEYBOARD_MOUSE, automatic());
        return profile != null ? profile : automatic();
    }

    static void save(Context context, ExternalController.Profile profile) {
        ExternalController.save(context, ExternalController.KEYBOARD_MOUSE, profile);
    }

    static void reset(Context context) { ExternalController.reset(context, ExternalController.KEYBOARD_MOUSE); }

    /** Both Shifts (Controls, Alts, Metas) are one key, as on the PC. */
    static int normalize(int code) {
        switch (code) {
            case KeyEvent.KEYCODE_SHIFT_RIGHT: return KeyEvent.KEYCODE_SHIFT_LEFT;
            case KeyEvent.KEYCODE_CTRL_RIGHT: return KeyEvent.KEYCODE_CTRL_LEFT;
            case KeyEvent.KEYCODE_ALT_RIGHT: return KeyEvent.KEYCODE_ALT_LEFT;
            case KeyEvent.KEYCODE_META_RIGHT: return KeyEvent.KEYCODE_META_LEFT;
            default: return code;
        }
    }

    /**
     * Whether a key event comes from a keyboard: any one with letters that is not a gamepad, the
     * system's virtual one included (what adb and screen mirroring type with), but not the phone's
     * own volume and power keys.
     */
    public static boolean keyboardEvent(InputDevice device) {
        return device != null && !ExternalController.isGamepad(device)
            && device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC;
    }

    public static boolean mouseEvent(MotionEvent event) {
        return event.isFromSource(InputDevice.SOURCE_MOUSE) || event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)
            || event.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE;
    }

    public interface Mouse {
        /** Motion of the captured mouse, in its own counts. */
        void motion(float dx, float dy);
    }

    private final int player;
    private final ExternalController.Profile profile;
    private final ExternalController.Sink sink;
    private final Mouse mouse;
    private final java.util.HashSet<Integer> keys = new java.util.HashSet<>();
    private int mouseButtons;
    private boolean captured;
    // What the game was last told.
    private final boolean[] buttons = new boolean[ExternalController.BUTTON_COUNT];
    private final float[] triggers = new float[2];
    private float leftX, leftY, rightX, rightY;

    public KeyboardMouse(int player, ExternalController.Profile profile, ExternalController.Sink sink, Mouse mouse) {
        this.player = player; this.profile = profile; this.sink = sink; this.mouse = mouse;
    }

    public int player() { return player; }

    @Override public boolean accepts(InputDevice eventDevice) { return keyboardEvent(eventDevice); }
    @Override public int deviceId() { return DEVICE_ID; }
    @Override public InputDevice device() { return null; }

    /** A key: taken when it is bound (its repeats too, which change nothing). */
    @Override public boolean key(KeyEvent event) {
        if (!accepts(event.getDevice()) || event.isSystem()) return false;
        int action = event.getAction();
        if (action != KeyEvent.ACTION_DOWN && action != KeyEvent.ACTION_UP) return false;
        int code = normalize(event.getKeyCode());
        if (!bound(code)) return false;
        if (event.getRepeatCount() > 0) return true;
        if (action == KeyEvent.ACTION_DOWN) keys.add(code); else keys.remove(code);
        update();
        return true;
    }

    private boolean bound(int code) {
        for (ExternalController.Binding binding : profile.bindings)
            if (binding != null && binding.key && normalize(binding.code) == code) return true;
        return false;
    }

    /** The mouse outside capture is a pointer on the screen, not a stick: nothing of the pad. */
    @Override public boolean motion(MotionEvent event) { return false; }

    /** An event of the captured mouse: its relative motion and the buttons it holds. */
    public void captured(MotionEvent event) {
        int action = event.getActionMasked();
        if (event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)
            && (action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_UP)) {
            float dx = 0, dy = 0;
            for (int h = 0; h < event.getHistorySize(); h++) { dx += event.getHistoricalX(h); dy += event.getHistoricalY(h); }
            dx += event.getX(); dy += event.getY();
            if (dx != 0 || dy != 0) mouse.motion(dx, dy);
        }
        if (event.getButtonState() != mouseButtons) {
            mouseButtons = event.getButtonState();
            update();
        }
    }

    /** The mouse was captured or let go; its buttons play only while it is captured. */
    public void setCaptured(boolean on) {
        captured = on;
        if (!on) mouseButtons = 0;
        update();
    }

    @Override public void release() {
        keys.clear();
        mouseButtons = 0;
        update();
    }

    private boolean held(int index) {
        ExternalController.Binding binding = profile.bindings[index];
        if (binding == null) return false;
        if (binding.key) return keys.contains(normalize(binding.code));
        return binding.mouse() && captured && (mouseButtons & binding.code) != 0;
    }

    private float axis(int negative, int positive) {
        return (held(positive) ? 1f : 0f) - (held(negative) ? 1f : 0f);
    }

    private void update() {
        for (int i = 0; i < ExternalController.BUTTON_COUNT; i++) {
            boolean down = held(i);
            if (buttons[i] != down) { buttons[i] = down; sink.button(ExternalController.MASKS[i], down); }
        }
        for (int i = 0; i < 2; i++) {
            float value = held(TRIGGER_START + i) ? 1f : 0f;
            if (triggers[i] != value) { triggers[i] = value; sink.trigger(i, value); }
        }
        // Full strength along the diagonals too (the PC's normalised stick), half while walking.
        float x = axis(LEFT_LEFT, LEFT_RIGHT), y = axis(LEFT_DOWN, LEFT_UP);
        if (x != 0 || y != 0) {
            float scale = (held(WALK) ? 0.5f : 1f) / (float) Math.sqrt(x * x + y * y);
            x *= scale; y *= scale;
        }
        if (x != leftX || y != leftY) { leftX = x; leftY = y; sink.stick(0, x, y); }
        x = axis(RIGHT_LEFT, RIGHT_RIGHT); y = axis(RIGHT_DOWN, RIGHT_UP);
        if (x != 0 && y != 0) { x *= 0.70710677f; y *= 0.70710677f; }
        if (x != rightX || y != rightY) { rightX = x; rightY = y; sink.stick(1, x, y); }
    }
}
