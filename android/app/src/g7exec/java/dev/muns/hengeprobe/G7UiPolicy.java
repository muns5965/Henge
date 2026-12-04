package dev.muns.hengeprobe;

/** Pure screen decisions of the G7 execution screen (no Android classes, no file access) so a plain JVM test covers them. */
final class G7UiPolicy {
    private G7UiPolicy() { }

    enum PairAction {
        NONE,            // no install pair: a new restore may start
        OFFER_ISOLATE,   // a pair left "in_progress": offer isolate-and-reload, never reuse it silently (the restore tool cannot resume it)
        RECOVER_FIRST,   // an isolation was interrupted: recovery comes first
        KEEP_DONE,       // a finished pair: kept; it is booted (via a clone), not restored again
        BLOCK_UNKNOWN    // a pair whose state cannot be read: nothing is offered that moves or reuses it
    }

    /** state: G7Storage.stateOf of vm/g7_state.txt; havePair: any of the pair's files exists; isolationPending: G7Isolation.pending. */
    static PairAction pairAction(boolean havePair, String state, boolean isolationPending) {
        if (isolationPending) return PairAction.RECOVER_FIRST;
        if (!havePair) return PairAction.NONE;
        if ("in_progress".equals(state)) return PairAction.OFFER_ISOLATE;
        if ("done".equals(state)) return PairAction.KEEP_DONE;
        return PairAction.BLOCK_UNKNOWN;
    }

    /** True when the screen should jump to the boot menu once: the run ended with exit code 0 AND the pair says state=done AND this run was not handled before. */
    static boolean openBootMenu(boolean finished, int exitCode, String pairState, boolean alreadyHandled) {
        return finished && exitCode == 0 && "done".equals(pairState) && !alreadyHandled;
    }

    /** The macOS-restore menu is always on screen. What it OFFERS depends on the install-pair state, NOT on whether the IPSW file exists (IPSW present and restore done are different facts). */
    enum RestoreOffer { NONE_RUNNING, PREPARE_FIRST, START_NEW, RECOVER_ISOLATION, ISOLATE_THEN_NEW, BLOCKED_BY_COW, UNREADABLE }

    /** deps = COW clones using the finished original as base ("?" alone with NO clones folder = nothing to protect; "?" with an existing but unreadable clones folder blocks, exactly like the engine: fail closed). */
    static boolean blockedByCow(java.util.List<String> deps, boolean clonesDirExists) { return deps != null && !deps.isEmpty() && !(deps.size() == 1 && "?".equals(deps.get(0)) && !clonesDirExists); }

    static RestoreOffer restoreOffer(boolean live, PairAction pair, boolean filesReady, java.util.List<String> deps, boolean clonesDirExists) {
        if (live) return RestoreOffer.NONE_RUNNING;
        if (pair == PairAction.RECOVER_FIRST) return RestoreOffer.RECOVER_ISOLATION;
        if (pair == PairAction.NONE) return filesReady ? RestoreOffer.START_NEW : RestoreOffer.PREPARE_FIRST;
        if (pair == PairAction.BLOCK_UNKNOWN) return RestoreOffer.UNREADABLE;   // the text says nothing is moved, so no moving action is offered
        if (pair == PairAction.KEEP_DONE && blockedByCow(deps, clonesDirExists)) return RestoreOffer.BLOCKED_BY_COW;   // the engine would refuse: not offered at all, the reason is shown
        return RestoreOffer.ISOLATE_THEN_NEW;   // a done / unfinished / unreadable pair is never overwritten or deleted: it is moved to archives first (the engine refuses while COW clones depend on it)
    }

    /** The state lines of the restore menu. deps = COW clones that use the finished original as their base (empty = none). */
    static String restoreStatus(PairAction pair, boolean ipsw, boolean rom, boolean ecid, java.util.List<String> deps) {
        StringBuilder b = new StringBuilder("설치 파일: IPSW ").append(ipsw ? "있음" : "없음").append(", ROM ").append(rom ? "있음" : "없음").append(", ECID ").append(ecid ? "있음" : "없음").append("\n");
        b.append("macOS 복원 상태: ");
        switch (pair) {
            case NONE: b.append("복원본 없음(새로 복원할 수 있음)"); break;
            case KEEP_DONE: b.append("복원 완료 디스크가 있음. 자동 삭제·덮어쓰기는 하지 않습니다."); break;
            case OFFER_ISOLATE: b.append("끝나지 않은 복원본이 있음(이어받기 불가)"); break;
            case RECOVER_FIRST: b.append("끝나지 않은 격리가 있음(먼저 복구해야 함)"); break;
            default: b.append("복원본 상태를 읽을 수 없음(아무것도 옮기거나 지우지 않음)"); break;
        }
        b.append('\n');
        if (deps != null && !deps.isEmpty()) b.append("이 복원본을 기준으로 쓰는 COW 복제본 ").append(deps).append(": 있는 동안은 격리(보관)가 거부되어 복원본이 보호됩니다.\n");
        return b.toString();
    }

    /** The text of the isolate-and-reload offer. */
    static String offerText(String freeText) {
        return "끝나지 않은(in_progress) 설치 쌍이 남아 있습니다. 복원 도구는 이어받기를 지원하지 않아 그대로 다시 쓰지 않습니다.\n"
            + "'격리 후 새로 시작'을 누르면 디스크·AUX·상태 파일을 archives 폴더로 옮기기만 하고(삭제·덮어쓰기·복사 없음), 그 다음 동의에 다시 체크하고 시작하면 처음부터 새로 복원합니다. "
            + "격리된 쌍은 저장공간 관리에서 지울 수 있습니다." + (freeText == null || freeText.isEmpty() ? "" : "\n" + freeText);
    }
}
