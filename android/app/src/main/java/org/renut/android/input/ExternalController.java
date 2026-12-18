package org.renut.android.input;

import android.content.Context;
import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.io.File;
import org.json.JSONArray;
import org.json.JSONObject;
import org.renut.android.R;
import org.renut.android.ui.Language;

/** Android gamepad bindings, stored separately for each device descriptor. */
public final class ExternalController {
    static final int BUTTON_COUNT = 14, TRIGGER_START = 14, AXIS_START = 16, COUNT = 20;
    /** Name of control {@code index}, in the app's language (the order of R.array.controller_labels). */
    static String label(int index) { return Language.array(R.array.controller_labels)[index]; }
    static final int[] MASKS = {
        GamepadOverlay.UP, GamepadOverlay.DOWN, GamepadOverlay.LEFT, GamepadOverlay.RIGHT,
        GamepadOverlay.START, GamepadOverlay.BACK, GamepadOverlay.L3, GamepadOverlay.R3,
        GamepadOverlay.LB, GamepadOverlay.RB, GamepadOverlay.A, GamepadOverlay.B,
        GamepadOverlay.X, GamepadOverlay.Y
    };
    private static final String PREFS = "external-controller";
    private static final String SELECTED = "selected";

    public static final class Binding {
        public final boolean key;
        public final int code, sign;
        public Binding(boolean key, int code, int sign) {
            this.key = key; this.code = code; this.sign = sign;
        }
        /** A mouse button (KeyboardMouse): not a key, and no axis direction; code is its MotionEvent.BUTTON_* bit. */
        public boolean mouse() { return !key && sign == 0; }
        public String label() {
            if (key) return KeyEvent.keyCodeToString(code).replace("KEYCODE_", "");
            if (mouse()) return KeyboardMouse.mouseLabel(code);
            return Language.s(R.string.ctrl_axis, MotionEvent.axisToString(code).replace("AXIS_", ""))
                + (sign < 0 ? " −" : " +");
        }
    }

    public static final class Profile {
        public final Binding[] bindings;
        public Profile() { this(COUNT); }
        public Profile(int count) { bindings = new Binding[count]; }
        public String describe(int index) {
            return bindings[index] == null ? Language.s(R.string.ctrl_unassigned) : bindings[index].label();
        }
    }

    /**
     * A gamepad or joystick. Android also gives those sources to many keyboards (their key layout has
     * gamepad button codes) and mice (extra axes of a receiver): a keyboard with letters is never one,
     * and neither is a device without a gamepad's buttons nor a stick, so these play only as the
     * keyboard and mouse.
     */
    public static boolean isGamepad(InputDevice device) {
        if (device == null) return false;
        int sources = device.getSources();
        if ((sources & InputDevice.SOURCE_GAMEPAD) != InputDevice.SOURCE_GAMEPAD
            && (sources & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return false;
        if (device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC) return false;
        return hasGamepadButtons(device) || (hasAxis(device, MotionEvent.AXIS_X) && hasAxis(device, MotionEvent.AXIS_Y));
    }

    private static boolean hasGamepadButtons(InputDevice device) {
        for (boolean has : device.hasKeys(KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B,
                KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_1)) if (has) return true;
        return false;
    }

    /**
     * A physical keyboard with letters. Phones have keyboards of their own for the volume and power
     * keys (not alphabetic) and the system's virtual one; neither counts, nor does a gamepad.
     */
    static boolean isKeyboard(InputDevice device) {
        return device != null && !device.isVirtual() && device.isExternal() && !isGamepad(device)
            && (device.getSources() & InputDevice.SOURCE_KEYBOARD) == InputDevice.SOURCE_KEYBOARD
            && device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC;
    }

    /** A plugged-in mouse (or a keyboard's touchpad that works as one), not the touch screen nor a gamepad's touchpad. */
    static boolean isMouse(InputDevice device) {
        return device != null && !device.isVirtual() && device.isExternal() && !isGamepad(device)
            && ((device.getSources() & InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE
                || (device.getSources() & InputDevice.SOURCE_MOUSE_RELATIVE) == InputDevice.SOURCE_MOUSE_RELATIVE);
    }

    /** The key of the keyboard and mouse, which play together as one controller, in place of a device descriptor. */
    public static final String KEYBOARD_MOUSE = "renut:keyboard-mouse";

    /** Whether a keyboard or a mouse is connected: the keyboard and mouse controller is listed then. */
    public static boolean keyboardMouseConnected() { return keyboardConnected() || mouseConnected(); }
    public static boolean keyboardConnected() {
        for (int id : InputDevice.getDeviceIds()) if (isKeyboard(InputDevice.getDevice(id))) return true;
        return false;
    }
    public static boolean mouseConnected() {
        for (int id : InputDevice.getDeviceIds()) if (isMouse(InputDevice.getDevice(id))) return true;
        return false;
    }

    public static String descriptor(InputDevice device) {
        String value = device.getDescriptor();
        return value == null || value.isEmpty()
            ? device.getName() + ":" + device.getVendorId() + ":" + device.getProductId() : value;
    }

    static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    /** The controller whose mapping the mapping screen shows (not who plays as whom, see {@link #assign}). */
    static String selected(Context context) { return prefs(context).getString(SELECTED, ""); }
    static void select(Context context, String key) {
        prefs(context).edit().putString(SELECTED, key).apply();
    }

    // ---- who plays as whom -------------------------------------------------------------------
    // The game sees two local players: the first is the touch screen plus one controller, the second a
    // controller of its own. A controller is a gamepad, or the keyboard and mouse together. Which gamepad is which is chosen in the sidebar (game process) and in the
    // controller screen (app process), so it lives in a file both read fresh, not in SharedPreferences.

    public static final int PLAYERS = 2;
    public static final int PLAYER_ONE = 0, PLAYER_TWO = 1, NOT_USED = -1;
    private static final String ASSIGNMENT_FILE = "controller-players.json";

    /** A connected controller and the player it plays as ({@link #PLAYER_ONE}, {@link #PLAYER_TWO}, {@link #NOT_USED}). */
    public static final class Pad {
        /** The gamepad; null for the keyboard and mouse. */
        public final InputDevice device;
        /** The descriptor of the gamepad, or {@link #KEYBOARD_MOUSE}: what the player's choice is saved by. */
        public final String key;
        public final int role;
        /** The device's name, with a number when two connected pads are called the same. */
        public final String name;
        /** For the keyboard and mouse, which of them were found ("Detected: keyboard, mouse"); empty for a gamepad. */
        public final String detail;
        Pad(InputDevice device, String key, int role, String name, String detail) {
            this.device = device; this.key = key; this.role = role; this.name = name; this.detail = detail;
        }
        public boolean keyboardMouse() { return device == null; }
    }

    private static final class Choice {
        final String[] player = {"", ""};  // "" = automatic, else the descriptor asked for
        final java.util.LinkedHashSet<String> ignored = new java.util.LinkedHashSet<>();
        boolean rumble = true;
    }

    private static File assignmentFile(Context context) { return new File(context.getFilesDir(), ASSIGNMENT_FILE); }

    private static Choice readChoice(Context context) {
        Choice choice = new Choice();
        try {
            byte[] bytes = java.nio.file.Files.readAllBytes(assignmentFile(context).toPath());
            JSONObject json = new JSONObject(new String(bytes, java.nio.charset.StandardCharsets.UTF_8));
            choice.player[0] = json.optString("p1", "");
            choice.player[1] = json.optString("p2", "");
            choice.rumble = json.optBoolean("rumble", true);
            JSONArray ignored = json.optJSONArray("ignored");
            if (ignored != null) for (int i = 0; i < ignored.length(); i++) choice.ignored.add(ignored.optString(i));
        } catch (Exception ignored) { /* none yet, or unreadable: everything automatic */ }
        return choice;
    }

    private static void writeChoice(Context context, Choice choice) {
        try {
            JSONObject json = new JSONObject();
            json.put("p1", choice.player[0]);
            json.put("p2", choice.player[1]);
            json.put("ignored", new JSONArray(choice.ignored));
            json.put("rumble", choice.rumble);
            File target = assignmentFile(context), temporary = new File(target.getPath() + ".tmp");
            java.nio.file.Files.write(temporary.toPath(), json.toString().getBytes(java.nio.charset.StandardCharsets.UTF_8));
            java.nio.file.Files.move(temporary.toPath(), target.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        } catch (Exception ignored) { /* the choice is only lost, nothing else depends on it */ }
    }

    /** Every connected gamepad, in the order they were plugged in. */
    public static java.util.List<InputDevice> connected() {
        int[] ids = InputDevice.getDeviceIds();
        java.util.Arrays.sort(ids);
        java.util.ArrayList<InputDevice> pads = new java.util.ArrayList<>();
        for (int id : ids) {
            InputDevice device = InputDevice.getDevice(id);
            if (isGamepad(device)) pads.add(device);
        }
        return pads;
    }

    /**
     * The controller (its key) each player uses, null for none. A choice made by the player wins while
     * that controller is connected; the gamepads left over are handed out in plug-in order, so two pads
     * just work as player one and player two without opening any menu. The keyboard and mouse play as
     * player one by themselves when no gamepad has taken it: next to a gamepad they do not make a second
     * player unless asked to.
     */
    public static String[] assign(Context context) {
        Choice choice = readChoice(context);
        java.util.ArrayList<String> free = new java.util.ArrayList<>();
        for (InputDevice device : connected()) if (!choice.ignored.contains(descriptor(device))) free.add(descriptor(device));
        boolean keyboardMouse = keyboardMouseConnected() && !choice.ignored.contains(KEYBOARD_MOUSE);
        String[] result = new String[PLAYERS];
        for (int player = 0; player < PLAYERS; player++) {
            String wanted = choice.player[player];
            if (wanted.isEmpty()) continue;
            if (wanted.equals(KEYBOARD_MOUSE) ? keyboardMouse : free.contains(wanted)) {
                result[player] = wanted;
                if (wanted.equals(KEYBOARD_MOUSE)) keyboardMouse = false; else free.remove(wanted);
            }
        }
        for (int player = 0; player < PLAYERS; player++) {
            if (result[player] == null && !free.isEmpty()) result[player] = free.remove(0);
        }
        if (keyboardMouse && result[PLAYER_ONE] == null) result[PLAYER_ONE] = KEYBOARD_MOUSE;
        return result;
    }

    /** The connected controllers with the player each plays as, for the menus: the gamepads, then the keyboard and mouse. */
    public static java.util.List<Pad> pads(Context context) {
        String[] assigned = assign(context);
        java.util.List<InputDevice> all = connected();
        java.util.ArrayList<Pad> pads = new java.util.ArrayList<>();
        // Two identical pads share a descriptor: only the first of them can be the one chosen.
        java.util.HashSet<String> given = new java.util.HashSet<>();
        for (InputDevice device : all) {
            String key = descriptor(device);
            int role = NOT_USED;
            for (int player = 0; player < PLAYERS; player++) {
                if (key.equals(assigned[player]) && given.add(player + ":" + key)) { role = player; break; }
            }
            int same = 0, index = 0;
            for (InputDevice other : all) {
                if (!other.getName().equals(device.getName())) continue;
                same++;
                if (other.getId() <= device.getId()) index++;
            }
            pads.add(new Pad(device, key, role, same > 1 ? device.getName() + " #" + index : device.getName(), ""));
        }
        boolean keyboard = keyboardConnected(), mouse = mouseConnected();
        if (keyboard || mouse) {
            int role = NOT_USED;
            for (int player = 0; player < PLAYERS; player++) if (KEYBOARD_MOUSE.equals(assigned[player])) role = player;
            String found = keyboard && mouse
                ? Language.s(R.string.kbm_keyboard) + ", " + Language.s(R.string.kbm_mouse)
                : Language.s(keyboard ? R.string.kbm_keyboard : R.string.kbm_mouse);
            pads.add(new Pad(null, KEYBOARD_MOUSE, role, Language.s(R.string.kbm_name), Language.s(R.string.kbm_detected, found)));
        }
        return pads;
    }

    /** Makes the controller {@code key} play as {@code role}. The other player keeps its own controller or goes back to automatic. */
    public static void setRole(Context context, String key, int role) {
        Choice choice = readChoice(context);
        choice.ignored.remove(key);
        for (int player = 0; player < PLAYERS; player++) if (choice.player[player].equals(key)) choice.player[player] = "";
        if (role == PLAYER_ONE || role == PLAYER_TWO) choice.player[role] = key;
        else choice.ignored.add(key);
        writeChoice(context, choice);
    }

    /** Whether the game's vibration is played at all (on the gamepads, or the phone when a pad has no motors). */
    public static boolean rumbleEnabled(Context context) { return readChoice(context).rumble; }
    public static void setRumbleEnabled(Context context, boolean enabled) {
        Choice choice = readChoice(context);
        choice.rumble = enabled;
        writeChoice(context, choice);
    }

    /** Whether a second gamepad is playing: the game then sees two local players. */
    public static boolean twoPlayers(Context context) { return assign(context)[PLAYER_TWO] != null; }

    static Profile automatic(InputDevice device) {
        Profile profile = new Profile();
        int[] keys = {
            KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN,
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT,
            KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_SELECT,
            KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR,
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1,
            KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B,
            KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y
        };
        for (int i = 0; i < BUTTON_COUNT; i++) profile.bindings[i] = new Binding(true, keys[i], 1);
        if (hasAxis(device, MotionEvent.AXIS_HAT_Y)) {
            profile.bindings[0] = new Binding(false, MotionEvent.AXIS_HAT_Y, -1);
            profile.bindings[1] = new Binding(false, MotionEvent.AXIS_HAT_Y, 1);
        }
        if (hasAxis(device, MotionEvent.AXIS_HAT_X)) {
            profile.bindings[2] = new Binding(false, MotionEvent.AXIS_HAT_X, -1);
            profile.bindings[3] = new Binding(false, MotionEvent.AXIS_HAT_X, 1);
        }
        profile.bindings[14] = trigger(device, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE, KeyEvent.KEYCODE_BUTTON_L2);
        profile.bindings[15] = trigger(device, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS, KeyEvent.KEYCODE_BUTTON_R2);
        profile.bindings[16] = axis(device, MotionEvent.AXIS_X, 1);
        profile.bindings[17] = axis(device, MotionEvent.AXIS_Y, -1);
        profile.bindings[18] = axis(device, hasAxis(device, MotionEvent.AXIS_RX) ? MotionEvent.AXIS_RX : MotionEvent.AXIS_Z, 1);
        profile.bindings[19] = axis(device, hasAxis(device, MotionEvent.AXIS_RY) ? MotionEvent.AXIS_RY : MotionEvent.AXIS_RZ, -1);
        return profile;
    }

    private static Binding trigger(InputDevice device, int preferred, int alternative, int key) {
        if (hasAxis(device, preferred)) return new Binding(false, preferred, 1);
        if (hasAxis(device, alternative)) return new Binding(false, alternative, 1);
        return new Binding(true, key, 1);
    }
    private static Binding axis(InputDevice device, int code, int sign) {
        return hasAxis(device, code) ? new Binding(false, code, sign) : null;
    }
    static boolean hasAxis(InputDevice device, int axis) {
        return device.getMotionRange(axis, InputDevice.SOURCE_JOYSTICK) != null;
    }

    public static Profile load(Context context, InputDevice device) {
        Profile profile = read(context, descriptor(device), automatic(device));
        return profile != null ? profile : automatic(device);
    }

    /** The saved mapping of controller {@code key} over {@code profile} (its defaults); null when it cannot be read. */
    static Profile read(Context context, String key, Profile profile) {
        String json = prefs(context).getString("profile:" + key, null);
        if (json == null) return profile;
        try {
            JSONArray values = new JSONArray(json);
            for (int i = 0; i < profile.bindings.length && i < values.length(); i++) {
                if (values.isNull(i)) { profile.bindings[i] = null; continue; }
                JSONObject value = values.getJSONObject(i);
                profile.bindings[i] = new Binding(value.getBoolean("key"), value.getInt("code"), value.getInt("sign"));
            }
        } catch (Exception ignored) { return null; }
        return profile;
    }

    static void save(Context context, InputDevice device, Profile profile) { save(context, descriptor(device), profile); }

    static void save(Context context, String key, Profile profile) {
        JSONArray values = new JSONArray();
        for (Binding binding : profile.bindings) {
            if (binding == null) { values.put(JSONObject.NULL); continue; }
            JSONObject value = new JSONObject();
            try {
                value.put("key", binding.key);
                value.put("code", binding.code);
                value.put("sign", binding.sign);
            } catch (Exception impossible) { throw new IllegalStateException(impossible); }
            values.put(value);
        }
        prefs(context).edit().putString("profile:" + key, values.toString()).apply();
    }

    static void reset(Context context, InputDevice device) { reset(context, descriptor(device)); }

    static void reset(Context context, String key) {
        prefs(context).edit().remove("profile:" + key).apply();
    }

    public interface Sink {
        void button(int mask, boolean down);
        void stick(int stick, float x, float y);
        void trigger(int trigger, float value);
    }

    /** What plays as one player in the game: a gamepad ({@link Player}) or the keyboard and mouse ({@link KeyboardMouse}). */
    public interface Input {
        /** Whether events of {@code eventDevice} are this controller's. */
        boolean accepts(InputDevice eventDevice);
        /** The gamepad's runtime id; {@link KeyboardMouse#DEVICE_ID} for the keyboard and mouse. */
        int deviceId();
        /** The gamepad, for its motors; null for the keyboard and mouse. */
        InputDevice device();
        boolean key(KeyEvent event);
        boolean motion(MotionEvent event);
        /** Lets go of everything it holds. */
        void release();
    }

    public static final class Player implements Input {
        private final InputDevice device;
        private final Profile profile;
        private final Sink sink;
        private final boolean[] buttons = new boolean[BUTTON_COUNT];
        private final float[] sticks = new float[4], triggers = new float[2];
        public Player(InputDevice device, Profile profile, Sink sink) {
            this.device = device; this.profile = profile; this.sink = sink;
        }
        /** By the runtime id, not the descriptor: two identical pads can share a descriptor. */
        @Override public boolean accepts(InputDevice eventDevice) {
            return eventDevice != null && eventDevice.getId() == device.getId() && isGamepad(eventDevice);
        }
        @Override public int deviceId() { return device.getId(); }
        @Override public InputDevice device() { return device; }
        @Override public boolean key(KeyEvent event) {
            if (!accepts(event.getDevice())) return false;
            if (event.getAction() != KeyEvent.ACTION_DOWN && event.getAction() != KeyEvent.ACTION_UP) return false;
            boolean handled = false, down = event.getAction() == KeyEvent.ACTION_DOWN;
            for (int i = 0; i < COUNT; i++) {
                Binding binding = profile.bindings[i];
                if (binding == null || !binding.key || binding.code != event.getKeyCode()) continue;
                handled = true;
                if (i < BUTTON_COUNT) setButton(i, down);
                else if (i < AXIS_START) setTrigger(i - TRIGGER_START, down ? 1 : 0);
            }
            return handled;
        }
        @Override public boolean motion(MotionEvent event) {
            if (!accepts(event.getDevice())
                || (event.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return false;
            for (int i = 0; i < COUNT; i++) {
                Binding binding = profile.bindings[i];
                if (binding == null || binding.key) continue;
                float raw = event.getAxisValue(binding.code);
                if (i < BUTTON_COUNT) setButton(i, raw * binding.sign > 0.5f);
                else if (i < AXIS_START) setTrigger(i - TRIGGER_START, triggerValue(binding, raw));
                else sticks[i - AXIS_START] = Math.abs(raw) < 0.12f ? 0 : Math.max(-1, Math.min(1, raw * binding.sign));
            }
            sink.stick(0, sticks[0], sticks[1]);
            sink.stick(1, sticks[2], sticks[3]);
            return true;
        }
        private float triggerValue(Binding binding, float raw) {
            if (binding.sign < 0) return Math.max(0, Math.min(1, -raw));
            InputDevice.MotionRange range = device.getMotionRange(binding.code, InputDevice.SOURCE_JOYSTICK);
            if (range == null || range.getMax() <= range.getMin()) return Math.max(0, Math.min(1, raw));
            float value = (raw - range.getMin()) / (range.getMax() - range.getMin());
            return Math.max(0, Math.min(1, value));
        }
        private void setButton(int index, boolean down) {
            if (buttons[index] == down) return;
            buttons[index] = down; sink.button(MASKS[index], down);
        }
        private void setTrigger(int index, float value) {
            if (triggers[index] == value) return;
            triggers[index] = value; sink.trigger(index, value);
        }
        @Override public void release() {
            for (int i = 0; i < BUTTON_COUNT; i++) setButton(i, false);
            for (int i = 0; i < 2; i++) setTrigger(i, 0);
            for (int i = 0; i < 4; i++) sticks[i] = 0;
            sink.stick(0, 0, 0); sink.stick(1, 0, 0);
        }
    }
}
