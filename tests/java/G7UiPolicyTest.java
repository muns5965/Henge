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
        // restore menu: always on screen; the offer follows the PAIR state, never the IPSW file's existence
        G7UiPolicy.PairAction[] all = G7UiPolicy.PairAction.values();
        boolean done = true;
        for (G7UiPolicy.PairAction p : all) for (boolean ready : new boolean[] {false, true}) {
            G7UiPolicy.RestoreOffer o = G7UiPolicy.restoreOffer(false, p, ready, null, true);
            if (p == G7UiPolicy.PairAction.NONE) done &= o == (ready ? G7UiPolicy.RestoreOffer.START_NEW : G7UiPolicy.RestoreOffer.PREPARE_FIRST);
            else if (p == G7UiPolicy.PairAction.RECOVER_FIRST) done &= o == G7UiPolicy.RestoreOffer.RECOVER_ISOLATION;
            else if (p == G7UiPolicy.PairAction.BLOCK_UNKNOWN) done &= o == G7UiPolicy.RestoreOffer.UNREADABLE;
            else done &= o == G7UiPolicy.RestoreOffer.ISOLATE_THEN_NEW;   // same answer with or without the IPSW: the file is not the restore state
            done &= G7UiPolicy.restoreOffer(true, p, ready, null, true) == G7UiPolicy.RestoreOffer.NONE_RUNNING;
        }
        ok(done, "restore menu offer: by pair state (and files only for a fresh start), nothing while a restore runs");
        ok(G7UiPolicy.restoreOffer(false, G7UiPolicy.PairAction.KEEP_DONE, true, null, true) != G7UiPolicy.RestoreOffer.START_NEW, "a finished restore is never started over directly: it is isolated (moved, not deleted) first");
        String st = G7UiPolicy.restoreStatus(G7UiPolicy.PairAction.KEEP_DONE, true, true, true, java.util.Arrays.asList("clone-002"));
        ok(st.contains("복원 완료") && st.contains("자동 삭제·덮어쓰기는 하지 않습니다") && st.contains("clone-002") && st.contains("보호"), "status names the finished restore and the protecting COW dependents");
        ok(G7UiPolicy.restoreStatus(G7UiPolicy.PairAction.NONE, false, false, false, null).contains("복원본 없음") && G7UiPolicy.restoreStatus(G7UiPolicy.PairAction.BLOCK_UNKNOWN, true, true, true, new java.util.ArrayList<String>()).contains("읽을 수 없음"), "status for no pair / unreadable pair");
        java.util.List<String> one = java.util.Arrays.asList("clone-002");
        ok(G7UiPolicy.restoreOffer(false, G7UiPolicy.PairAction.KEEP_DONE, true, one, true) == G7UiPolicy.RestoreOffer.BLOCKED_BY_COW, "finished restore with COW dependents: no isolate button, reason shown");
        ok(G7UiPolicy.restoreOffer(false, G7UiPolicy.PairAction.KEEP_DONE, true, java.util.Arrays.asList("?"), false) == G7UiPolicy.RestoreOffer.ISOLATE_THEN_NEW, "no clones folder at all: nothing depends on the original (same as the engine)");
        ok(G7UiPolicy.restoreOffer(false, G7UiPolicy.PairAction.KEEP_DONE, true, java.util.Arrays.asList("?"), true) == G7UiPolicy.RestoreOffer.BLOCKED_BY_COW, "a clones folder that exists but cannot be read blocks the isolate (fail closed, same as the engine)");
        ok(G7UiPolicy.restoreOffer(false, G7UiPolicy.PairAction.OFFER_ISOLATE, true, one, true) == G7UiPolicy.RestoreOffer.ISOLATE_THEN_NEW, "an unfinished pair is not an original base: isolate stays offered");
        System.out.println(bad == 0 ? "ALL PASS" : "FAIL: " + bad);
        System.exit(bad == 0 ? 0 : 1);
    }
}
