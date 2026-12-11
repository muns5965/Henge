package dev.muns.hengeprobe;

import java.util.List;

public class G7GamepadMapTest {
    static int fail;
    static void check(boolean ok, String what) { if (!ok) { fail++; System.out.println("FAIL: " + what); } else System.out.println("PASS: " + what); }
    static boolean is(List<String> l, String... w) { if (l.size() != w.length) return false; for (int i = 0; i < w.length; i++) if (!l.get(i).equals(w[i])) return false; return true; }
    static G7GamepadMap on() { G7GamepadMap g = new G7GamepadMap(1920, 1080); g.setEnabled(true); return g; }

    public static void main(String[] a) {
        // disabled: nothing at all
        G7GamepadMap off = new G7GamepadMap(1920, 1080);
        check(off.key(96, true).isEmpty() && off.axes(1, 1, 1, 1, 1, 1, 100).isEmpty() && off.axes(1, 1, 1, 1, 1, 1, 200).isEmpty() && off.heldCount() == 0, "disabled: no events from buttons or axes");
        check(off.releaseAll().isEmpty(), "disabled: nothing to release");

        // dead zone: drift produces nothing
        G7GamepadMap g = on();
        check(g.axes(0.19f, -0.19f, 0, 0, 0.1f, 0.1f, 0).isEmpty() && g.heldCount() == 0, "left stick inside the dead zone is silent");
        check(g.axes(0.5f, 0, 0, 0, 0, 0, 10).isEmpty(), "below the press threshold (0.5 < 0.55) nothing is pressed");

        // threshold + hysteresis
        check(is(g.axes(0.6f, 0, 0, 0, 0, 0, 20), "inject keydown right"), "0.6 presses right");
        check(g.axes(0.45f, 0, 0, 0, 0, 0, 30).isEmpty() && g.heldCount() == 1, "0.45 stays pressed (hysteresis)");
        check(is(g.axes(0.3f, 0, 0, 0, 0, 0, 40), "inject keyup right"), "0.3 releases right");
        check(is(g.axes(-0.9f, 0, 0, 0, 0, 0, 50), "inject keydown left"), "negative x presses left");
        check(is(g.axes(0, 0, 0, 0, 0, 0, 60), "inject keyup left"), "back to centre releases left");

        // simultaneous directions
        check(is(g.axes(0.8f, -0.8f, 0, 0, 0, 0, 70), "inject keydown right", "inject keydown up"), "diagonal presses two keys");
        check(is(g.axes(0, 0, 0, 0, 0, 0, 80), "inject keyup right", "inject keyup up"), "centre releases both");
        check(g.heldCount() == 0, "nothing held after centre");

        // hat and stick share a key: down once, up only when both let go
        check(is(g.axes(0.9f, 0, 1, 0, 0, 0, 90), "inject keydown right"), "stick right + hat right: one keydown");
        check(g.axes(0, 0, 1, 0, 0, 0, 100).isEmpty(), "stick lets go, hat still holds: no keyup yet");
        check(is(g.axes(0, 0, 0, 0, 0, 0, 110), "inject keyup right"), "hat lets go: keyup");
        check(is(g.axes(0, 0, 0, -1, 0, 0, 120), "inject keydown up"), "hat up -> up arrow");
        g.axes(0, 0, 0, 0, 0, 0, 130);

        // buttons
        check(is(g.key(96, true), "inject keydown enter") && is(g.key(96, false), "inject keyup enter"), "A -> Enter down/up");
        check(is(g.key(97, true), "inject keydown esc") && is(g.key(97, false), "inject keyup esc"), "B -> Esc");
        check(is(g.key(99, true), "inject keydown space") && is(g.key(99, false), "inject keyup space"), "X -> Space");
        check(is(g.key(108, true), "inject keydown enter") && g.key(96, true).isEmpty() && g.key(108, false).isEmpty() && is(g.key(96, false), "inject keyup enter"), "A and Start share Enter: up only after both released");
        check(is(g.key(19, true), "inject keydown up") && is(g.key(19, false), "inject keyup up"), "D-pad key code -> arrow");
        check(g.key(100, true).isEmpty() && !G7GamepadMap.handlesKey(100), "an unmapped button does nothing");

        // release on disconnect / focus loss / pause
        g.axes(0.9f, 0, 0, 0, 0, 0, 200); g.key(97, true);
        check(g.heldCount() == 2, "two things held");
        check(is(g.releaseAll(), "inject keyup all") && g.heldCount() == 0, "disconnect: one keyup all, state cleared");
        check(g.releaseAll().isEmpty(), "second release sends nothing");
        check(is(g.axes(0.9f, 0, 0, 0, 0, 0, 210), "inject keydown right"), "after release a held stick presses again");
        check(is(g.setEnabled(false), "inject keyup all") && g.key(96, true).isEmpty(), "turning it off releases and silences");

        // right stick pointer
        G7GamepadMap p = on();
        check(p.pointerX() == 960 && p.pointerY() == 540, "pointer starts at the guest centre");
        check(p.axes(0, 0, 0, 0, 1, 0, 1000).isEmpty(), "first axis event only sets the clock");
        List<String> m = p.axes(0, 0, 0, 0, 1, 0, 1050);
        check(m.size() == 1 && m.get(0).startsWith("inject move ") && p.pointerX() > 960 && p.pointerY() == 540, "full right moves the pointer right");
        check(p.axes(0, 0, 0, 0, 1, 0, 1060).isEmpty(), "rate limit: no second move within 40 ms");
        check(p.axes(0, 0, 0, 0, 0.1f, 0.1f, 1200).isEmpty(), "right stick dead zone: no move");
        p.syncPointer(0, 0);
        p.axes(0, 0, 0, 0, -1, -1, 2000); p.axes(0, 0, 0, 0, -1, -1, 2100); p.axes(0, 0, 0, 0, -1, -1, 2200);
        check(p.pointerX() == 0 && p.pointerY() == 0, "pointer is clamped at the top-left");
        p.syncPointer(5000, 5000);
        check(p.pointerX() == 1919 && p.pointerY() == 1079, "sync clamps to the guest size");
        G7GamepadMap s = on(); s.axes(0, 0, 0, 0, 0.3f, 0, 0); s.axes(0, 0, 0, 0, 0.3f, 0, 100); int slow = s.pointerX() - 960;
        G7GamepadMap f = on(); f.axes(0, 0, 0, 0, 1f, 0, 0); f.axes(0, 0, 0, 0, 1f, 0, 100); int fast = f.pointerX() - 960;
        check(slow > 0 && fast > 4 * slow, "speed curve: full deflection is much faster than light deflection");
        G7GamepadMap c = on(); c.syncPointer(300, 200);
        check(is(c.key(107, true), "inject click 300 200") && c.key(107, false).isEmpty(), "right-stick press clicks at the pointer");
        check(on().releaseAll().isEmpty(), "pointer movement never counts as a held key");

        System.out.println(fail == 0 ? "ALL PASS" : fail + " FAILED");
        if (fail != 0) System.exit(1);
    }
}
