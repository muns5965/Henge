package dev.muns.hengeprobe;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Android gamepad -> the guest's EXISTING keyboard and pointer input (option B of docs/audit/ANDROID_GAMEPAD_DESIGN.md). This is NOT a guest gamepad: the guest still sees only its USB
 * keyboard and USB tablet. Pure Java, no Android classes (the activity passes plain numbers), so it runs on a plain JVM.
 *
 * Mapping: D-pad (hat axis or D-pad key codes) and left stick -> arrow keys; A / Start -> Enter; B -> Esc; X -> Space; right stick -> pointer movement (absolute guest coordinates kept in a
 * virtual pointer); right-stick press -> click at the virtual pointer. Nothing is sent while disabled. Everything that is held is released by releaseAll().
 * Every method returns the runner command lines to send (possibly empty), never null.
 */
public final class G7GamepadMap {
    // Android key codes (spelled out so no Android class is needed)
    public static final int KEY_DPAD_UP = 19, KEY_DPAD_DOWN = 20, KEY_DPAD_LEFT = 21, KEY_DPAD_RIGHT = 22;
    public static final int KEY_BUTTON_A = 96, KEY_BUTTON_B = 97, KEY_BUTTON_X = 99, KEY_BUTTON_THUMBR = 107, KEY_BUTTON_START = 108;
    /** Analog values below this are zero (stick drift). */
    public static final float DEAD_ZONE = 0.20f;
    /** A stick direction presses its arrow key at this value and releases it only below RELEASE (hysteresis: no key chatter at the edge). */
    public static final float PRESS = 0.55f, RELEASE = 0.40f;
    /** Right stick: pointer speed at full deflection (guest pixels per second); the response curve is quadratic after a 0.15 dead zone. */
    public static final float POINTER_DEAD = 0.15f, POINTER_MAX_SPEED = 900f;
    /** Pointer commands: at most one per this many ms and only when the position moved by this many pixels (the runner queue is short). */
    public static final long POINTER_MIN_MS = 40; public static final int POINTER_MIN_PX = 2;
    private static final long MAX_DT = 100;

    private final int gw, gh;
    private boolean enabled;
    /** source (e.g. "ls-left", "hat-up", "key-96") -> the key name it holds down. */
    private final Map<String, String> holders = new HashMap<>();
    private final boolean[] stick = new boolean[4];   // left, right, up, down of the left stick
    private float px, py; private long lastAxisMs = -1, lastSendMs = -1000; private int sentX = -1, sentY = -1;

    public G7GamepadMap(int guestW, int guestH) { gw = guestW; gh = guestH; px = guestW / 2f; py = guestH / 2f; }

    public boolean enabled() { return enabled; }
    /** Turning it off releases everything that is held and returns the lines for that. */
    public List<String> setEnabled(boolean on) { List<String> out = new ArrayList<>(); if (!on && enabled) releaseAllInto(out); enabled = on; return out; }
    public int heldCount() { return holders.size(); }
    public int pointerX() { return Math.round(px); }
    public int pointerY() { return Math.round(py); }
    /** The pointer the finger or another source last put in the guest: the right stick moves from there. */
    public void syncPointer(int x, int y) { px = clamp(x, 0, gw - 1); py = clamp(y, 0, gh - 1); sentX = (int) px; sentY = (int) py; }

    /** Guest key name of a button/D-pad key code, or null when this class does not use it. */
    public static String keyNameFor(int keyCode) {
        switch (keyCode) {
            case KEY_DPAD_UP: return "up";
            case KEY_DPAD_DOWN: return "down";
            case KEY_DPAD_LEFT: return "left";
            case KEY_DPAD_RIGHT: return "right";
            case KEY_BUTTON_A: case KEY_BUTTON_START: return "enter";
            case KEY_BUTTON_B: return "esc";
            case KEY_BUTTON_X: return "space";
            default: return null;
        }
    }
    public static boolean handlesKey(int keyCode) { return keyNameFor(keyCode) != null || keyCode == KEY_BUTTON_THUMBR; }

    /** A gamepad button or D-pad key went down (repeats must be filtered by the caller) or up. */
    public List<String> key(int keyCode, boolean down) {
        List<String> out = new ArrayList<>();
        if (!enabled) return out;
        if (keyCode == KEY_BUTTON_THUMBR) { if (down) out.add(G7InputMap.click(pointerX(), pointerY())); return out; }
        String name = keyNameFor(keyCode);
        if (name == null) return out;
        hold("key-" + keyCode, down ? name : null, out);
        return out;
    }

    /**
     * New axis values (each -1..1; y positive = down, as Android reports them). lx/ly left stick, hx/hy hat (D-pad), rx/ry right stick. nowMs is a monotonic millisecond clock.
     */
    public List<String> axes(float lx, float ly, float hx, float hy, float rx, float ry, long nowMs) {
        List<String> out = new ArrayList<>();
        if (!enabled) return out;
        lx = dz(lx); ly = dz(ly);
        stick[0] = hyst(stick[0], -lx); stick[1] = hyst(stick[1], lx); stick[2] = hyst(stick[2], -ly); stick[3] = hyst(stick[3], ly);
        hold("ls-left", stick[0] ? "left" : null, out); hold("ls-right", stick[1] ? "right" : null, out);
        hold("ls-up", stick[2] ? "up" : null, out); hold("ls-down", stick[3] ? "down" : null, out);
        hold("hat-left", hx < -0.5f ? "left" : null, out); hold("hat-right", hx > 0.5f ? "right" : null, out);
        hold("hat-up", hy < -0.5f ? "up" : null, out); hold("hat-down", hy > 0.5f ? "down" : null, out);
        pointer(rx, ry, nowMs, out);
        return out;
    }

    /** The pad went away, the window lost focus, the app paused: one "keyup all" when anything is held, and every state back to rest. Safe to call at any time. */
    public List<String> releaseAll() { List<String> out = new ArrayList<>(); releaseAllInto(out); return out; }

    private void releaseAllInto(List<String> out) {
        if (!holders.isEmpty()) out.add(G7InputMap.keyUp("all"));
        holders.clear(); java.util.Arrays.fill(stick, false); lastAxisMs = -1;
    }

    private void pointer(float rx, float ry, long now, List<String> out) {
        float mag = (float) Math.sqrt(rx * rx + ry * ry);
        long dt = lastAxisMs < 0 ? 0 : Math.max(0, Math.min(MAX_DT, now - lastAxisMs));
        lastAxisMs = now;
        if (mag <= POINTER_DEAD || dt == 0) return;
        float m = Math.min(1f, (mag - POINTER_DEAD) / (1f - POINTER_DEAD));
        float speed = m * m * POINTER_MAX_SPEED;   // px/s along the stick direction
        px = clamp(px + rx / mag * speed * dt / 1000f, 0, gw - 1);
        py = clamp(py + ry / mag * speed * dt / 1000f, 0, gh - 1);
        int x = Math.round(px), y = Math.round(py);
        if (now - lastSendMs < POINTER_MIN_MS) return;
        if (Math.abs(x - sentX) < POINTER_MIN_PX && Math.abs(y - sentY) < POINTER_MIN_PX) return;
        sentX = x; sentY = y; lastSendMs = now;
        out.add(G7InputMap.move(x, y));
    }

    /** Source takes (name) or lets go (null); the guest key goes down when the first source holds it and up when the last one lets go. */
    private void hold(String source, String name, List<String> out) {
        String old = holders.get(source);
        if (old == null ? name == null : old.equals(name)) return;
        if (old != null) { holders.remove(source); if (!holders.containsValue(old)) out.add(G7InputMap.keyUp(old)); }
        if (name != null) { boolean already = holders.containsValue(name); holders.put(source, name); if (!already) out.add(G7InputMap.keyDown(name)); }
    }

    private static float dz(float v) { return Math.abs(v) < DEAD_ZONE ? 0f : v; }
    private static boolean hyst(boolean on, float v) { return on ? v > RELEASE : v >= PRESS; }
    private static float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
}
