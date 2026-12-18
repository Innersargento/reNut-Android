package org.renut.android.input;

import android.graphics.Color;
import android.os.Bundle;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.util.ArrayList;
import org.renut.android.R;
import org.renut.android.ui.ComposeScreens;
import org.renut.android.ui.Language;
import org.renut.android.ui.Transitions;

/**
 * Lets the user keep the Android standard mapping or capture each control, for each gamepad and for
 * the keyboard and mouse (listed while a keyboard or a mouse is connected).
 */
public final class ControllerSettingsActivity extends androidx.activity.ComponentActivity {
    /** A gamepad, or the keyboard and mouse (device null). */
    private static final class Entry {
        final InputDevice device;
        final String key, name;
        Entry(InputDevice device, String key, String name) { this.device = device; this.key = key; this.name = name; }
        boolean keyboardMouse() { return device == null; }
    }
    private final ArrayList<Entry> devices = new ArrayList<>();
    private int selected;
    private String status = "";
    private ExternalController.Profile profile;
    private Entry device;
    private int pending = -1;

    @Override public void finish() {
        super.finish();
        Transitions.slideClose(this);
    }

    @Override protected void attachBaseContext(android.content.Context base) {
        super.attachBaseContext(Language.attach(base));
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        Transitions.slideOpen(this);
        getWindow().setStatusBarColor(Color.rgb(16,10,6));
        getWindow().setNavigationBarColor(Color.rgb(16,10,6));
        refreshDevices();
        ComposeScreens.showController(this);
    }

    public java.util.List<String> uiDevices(){
        ArrayList<String> names=new ArrayList<>();for(Entry item:devices)names.add(item.name);return names;
    }
    public int uiSelected(){return selected;}
    public void uiSelect(int index){if(index>=0&&index<devices.size())selectDevice(index);}
    public String uiStatus(){return status;}
    public java.util.List<String> uiBindings(){
        ArrayList<String> labels=new ArrayList<>();
        if(profile!=null)for(int i=0;i<profile.bindings.length;i++)labels.add(label(i)+"  ·  "+profile.describe(i));
        return labels;
    }
    public int uiPending(){return pending;}
    public void uiRefresh(){refreshDevices();}
    public void uiAutomatic(){
        if (device == null) return;
        if (device.keyboardMouse()) {
            KeyboardMouse.reset(this);
            profile = KeyboardMouse.automatic();
            status = Language.s(R.string.kbm_status_default);
        } else {
            ExternalController.reset(this, device.device);
            profile = ExternalController.automatic(device.device);
            status = Language.s(R.string.ctrl_status_default);
        }
        pending = -1;
    }
    private String label(int index) {
        return device != null && device.keyboardMouse() ? KeyboardMouse.label(index) : ExternalController.label(index);
    }
    public void uiCancel(){pending=-1;status=Language.s(R.string.ctrl_status_select);}
    /** Waits for the next press (or stick movement) to bind to control `index`. */
    public void uiCapture(int index){
        if (profile == null || index < 0 || index >= profile.bindings.length) return;
        pending = index;
        status = device.keyboardMouse() ? Language.s(R.string.kbm_press, label(index))
            : index >= ExternalController.AXIS_START
            ? Language.s(R.string.ctrl_move, label(index))
            : Language.s(R.string.ctrl_press, label(index));
    }

    @Override protected void onResume() { super.onResume(); refreshDevices(); }

    private void refreshDevices() {
        devices.clear();
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice found = InputDevice.getDevice(id);
            if (ExternalController.isGamepad(found)) devices.add(new Entry(found, ExternalController.descriptor(found), found.getName()));
        }
        if (ExternalController.keyboardMouseConnected())
            devices.add(new Entry(null, ExternalController.KEYBOARD_MOUSE, Language.s(R.string.kbm_name)));
        if (devices.isEmpty()) {
            device = null; profile = null; selected = 0; pending = -1;
            status = Language.s(R.string.ctrl_status_connect);
            return;
        }
        String chosen = ExternalController.selected(this);
        int index = 0;
        for (int i = 0; i < devices.size(); i++) {
            if (devices.get(i).key.equals(chosen)) { index = i; break; }
        }
        selectDevice(index);
    }

    private void selectDevice(int index) {
        selected = index;
        device = devices.get(index);
        pending = -1;
        ExternalController.select(this, device.key);
        profile = device.keyboardMouse() ? KeyboardMouse.load(this) : ExternalController.load(this, device.device);
        status = Language.s(R.string.ctrl_status_loaded);
    }

    private boolean captureDevice(InputDevice eventDevice) {
        if (pending < 0 || device == null) return false;
        if (device.keyboardMouse()) return KeyboardMouse.keyboardEvent(eventDevice);
        return ExternalController.isGamepad(eventDevice)
            && device.key.equals(ExternalController.descriptor(eventDevice));
    }

    private void complete(ExternalController.Binding binding) {
        int index = pending;
        profile.bindings[index] = binding;
        if (device.keyboardMouse()) KeyboardMouse.save(this, profile);
        else ExternalController.save(this, device.device, profile);
        pending = -1;
        status = Language.s(R.string.ctrl_assigned, label(index), binding.label());
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        // The system's keys (back, volume, home) stay the system's, also for the keyboard and mouse.
        if (captureDevice(event.getDevice()) && !(device.keyboardMouse() && event.isSystem())
            && event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
            if (!device.keyboardMouse() && pending >= ExternalController.AXIS_START) {
                status = Language.s(R.string.ctrl_need_axis);
                return true;
            }
            complete(new ExternalController.Binding(true, event.getKeyCode(), 1));
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    /** The keyboard and mouse waiting for a control: a mouse button pressed anywhere is the binding. */
    private boolean captureMouseButton(MotionEvent event) {
        if (pending < 0 || device == null || !device.keyboardMouse() || !KeyboardMouse.mouseEvent(event)) return false;
        int button;
        if (event.getActionMasked() == MotionEvent.ACTION_BUTTON_PRESS) button = event.getActionButton();
        else if (event.getActionMasked() == MotionEvent.ACTION_DOWN) button = Integer.lowestOneBit(event.getButtonState());
        else return false;
        if (button == 0) button = MotionEvent.BUTTON_PRIMARY;
        complete(new ExternalController.Binding(false, button, 0));
        return true;
    }

    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        if (captureMouseButton(event)) return true;
        return super.dispatchTouchEvent(event);
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (captureMouseButton(event)) return true;
        if (device != null && !device.keyboardMouse() && captureDevice(event.getDevice())
            && (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            InputDevice.MotionRange best = null;
            float movement = 0, direction = 0;
            for (InputDevice.MotionRange range : device.device.getMotionRanges()) {
                if ((range.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) continue;
                float raw = event.getAxisValue(range.getAxis());
                float neutral = range.getMin() >= 0 ? range.getMin() : 0;
                float span = Math.max(0.01f, range.getMax() - range.getMin());
                float amount = Math.abs(raw - neutral) / span;
                if (amount > movement) { best = range; movement = amount; direction = raw - neutral; }
            }
            if (best != null && movement >= 0.3f) {
                complete(new ExternalController.Binding(false, best.getAxis(), direction < 0 ? -1 : 1));
                return true;
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }
}
