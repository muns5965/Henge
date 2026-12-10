package dev.muns.hengeprobe;

public class G7InputMapTest {
    static int fail;
    static void check(boolean ok, String what) { if (!ok) { fail++; System.out.println("FAIL: " + what); } else System.out.println("PASS: " + what); }
    static boolean at(int[] p, int x, int y, int tol) { return p != null && Math.abs(p[0] - x) <= tol && Math.abs(p[1] - y) <= tol; }

    public static void main(String[] a) {
        // a 1080-wide portrait view that is 900 high, showing the 96x54 preview of a 1920x1080 guest: the picture is 1080 x 607.5, margin 146.25 above and below
        int vw = 1080, vh = 900, sw = 96, sh = 54;
        check(at(G7InputMap.previewToGuest(540, 450, vw, vh, sw, sh, 1920, 1080), 960, 540, 1), "centre -> guest centre");
        check(G7InputMap.previewToGuest(540, 100, vw, vh, sw, sh, 1920, 1080) == null, "a touch in the top margin is not a guest position");
        check(G7InputMap.previewToGuest(540, 800, vw, vh, sw, sh, 1920, 1080) == null, "a touch in the bottom margin is not a guest position");
        check(at(G7InputMap.previewToGuest(0, 146.25f, vw, vh, sw, sh, 1920, 1080), 0, 0, 0), "the picture's top-left corner -> 0,0");
        check(at(G7InputMap.previewToGuest(1079.9f, 753.7f, vw, vh, sw, sh, 1920, 1080), 1919, 1079, 1), "the picture's bottom-right corner -> 1919,1079");
        // a wide, short view (landscape): pillarboxed left and right
        int[] p = G7InputMap.previewToGuest(1200 + 0.5f * 0, 300, 2400, 600, sw, sh, 1920, 1080);
        check(at(p, 960, 540, 1), "wide view: its middle is the guest middle");
        check(G7InputMap.previewToGuest(100, 300, 2400, 600, sw, sh, 1920, 1080) == null, "wide view: the side margin is outside");
        // the presets map back through a preview the same size as the guest: touching the Restart position gives the Restart position
        check(at(G7InputMap.previewToGuest(G7InputMap.RESTART_X + 0.5f, G7InputMap.RESTART_Y + 0.5f, 1920, 1080, 1920, 1080, 1920, 1080), 1190, 550, 0), "Restart preset round trip");
        // rotation: the same touch fraction after the view changes shape gives the same guest point
        int[] p1 = G7InputMap.previewToGuest(270, 146.25f + 151.875f, 1080, 900, sw, sh, 1920, 1080);
        int[] p2 = G7InputMap.previewToGuest(480, 270, 1920, 1080, sw, sh, 1920, 1080);
        check(p1 != null && p2 != null && Math.abs(p1[0] - p2[0]) <= 1 && Math.abs(p1[1] - p2[1]) <= 1, "a quarter point is the same guest point in both view shapes");
        check(G7InputMap.previewToGuest(1, 1, 0, 10, sw, sh, 1920, 1080) == null && G7InputMap.previewToGuest(1, 1, 10, 10, 0, sh, 1920, 1080) == null, "bad sizes give null");
        // commands
        check(G7InputMap.allowed(G7InputMap.down(300, 200)) && G7InputMap.allowed(G7InputMap.up()) && !G7InputMap.allowed("inject down") && !G7InputMap.allowed("inject up 5") && !G7InputMap.allowed("inject down 1 2 3"), "drag commands: down X Y and up are allowed, malformed ones are not");
        check(G7InputMap.allowed(G7InputMap.key("shift+tab")) && G7InputMap.allowed(G7InputMap.key("enter")) && G7InputMap.allowed(G7InputMap.click(960, 397)) && G7InputMap.allowed(G7InputMap.dclick(1190, 550))
            && G7InputMap.allowed("inject click") && G7InputMap.allowed("inject dclick") && G7InputMap.allowed("inject abort") && G7InputMap.allowed(G7InputMap.display(1920, 1080)), "the command builders make lines the runner accepts");
        check(G7InputMap.allowed(G7InputMap.strict(true)) && G7InputMap.allowed(G7InputMap.strict(false)) && G7InputMap.strict(true).equals("inject strict on") && !G7InputMap.allowed("inject strict maybe") && !G7InputMap.allowed("inject strict on\nquit"), "strict on/off builders make lines the runner accepts, anything else is refused");
        check(!G7InputMap.allowed("quit") && !G7InputMap.allowed("inject key enter\nquit") && !G7InputMap.allowed("inject key ../x") && !G7InputMap.allowed("inject click 1") && !G7InputMap.allowed(null) && !G7InputMap.allowed("inject key a+b+c+d+e+f"), "anything else is refused (no quit, no newline, no path)");
        // move command, key names from Android key codes
        check(G7InputMap.allowed(G7InputMap.move(960, 397)) && G7InputMap.move(5, 6).equals("inject move 5 6") && !G7InputMap.allowed("inject move 5") && !G7InputMap.allowed("inject move 5 6\nquit"), "move builder makes a line the runner accepts, half / multi-line refused");
        check(G7InputMap.allowed(G7InputMap.keyDown("shift")) && G7InputMap.allowed(G7InputMap.keyUp("shift")) && G7InputMap.allowed(G7InputMap.keyUp("all")) && !G7InputMap.allowed("inject keydown a+b") && !G7InputMap.allowed("inject keyup") && !G7InputMap.allowed("inject keydown a\nquit"), "keydown / keyup builders pass the filter, chords / empty / multi-line do not");
        check("lshift".equals(G7InputMap.holdNameForAndroid(59)) && "rshift".equals(G7InputMap.holdNameForAndroid(60)) && "lctrl".equals(G7InputMap.holdNameForAndroid(113)) && "rctrl".equals(G7InputMap.holdNameForAndroid(114)) && "lalt".equals(G7InputMap.holdNameForAndroid(57)) && "ralt".equals(G7InputMap.holdNameForAndroid(58))
            && "lcmd".equals(G7InputMap.holdNameForAndroid(117)) && "rcmd".equals(G7InputMap.holdNameForAndroid(118)) && "capslock".equals(G7InputMap.holdNameForAndroid(115)) && "a".equals(G7InputMap.holdNameForAndroid(29)) && G7InputMap.holdNameForAndroid(24) == null, "held keys: modifier-only keys and Caps Lock have names, volume stays with Android");
        { boolean np = true; for (int c = 144; c <= 153; c++) np &= ("kp" + (c - 144)).equals(G7InputMap.keyNameForAndroid(c)) && G7InputMap.allowed(G7InputMap.keyDown(G7InputMap.keyNameForAndroid(c)));
          check(np && "kpenter".equals(G7InputMap.keyNameForAndroid(160)) && "insert".equals(G7InputMap.keyNameForAndroid(124)) && "kpplus".equals(G7InputMap.keyNameForAndroid(157)) && "kpslash".equals(G7InputMap.keyNameForAndroid(154)), "numpad 0-9, numpad enter, insert and numpad operators have names"); }
        { boolean ok = true; for (int c : new int[] { 59, 60, 113, 114, 57, 58, 117, 118 }) ok &= G7InputMap.allowed(G7InputMap.keyDown(G7InputMap.holdNameForAndroid(c))) && G7InputMap.allowed(G7InputMap.keyUp(G7InputMap.holdNameForAndroid(c)));
          check(ok && !G7InputMap.holdNameForAndroid(59).equals(G7InputMap.holdNameForAndroid(60)) && !G7InputMap.holdNameForAndroid(117).equals(G7InputMap.holdNameForAndroid(118)), "left and right modifiers have different names the runner filter accepts"); }
        { G7InputMap.HeldKeys h = new G7InputMap.HeldKeys();
          check(h.releaseAllLine() == null, "nothing held: no release line");
          h.down("lshift"); h.down("a"); h.down("a"); h.up("lshift");
          check(h.size() == 1 && "inject keyup all".equals(h.releaseAllLine()) && h.size() == 0 && h.releaseAllLine() == null, "held set: down / up tracked, one 'keyup all' on focus loss, then empty");
          h.down("rshift"); h.up("rshift"); check(h.releaseAllLine() == null, "a key released before the focus loss is not held"); }
        { G7InputMap.DisplayMemo d = new G7InputMap.DisplayMemo(); Object r1 = new Object(), r2 = new Object();
          check("inject display 1920 1080".equals(d.lineIfChanged(r1, 1920, 1080)) && d.lineIfChanged(r1, 1920, 1080) == null && d.lineIfChanged(r1, 1920, 1080) == null, "display line: sent once, not repeated for the same runner and size");
          check("inject display 1280 720".equals(d.lineIfChanged(r1, 1280, 720)) && d.lineIfChanged(r1, 1280, 720) == null, "display line: sent again when the size changes");
          check(d.lineIfChanged(r2, 1280, 720) != null, "display line: a new runner is told again");
          d.forget(); check(d.lineIfChanged(r2, 1280, 720) != null, "display line: after a failed send it is announced again"); }
        check(G7InputMap.allowed(G7InputMap.key("backspace")) && G7InputMap.allowed(G7InputMap.key("pagedown")) && !G7InputMap.allowed(G7InputMap.key("abcdefghij")), "9-letter key names allowed, 10 not");
        int[] ak = {19, 20, 21, 22, 23, 66, 61, 62, 111, 67, 112, 122, 123, 92, 93};
        String[] an = {"up", "down", "left", "right", "enter", "enter", "tab", "space", "esc", "backspace", "delete", "home", "end", "pageup", "pagedown"};
        boolean allOk = true; for (int i = 0; i < ak.length; i++) { String n = G7InputMap.keyNameForAndroid(ak[i]); allOk &= an[i].equals(n) && G7InputMap.allowed(G7InputMap.key(n)); }
        check(allOk, "arrows, Enter (also D-pad centre / numpad), Tab, Space, Esc, Backspace, Delete, Home/End/PgUp/PgDn map to names the runner accepts");
        check(G7InputMap.keyNameForAndroid(4) == null && G7InputMap.keyNameForAndroid(24) == null && G7InputMap.keyNameForAndroid(59) == null && G7InputMap.keyNameForAndroid(113) == null && G7InputMap.keyNameForAndroid(3) == null, "Back, Volume up, letter A and Home stay with Android");
        {   // letters, digits, punctuation, F-keys and modifier chords go to the guest
            check("a".equals(G7InputMap.keyNameForAndroid(29)) && "z".equals(G7InputMap.keyNameForAndroid(54)) && "0".equals(G7InputMap.keyNameForAndroid(7)) && "9".equals(G7InputMap.keyNameForAndroid(16))
                && "f1".equals(G7InputMap.keyNameForAndroid(131)) && "f12".equals(G7InputMap.keyNameForAndroid(142)) && "slash".equals(G7InputMap.keyNameForAndroid(76)), "A-Z, 0-9, F1-F12 and punctuation map to runner key names");
            boolean allOk2 = true; for (int c = 7; c <= 16; c++) allOk2 &= G7InputMap.allowed(G7InputMap.key(G7InputMap.keyNameForAndroid(c)));
            for (int c = 29; c <= 54; c++) allOk2 &= G7InputMap.allowed(G7InputMap.key(G7InputMap.keyNameForAndroid(c)));
            for (int c = 131; c <= 142; c++) allOk2 &= G7InputMap.allowed(G7InputMap.key(G7InputMap.keyNameForAndroid(c)));
            check(allOk2, "every one of those names is a line the runner command filter accepts (digits included)");
            check("shift+a".equals(G7InputMap.keyChord(29, 0x1)) && "cmd+c".equals(G7InputMap.keyChord(31, 0x10000)) && "ctrl+shift+a".equals(G7InputMap.keyChord(29, 0x1001)) && "enter".equals(G7InputMap.keyChord(66, 0))
                && "cmd+ctrl+alt+shift+a".equals(G7InputMap.keyChord(29, 0x10000 | 0x1000 | 0x2 | 0x1)) && G7InputMap.keyChord(24, 0x1) == null, "chords carry the held modifiers; volume keys stay with Android");
            check(G7InputMap.allowed(G7InputMap.key(G7InputMap.keyChord(29, 0x10000 | 0x1000 | 0x2 | 0x1))) && !G7InputMap.allowed(G7InputMap.key("a+b+c+d+e+f")), "every chord keyChord builds passes the filter; 6 names do not");
        }
        // the run object: what it writes to the runner and what it keeps as the trail
        final java.io.ByteArrayOutputStream sink = new java.io.ByteArrayOutputStream();
        Process fake = new Process() {
            public java.io.OutputStream getOutputStream() { return sink; }
            public java.io.InputStream getInputStream() { return new java.io.ByteArrayInputStream(new byte[0]); }
            public java.io.InputStream getErrorStream() { return new java.io.ByteArrayInputStream(new byte[0]); }
            public int waitFor() { return 0; }
            public int exitValue() { return 0; }
            public void destroy() { }
        };
        G7CloneBoot.Run run = new G7CloneBoot.Run(fake, "x.txt");
        check(run.sendInject("inject key enter") == null && sink.toString().equals("inject key enter\n"), "an allowed line is written once, with a newline");
        check(run.sendInject("quit") != null && run.sendInject("inject key enter\nquit") != null && sink.toString().equals("inject key enter\n"), "a refused line writes nothing");
        check(run.injectTail().contains("app: sent to the runner's input: 'inject key enter'") && run.injectTail().contains("refused"), "the trail records the app's steps");
        run.injectNote("INJECT: start: key enter (guest pointer feedback known) | kbd reports delivered-to-guest-buffer 0 | guest consumption: unknown");
        check(run.injectTail().endsWith("guest consumption: unknown\n"), "the runner's lines are kept after the app's");
        System.out.println(fail == 0 ? "PASS G7InputMapTest" : "FAIL G7InputMapTest");
        System.exit(fail == 0 ? 0 : 1);
    }
}
