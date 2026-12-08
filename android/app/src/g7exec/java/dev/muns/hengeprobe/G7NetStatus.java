package dev.muns.hengeprobe;

import java.util.HashMap;
import java.util.Map;

/**
 * [G7-EXEC] Reads the runner's "g7-net-status:" line (host/net_status.h, written by host/vm.c) and says, in words that never over-claim, what the guest network is.
 * State: OFF / REQUESTED / ATTACH_OK / ATTACH_FAILED(reason). Stages the HOST saw at the virtio-net boundary: dhcp, dns, tcp, tls. ATTACH_OK only means libslirp started; "internet on" is never printed.
 * A checkbox that asked for the network but whose run log has no status line is "REQUESTED, result unknown", not on. TLS completion is never claimed (the host cannot see inside TLS). No Android classes.
 */
public final class G7NetStatus {
    private G7NetStatus() { }

    public static final String PREFIX = "g7-net-status:";
    public static final class Parsed {
        public final String state, reason, dhcp, dns, tcp, tls, evidence;
        Parsed(Map<String, String> m) {
            state = m.getOrDefault("state", "?"); reason = m.getOrDefault("reason", "none"); dhcp = m.getOrDefault("dhcp", "none"); dns = m.getOrDefault("dns", "none");
            tcp = m.getOrDefault("tcp", "none"); tls = m.getOrDefault("tls", "none"); evidence = m.getOrDefault("evidence", "none");
        }
    }

    /** The LAST status line in the log text (the latest sample), or null when there is none or it is malformed (no known state). */
    public static Parsed parseLast(String logText) {
        if (logText == null) return null;
        String last = null;
        for (String l : logText.split("\n")) { int i = l.indexOf(PREFIX); if (i >= 0) last = l.substring(i + PREFIX.length()); }
        if (last == null) return null;
        int paren = last.indexOf(" (");
        if (paren >= 0) last = last.substring(0, paren);
        Map<String, String> m = new HashMap<>();
        for (String tok : last.trim().split("\\s+")) { int eq = tok.indexOf('='); if (eq > 0) m.put(tok.substring(0, eq), tok.substring(eq + 1)); }
        String st = m.get("state");
        if (st == null || !(st.equals("OFF") || st.equals("REQUESTED") || st.equals("ATTACH_OK") || st.equals("ATTACH_FAILED"))) return null;
        return new Parsed(m);
    }

    /** One Korean line for the person. requestedByOption = the start dialog's guest-network box was checked. */
    public static String describe(boolean requestedByOption, Parsed p) {
        if (p == null) return requestedByOption
                ? "게스트 네트워크: 요청됨 — 실행 로그에 상태 줄(g7-net-status)이 없어 연결됐는지 알 수 없습니다(켜졌다고 말할 수 없음)."
                : "게스트 네트워크: 꺼짐(요청하지 않음).";
        switch (p.state) {
            case "OFF": return "게스트 네트워크: 꺼짐" + (requestedByOption ? " — 옵션을 켰지만 러너가 끈 상태로 보고했습니다(" + p.reason + ")" : "") + ".";
            case "REQUESTED": return "게스트 네트워크: 요청됨, 연결 시도 중 또는 결과 미보고 — 아직 연결됐다고 말할 수 없습니다.";
            case "ATTACH_FAILED": return "게스트 네트워크: 연결 실패(" + p.reason + ") — 게스트는 네트워크 없이 실행됩니다.";
            default: break;
        }
        StringBuilder b = new StringBuilder("게스트 네트워크: NAT 장치 연결됨(ATTACH_OK, 인터넷 동작을 뜻하지 않음) · DHCP ").append(p.dhcp).append(" · DNS ").append(p.dns).append(" · TCP ").append(p.tcp).append(" · TLS ").append(p.tls);
        switch (p.evidence) {
            case "tls_server_hello": b.append(" — 확인된 것: 서버가 TLS 핸드셰이크 첫 응답을 보냄(핸드셰이크 완료·인증서 검증은 호스트가 볼 수 없음)."); break;
            case "tcp_established": b.append(" — 확인된 것: TCP 연결이 NAT를 통해 맺어짐(TLS는 확인 안 됨)."); break;
            case "dns_answered": b.append(" — 확인된 것: DNS 응답까지(TCP 연결은 아직 안 보임)."); break;
            case "dhcp_ack": b.append(" — 확인된 것: DHCP 주소 배정까지(DNS·TCP 아직 안 보임)."); break;
            default: b.append(" — 아직 게스트 트래픽이 보이지 않음."); break;
        }
        return b.toString();
    }
}
