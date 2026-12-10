package dev.muns.hengeprobe;

/**
 * TEMPORARY guest-input test helpers (research/g7-input). Pure Java, no Android classes: the transform from a touch on the preview picture to guest pixels, the text commands the runner
 * understands (host/input_inject.h), and the two screen-specific presets.
 *
 * THE PRESETS ARE FOR ONE SCREEN ONLY: the "Choose Startup Disk" window of macOS 15.6.1 as the PVG surface showed it at 1920x1080 (g7_frame_pvg_surface_last_t143s_1920x1080.png, one Macintosh HD
 * entry, Restart... greyed until the entry is selected). The icon's pixels measured 919..1000 x 356..438 (centre 960,397); the Restart button's text 1158..1224 x 540..554 inside a button about 1154..1228 x 538..562
 * (centre 1190,550). Another window, another macOS version or another resolution moves them.
 */
public final class G7InputMap {
    private G7InputMap() { }
    public static final int GUEST_W = 1920, GUEST_H = 1080;
    public static final int HD_X = 960, HD_Y = 397;
    public static final int RESTART_X = 1190, RESTART_Y = 550;

    /**
     * A touch at (tx, ty) in a view of viewW x viewH that shows a picture of srcW x srcH scaled to fit and centred (ImageView FIT_CENTER: the aspect ratio is kept and the rest is margin),
     * to guest pixels of a guestW x guestH picture. Returns {x, y}, or null when the touch is in the margin (or the numbers cannot be). The picture's own pixel size is only its aspect
     * ratio here: the guest picture may be bigger than what is shown.
     */
    public static int[] previewToGuest(float tx, float ty, int viewW, int viewH, int srcW, int srcH, int guestW, int guestH) {
        if (viewW <= 0 || viewH <= 0 || srcW <= 0 || srcH <= 0 || guestW <= 0 || guestH <= 0) return null;
        double scale = Math.min((double) viewW / srcW, (double) viewH / srcH);
        double cw = srcW * scale, ch = srcH * scale, left = (viewW - cw) / 2.0, top = (viewH - ch) / 2.0;
        if (tx < left || ty < top || tx >= left + cw || ty >= top + ch) return null;
        int gx = (int) ((tx - left) / cw * guestW), gy = (int) ((ty - top) / ch * guestH);
        return new int[] { Math.min(gx, guestW - 1), Math.min(gy, guestH - 1) };
    }

    /** integ7b T9: where the picture is drawn in a view (FIT_CENTER: aspect ratio kept, centred): {left, top, width, height} in view pixels, or null for impossible sizes. */
    public static double[] fitRect(int viewW, int viewH, int srcW, int srcH) {
        if (viewW <= 0 || viewH <= 0 || srcW <= 0 || srcH <= 0) return null;
        double scale = Math.min((double) viewW / srcW, (double) viewH / srcH), cw = srcW * scale, ch = srcH * scale;
        return new double[] { (viewW - cw) / 2.0, (viewH - ch) / 2.0, cw, ch };
    }

    /** The other way: the centre of guest pixel (gx, gy) of a guestW x guestH picture, in view coordinates, for a picture of srcW x srcH shown FIT_CENTER in viewW x viewH. Null if the numbers cannot be or the pixel is outside. */
    public static float[] guestToPreview(int gx, int gy, int viewW, int viewH, int srcW, int srcH, int guestW, int guestH) {
        double[] r = fitRect(viewW, viewH, srcW, srcH);
        if (r == null || guestW <= 0 || guestH <= 0 || gx < 0 || gy < 0 || gx >= guestW || gy >= guestH) return null;
        return new float[] { (float) (r[0] + (gx + 0.5) / guestW * r[2]), (float) (r[1] + (gy + 0.5) / guestH * r[3]) };
    }

    public static String key(String name) { return "inject key " + name; }
    public static String click(int x, int y) { return "inject click " + x + " " + y; }
    /** Pointer only (no button): the runner moves the guest pointer to x,y and stops. */
    public static String move(int x, int y) { return "inject move " + x + " " + y; }
    /** Press and HOLD the left button at x,y (a drag starts); "move" while held drags; up releases. */
    public static String down(int x, int y) { return "inject down " + x + " " + y; }
    public static String up() { return "inject up"; }
    public static String dclick(int x, int y) { return "inject dclick " + x + " " + y; }
    /** "strict on|off": a click with coordinates only happens after the guest's own pointer feedback shows the target reached (default off). A click WITHOUT coordinates is "click here" and is not covered. */
    public static String strict(boolean on) { return "inject strict " + (on ? "on" : "off"); }
    public static String display(int w, int h) { return "inject display " + w + " " + h; }

    /**
     * Android KeyEvent.KEYCODE_* (the plain numbers, so no Android class is needed here) to the key NAME the runner's "inject key" takes (host/input_inject.c), or null when the key is not one the
     * guest should get (volume, back, home: those stay with Android). D-pad centre acts as Enter, as on a TV remote.
     */
    public static String keyNameForAndroid(int keyCode) {
        switch (keyCode) {
            case 19: return "up";          // KEYCODE_DPAD_UP
            case 20: return "down";        // KEYCODE_DPAD_DOWN
            case 21: return "left";        // KEYCODE_DPAD_LEFT
            case 22: return "right";       // KEYCODE_DPAD_RIGHT
            case 23: case 66: return "enter";   // DPAD_CENTER, ENTER
            case 160: return "kpenter";    // NUMPAD_ENTER
            case 124: return "insert";     // INSERT
            case 154: return "kpslash"; case 155: return "kpstar"; case 156: return "kpminus"; case 157: return "kpplus"; case 158: return "kpdot"; case 161: return "kpequal";   // NUMPAD_DIVIDE..EQUALS
            case 61: return "tab";         // TAB
            case 62: return "space";       // SPACE
            case 111: return "esc";        // ESCAPE
            case 67: return "backspace";   // DEL
            case 112: return "delete";     // FORWARD_DEL
            case 122: return "home";       // MOVE_HOME
            case 123: return "end";        // MOVE_END
            case 92: return "pageup";      // PAGE_UP
            case 93: return "pagedown";    // PAGE_DOWN
            case 55: return "comma";       // COMMA
            case 56: return "dot";         // PERIOD
            case 68: return "grave";       // GRAVE
            case 69: return "minus";       // MINUS
            case 70: return "equal";       // EQUALS
            case 71: return "lbracket";    // LEFT_BRACKET
            case 72: return "rbracket";    // RIGHT_BRACKET
            case 73: return "backslash";   // BACKSLASH
            case 74: return "semicolon";   // SEMICOLON
            case 75: return "quote";       // APOSTROPHE
            case 76: return "slash";       // SLASH
            default:
                if (keyCode >= 7 && keyCode <= 16) return String.valueOf((char) ('0' + (keyCode - 7)));        // KEYCODE_0..9
                if (keyCode >= 29 && keyCode <= 54) return String.valueOf((char) ('a' + (keyCode - 29)));      // KEYCODE_A..Z
                if (keyCode >= 144 && keyCode <= 153) return "kp" + (keyCode - 144);                           // KEYCODE_NUMPAD_0..9
                if (keyCode >= 131 && keyCode <= 142) return "f" + (keyCode - 130);                            // KEYCODE_F1..F12
                return null;
        }
    }

    /** The key NAME for a key that is HELD down (hardware keyboard: one "keydown" on ACTION_DOWN, one "keyup" on ACTION_UP). Like keyNameForAndroid plus the modifier-only keys and Caps Lock. */
    public static String holdNameForAndroid(int keyCode) {
        switch (keyCode) {
            case 59: return "lshift";   case 60: return "rshift";   // SHIFT_LEFT / RIGHT: one name per side (the guest keyboard report keeps a bit per side, so one side's release leaves the other held)
            case 113: return "lctrl";   case 114: return "rctrl";   // CTRL_LEFT / RIGHT
            case 57: return "lalt";     case 58: return "ralt";     // ALT_LEFT / RIGHT
            case 117: return "lcmd";    case 118: return "rcmd";    // META_LEFT / RIGHT
            case 115: return "capslock";         // CAPS_LOCK
            default: return keyNameForAndroid(keyCode);
        }
    }
    /** The keys the app has sent a keydown for and no keyup yet (hardware keyboard). One "keyup all" releases them when the window loses focus / the activity pauses, so no key stays pressed in the guest. Used on the UI thread only. */
    public static final class HeldKeys {
        private final java.util.LinkedHashSet<String> held = new java.util.LinkedHashSet<>();
        public void down(String name) { if (name != null) held.add(name); }
        public void up(String name) { if (name != null) held.remove(name); }
        public int size() { return held.size(); }
        /** The line that releases everything held, or null when nothing is held; the set is emptied (the line is sent once). */
        public String releaseAllLine() { if (held.isEmpty()) return null; held.clear(); return keyUp("all"); }
    }

    /** Remembers the picture size last announced to a runner so "inject display W H" is sent only when it changes (it was sent before every live pointer command). run is the runner it went to (a new run = announce again). */
    public static final class DisplayMemo {
        private Object run; private int w, h;
        /** The display line to send now, or null when this runner already has exactly this size. */
        public String lineIfChanged(Object forRun, int dw, int dh) {
            if (forRun != null && forRun == run && dw == w && dh == h) return null;
            run = forRun; w = dw; h = dh;
            return display(dw, dh);
        }
        /** The send failed or the runner's state is unknown: announce again next time. */
        public void forget() { run = null; }
    }
    public static String keyDown(String name) { return "inject keydown " + name; }
    public static String keyUp(String name) { return "inject keyup " + name; }

    /** The guest key chord that types one character of the soft-keyboard popup ("shift+a" for 'A'), or null for a character the runner has no key for (the popup says so instead of sending something else). US layout. */
    public static String charToChord(char c) {
        if (c >= 'a' && c <= 'z') return String.valueOf(c);
        if (c >= 'A' && c <= 'Z') return "shift+" + (char) (c + 32);
        if (c >= '0' && c <= '9') return String.valueOf(c);
        switch (c) {
            case ' ': return "space"; case '\n': return "enter"; case '\t': return "tab";
            case ',': return "comma"; case '.': return "dot"; case '`': return "grave"; case '-': return "minus"; case '=': return "equal";
            case '[': return "lbracket"; case ']': return "rbracket"; case '\\': return "backslash"; case ';': return "semicolon"; case '\'': return "quote"; case '/': return "slash";
            case '!': return "shift+1"; case '@': return "shift+2"; case '#': return "shift+3"; case '$': return "shift+4"; case '%': return "shift+5"; case '^': return "shift+6";
            case '&': return "shift+7"; case '*': return "shift+8"; case '(': return "shift+9"; case ')': return "shift+0"; case '_': return "shift+minus"; case '+': return "shift+equal";
            case '<': return "shift+comma"; case '>': return "shift+dot"; case '?': return "shift+slash"; case ':': return "shift+semicolon"; case '"': return "shift+quote";
            case '{': return "shift+lbracket"; case '}': return "shift+rbracket"; case '|': return "shift+backslash"; case '~': return "shift+grave";
            default: return null;
        }
    }

    /** The guest key chord for an Android key event: the key name with the modifiers held down at that moment ("shift+ctrl+a"), or null when the key is not one the guest gets.
     *  metaState is KeyEvent.getMetaState(): SHIFT 0x1, ALT 0x2, CTRL 0x1000, META (Cmd) 0x10000. At most 4 names reach the runner (its filter): with all four modifiers held, Alt is dropped. */
    public static String keyChord(int keyCode, int metaState) {
        String n = keyNameForAndroid(keyCode);
        if (n == null) return null;
        boolean cmd = (metaState & 0x10000) != 0, ctrl = (metaState & 0x1000) != 0, alt = (metaState & 0x2) != 0, shift = (metaState & 0x1) != 0;
        StringBuilder b = new StringBuilder();
        if (cmd) b.append("cmd+");
        if (ctrl) b.append("ctrl+");
        if (alt) b.append("alt+");
        if (shift) b.append("shift+");
        return b.append(n).toString();
    }

    /** The only lines the runner is sent: anything else is refused here, before it reaches the process. */
    private static final java.util.regex.Pattern OK = java.util.regex.Pattern.compile(
        "^inject (keydown [a-z0-9]{1,9}|keyup ([a-z0-9]{1,9}|all)|key [a-z0-9]{1,9}(\\+[a-z0-9]{1,9}){0,4}|move [0-9]{1,5} [0-9]{1,5}|down [0-9]{1,5} [0-9]{1,5}|up|click( [0-9]{1,5} [0-9]{1,5})?|dclick( [0-9]{1,5} [0-9]{1,5})?|display [0-9]{2,5} [0-9]{2,5}|strict (on|off)|abort)$");
    public static boolean allowed(String line) { return line != null && OK.matcher(line).matches(); }
}
