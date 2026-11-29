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

    /** The text of the isolate-and-reload offer. */
    static String offerText(String freeText) {
        return "끝나지 않은(in_progress) 설치 쌍이 남아 있습니다. 복원 도구는 이어받기를 지원하지 않아 그대로 다시 쓰지 않습니다.\n"
            + "'격리 후 새로 시작'을 누르면 디스크·AUX·상태 파일을 archives 폴더로 옮기기만 하고(삭제·덮어쓰기·복사 없음), 그 다음 동의에 다시 체크하고 시작하면 처음부터 새로 복원합니다. "
            + "격리된 쌍은 저장공간 관리에서 지울 수 있습니다." + (freeText == null || freeText.isEmpty() ? "" : "\n" + freeText);
    }
}
