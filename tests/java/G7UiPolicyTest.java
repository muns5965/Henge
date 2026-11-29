package dev.muns.hengeprobe;

public class G7UiPolicyTest {
    static int bad;
    static void ok(boolean c, String m) { System.out.println((c ? "PASS " : "FAIL ") + m); if (!c) bad++; }
    public static void main(String[] a) {
        ok(G7UiPolicy.pairAction(false, "unknown", false) == G7UiPolicy.PairAction.NONE, "no pair: start allowed");
        ok(G7UiPolicy.pairAction(true, "in_progress", false) == G7UiPolicy.PairAction.OFFER_ISOLATE, "in_progress pair: isolate-and-reload is offered");
        ok(G7UiPolicy.pairAction(true, "in_progress", true) == G7UiPolicy.PairAction.RECOVER_FIRST, "an interrupted isolation is recovered first");
        ok(G7UiPolicy.pairAction(true, "done", false) == G7UiPolicy.PairAction.KEEP_DONE, "done pair is kept");
        ok(G7UiPolicy.pairAction(true, "unknown", false) == G7UiPolicy.PairAction.BLOCK_UNKNOWN, "unreadable state: nothing offered");
        ok(G7UiPolicy.openBootMenu(true, 0, "done", false), "success + done: boot menu");
        ok(!G7UiPolicy.openBootMenu(true, 0, "done", true), "only once per run");
        ok(!G7UiPolicy.openBootMenu(true, 0, "in_progress", false) && !G7UiPolicy.openBootMenu(true, 5, "done", false) && !G7UiPolicy.openBootMenu(false, 0, "done", false), "not on failure, not before the end, not without state=done");
        ok(G7UiPolicy.offerText("x").contains("in_progress") && G7UiPolicy.offerText("").endsWith("있습니다."), "offer text");
        System.out.println(bad == 0 ? "ALL PASS" : "FAIL: " + bad);
        System.exit(bad == 0 ? 0 : 1);
    }
}
