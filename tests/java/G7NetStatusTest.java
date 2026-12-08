package dev.muns.hengeprobe;

/** G7NetStatus: the status line of host/net_status.h in, honest words out. Lines are literals written from the documented format, not produced by the C code. */
public class G7NetStatusTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static String line(String state, String reason, String dhcp, String dns, String tcp, String tls, String ev) {
        return "g7-net-status: state=" + state + " reason=" + reason + " dhcp=" + dhcp + " dns=" + dns + " tcp=" + tcp + " tls=" + tls + " evidence=" + ev + " dns_q=1 dns_ok=1 share_route=not_asked (host view of frames at the virtio-net boundary; a successful attach only means libslirp started, not that the network works; tls completion is never claimed)";
    }
    public static void main(String[] a) {
        G7NetStatus.Parsed ok0 = G7NetStatus.parseLast("x\n" + line("ATTACH_OK", "none", "none", "none", "none", "none", "none") + "\ny");
        String d0 = G7NetStatus.describe(true, ok0);
        check("ATTACH_OK with no traffic: says NAT device attached, not internet, no traffic seen", ok0 != null && d0.contains("ATTACH_OK") && d0.contains("인터넷 동작을 뜻하지 않음") && d0.contains("트래픽이 보이지 않음"));
        G7NetStatus.Parsed f = G7NetStatus.parseLast(line("ATTACH_FAILED", "slirp_new_returned_null", "none", "none", "none", "none", "none"));
        String df = G7NetStatus.describe(true, f);
        check("ATTACH_FAILED: reason shown, 'failed', no success words", df.contains("연결 실패(slirp_new_returned_null)") && !df.contains("켜짐") && !df.contains("연결됨"));
        check("REQUESTED: not connected yet", G7NetStatus.describe(true, G7NetStatus.parseLast(line("REQUESTED", "none", "none", "none", "none", "none", "none"))).contains("연결됐다고 말할 수 없습니다"));
        check("option checked but no status line in the log: requested, unknown, never 'on'", G7NetStatus.describe(true, G7NetStatus.parseLast("ui_runner_vm_clone: started\n")).contains("알 수 없습니다") && !G7NetStatus.describe(true, null).contains("켜짐"));
        check("option not checked and no line: off", G7NetStatus.describe(false, null).contains("꺼짐"));
        check("OFF although the option was checked: the mismatch is said", G7NetStatus.describe(true, G7NetStatus.parseLast(line("OFF", "no_net_in_config", "none", "none", "none", "none", "none"))).contains("no_net_in_config"));
        String dt = G7NetStatus.describe(true, G7NetStatus.parseLast(line("ATTACH_OK", "none", "ack", "answered", "established", "none", "tcp_established")));
        check("tcp_established: TCP reached via NAT, TLS explicitly not confirmed", dt.contains("TCP 연결이 NAT를 통해 맺어짐") && dt.contains("TLS는 확인 안 됨"));
        String ds = G7NetStatus.describe(true, G7NetStatus.parseLast(line("ATTACH_OK", "none", "ack", "answered", "established", "server_hello", "tls_server_hello")));
        check("server_hello: first TLS answer only, completion and certificate check are said to be invisible", ds.contains("첫 응답") && ds.contains("볼 수 없음") && !ds.contains("TLS 성공"));
        check("the LAST line wins (a later sample)", G7NetStatus.parseLast(line("REQUESTED", "none", "none", "none", "none", "none", "none") + "\n" + line("ATTACH_FAILED", "x", "none", "none", "none", "none", "none")).state.equals("ATTACH_FAILED"));
        check("a malformed or unknown-state line is not parsed (null), so it can never read as success", G7NetStatus.parseLast("g7-net-status: state=ON dhcp=ack") == null && G7NetStatus.parseLast("g7-net-status: garbage") == null && G7NetStatus.parseLast(null) == null);
        System.out.println(failed == 0 ? "ALL PASS" : failed + " FAILED");
        System.exit(failed == 0 ? 0 : 1);
    }
}
