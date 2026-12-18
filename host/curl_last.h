#ifndef HENGEVM_CURL_LAST_H
#define HENGEVM_CURL_LAST_H
/* What the curl stand-in (curl_mbedtls.c) saw during the LAST curl_easy_perform on the calling thread. The record is cleared at the start of every perform, so
   it describes that request only (all its redirect hops), never an earlier one, and it is read on the same thread right after the call returns.
   It exists because one return code cannot say everything: a connection refused by the policy hook is returned as CURLE_UNSUPPORTED_PROTOCOL (libtatsu does not
   retry that code), and policy_denied tells it apart from a real unsupported protocol. */
typedef struct {
    int policy_denied;      /* the request ended because EVERY address of a hop was refused by the connect hook (so no connect() was made for that hop) */
    int addrs_denied;       /* addresses refused by the hook during this request */
    int addrs_tried;        /* addresses the hook allowed, i.e. connect() was called */
    int connected;          /* a TCP connection was established */
    int tls_done;           /* the TLS handshake completed (certificate verified) */
    int request_sent;       /* the request, body included, was written to the connection */
    int http_status;        /* status line received (0 = none) */
    int too_large;          /* stopped by the body or header size cap */
    long long body_to_cb;   /* body bytes handed to the write callback */
    size_t max_buf;         /* largest capacity any internal line/request buffer reached */
    /* numbers only, for telling an instant local failure from a network one (all 0 = nothing went wrong at that step) */
    int gai_rc;             /* getaddrinfo() return code of the last lookup that failed (EAI_*, or -1 for "no result") */
    int sock_errno;         /* errno of the first socket() that failed (EMFILE, ENOMEM, ...) */
    int conn_errno;         /* errno / SO_ERROR of the last connect() that failed (-1 = it timed out or was stopped) */
    int tls_rc;             /* mbedtls return code (negative) of a failed handshake */
    int dns_ms, tcp_ms, tls_ms;   /* milliseconds spent in name lookup, TCP connect (all addresses tried) and the TLS handshake of the LAST connection attempt (0 = step not reached) */
    int addrs_v4, addrs_v6;       /* addresses the lookup returned, by family */
    unsigned verify_flags;  /* mbedtls certificate verify flags of a failed handshake (0x8 = issuer not trusted, 0x4 = name mismatch, 0x1 = expired; 0xFFFFFFFF = not checked) */
    /* INSTR-002 (measurement only, appended; nothing above changed). The dns/tcp/tls_ms above describe the LAST connection attempt; these cover EVERY connection and hop of the request. */
    int conns;              /* connection attempts (a name lookup was started), redirect hops included */
    int redirect_hops;      /* hops that ended in a redirect that was followed */
    int dns_ms_sum, tcp_ms_sum, tls_ms_sum;   /* summed over every connection attempt of the request */
    int ttfb_ms_sum;        /* request fully written -> first byte of the status line, summed over hops */
    int redirect_ms;        /* wall time of the hops that ended in a followed redirect (connect, request, headers) */
    int body_ms;            /* last hop: end of the headers -> end of the body (0 when there was none) */
    int recv_calls;         /* recv() system calls on this thread during the request (the read-ahead buffer, when on, makes this smaller than bio_calls) */
    int poll_calls;         /* poll() system calls on this thread during the request (connect, send and receive waits) */
    int bio_calls;          /* times the TLS/plain layer asked for bytes (bio_recv calls); recv_calls/bio_calls shows what the read-ahead saved */
    int recv_buffer;        /* 1 when the read-ahead buffer was on for this request */
    int conn_reused;        /* 1 when the request went out on a kept-alive connection of an earlier request (no lookup, connect or handshake: conns, tls_ms_sum stay 0) */
    int reuse_fail;         /* times a reused connection was found dead before any response byte and the request was repeated on a new connection */
    char tls_version[12];   /* of the last completed handshake, e.g. "TLSv1.3"; empty = none or plain http */
    char tls_cipher[56];    /* e.g. "TLS1-3-AES-256-GCM-SHA384" (mbedtls name) */
} HvCurlLast;

void hv_curl_last(HvCurlLast *out);
/* Read-ahead buffer for receiving (INSTR-002 / DL-001 step "bio_recv buffer"). 1 = on: bytes are read from the socket in pieces of up to 32 KiB and handed to the TLS layer from there,
   and poll() is called only when the socket has nothing to read (recv returned EAGAIN), instead of poll()+recv() for every 5-byte record header and every record body. Timeouts,
   deadline, cancel flag and progress callbacks are checked exactly as before (before every read, buffered or not). Default OFF; the environment variable HV_CURL_RECVBUF=1 turns it on
   for the process when this function was never called. Applies to connections opened after the call. */
void hv_curl_set_recv_buffer(int on);
int hv_curl_recv_buffer(void);
/* Connection reuse (DL-001). 1 = send "Connection: keep-alive" on GET requests and keep the TLS connection idle after a complete, length-delimited HTTP/1.1 response so the same
   thread's next request to the same scheme/host/port skips lookup, connect and handshake. At most one idle connection per thread, dropped after 30 s idle, on any error, timeout,
   cancel, redirect, server "Connection: close", extra bytes, or a different host. A reused connection that was already dead before any response byte is replaced once.
   Default OFF (every request is "Connection: close"); $HV_CURL_KEEPALIVE=1 turns it on when this was never called. hv_curl_pool_close() closes this thread's idle connection
   (also done when the thread exits). */
void hv_curl_set_keepalive(int on);
int hv_curl_keepalive(void);
void hv_curl_pool_close(void);
/* Thread-local cap on the DECODED response body (after chunked framing is removed; this client does no content decompression). 0 = none (the default). Header
   bytes have their own fixed cap. An over-long body ends the request with CURLE_FILESIZE_EXCEEDED before the bytes reach the write callback. */
/* Returns the cap that was set before (0 = none), so a caller can put it back. */
long long hv_curl_set_body_cap(long long bytes);

/* Opens ONE connection exactly as a transfer would (name lookup, TCP, and for https the TLS handshake with the same trust anchors and the certificate and name checks)
   and closes it again: no request is written, nothing is read. Returns the CURLcode that curl_easy_perform would have given for the connection step. `last` gets the record
   of that attempt. At most `limit_ms` milliseconds (0 = 15000). Same thread: the record is thread-local. Used by the network probe (host/net_probe.c). */
int hv_curl_probe(const char *host, const char *port, int https, long limit_ms, HvCurlLast *last);

#endif
