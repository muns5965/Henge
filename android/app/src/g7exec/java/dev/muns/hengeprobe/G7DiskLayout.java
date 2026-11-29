package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * [G7-EXEC] READ-ONLY look at the partition table (GPT) of a restored disk image: which partitions exist, their type, name and size, and whether a separate recovery
 * container is there. It opens the file for reading only, reads at most the GPT header and 128 entries, never writes, and says "no GPT" instead of guessing.
 * What it does NOT see: volumes inside an APFS container (a "Recovery" volume of the main container would not show here), so "no recovery partition" is only about the GPT.
 */
final class G7DiskLayout {
    static final String APFS = "7C3457EF-0000-11AA-AA11-00306543ECAC", APFS_RECOVERY = "52637672-7900-11AA-AA11-00306543ECAC", APFS_ISC = "69646961-6700-11AA-AA11-00306543ECAC", EFI = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B";
    static final class Part { final String type, name; final long firstLba, lastLba, sector; Part(String t, String n, long f, long l, long s) { type = t; name = n; firstLba = f; lastLba = l; sector = s; } long bytes() { return (lastLba - firstLba + 1) * sector; } }
    static final class Layout { boolean gpt; long sector; String error; final List<Part> parts = new ArrayList<>(); }

    static String guid(byte[] b, int o) {   // GPT stores the first three groups little endian
        return String.format(Locale.ROOT, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", b[o + 3], b[o + 2], b[o + 1], b[o], b[o + 5], b[o + 4], b[o + 7], b[o + 6], b[o + 8], b[o + 9], b[o + 10], b[o + 11], b[o + 12], b[o + 13], b[o + 14], b[o + 15]);
    }

    static Layout read(File image) {
        Layout r = new Layout();
        try (RandomAccessFile f = new RandomAccessFile(image, "r")) {
            for (long ss : new long[] { 512, 4096 }) {
                byte[] h = new byte[92];
                if (f.length() < ss * 2 + 92) continue;
                f.seek(ss); f.readFully(h);
                if (!new String(h, 0, 8, StandardCharsets.US_ASCII).equals("EFI PART")) continue;
                ByteBuffer b = ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN);
                long entLba = b.getLong(72); int n = b.getInt(80), es = b.getInt(84);
                if (n <= 0 || n > 128 || es < 128 || es > 512 || entLba <= 0 || entLba > 1L << 20) { r.error = "GPT header fields out of range"; return r; }
                byte[] t = new byte[n * es];
                if (f.length() < entLba * ss + t.length) { r.error = "GPT entry table is cut off"; return r; }
                f.seek(entLba * ss); f.readFully(t);
                r.gpt = true; r.sector = ss;
                for (int i = 0; i < n; i++) {
                    int o = i * es; boolean empty = true;
                    for (int k = 0; k < 16; k++) if (t[o + k] != 0) { empty = false; break; }
                    if (empty) continue;
                    long first = ByteBuffer.wrap(t, o + 32, 8).order(ByteOrder.LITTLE_ENDIAN).getLong(), last = ByteBuffer.wrap(t, o + 40, 8).order(ByteOrder.LITTLE_ENDIAN).getLong();
                    if (last < first) continue;
                    String name = new String(t, o + 56, 72, StandardCharsets.UTF_16LE); int z = name.indexOf('\0'); if (z >= 0) name = name.substring(0, z);
                    r.parts.add(new Part(guid(t, o), name, first, last, ss));
                }
                return r;
            }
            r.error = "no GPT signature at sector 1 (512 or 4096 byte sectors)";
        } catch (IOException | RuntimeException e) { r.error = "cannot read: " + e.getClass().getSimpleName(); }
        return r;
    }

    static String typeName(String g) { return g.equals(APFS) ? "APFS" : g.equals(APFS_RECOVERY) ? "APFS-Recovery" : g.equals(APFS_ISC) ? "APFS-ISC" : g.equals(EFI) ? "EFI" : "other(" + g + ")"; }
    static int count(Layout l, String type) { int c = 0; for (Part p : l.parts) if (p.type.equals(type)) c++; return c; }

    /** One line for a pick list. */
    static String summary(Layout l) {
        if (!l.gpt) return "디스크 파티션: 읽지 못함(" + l.error + ")";
        int rec = count(l, APFS_RECOVERY);
        return "디스크 파티션 " + l.parts.size() + "개(GPT, 섹터 " + l.sector + "B): APFS " + count(l, APFS) + ", 복구 컨테이너(APFS-Recovery) " + (rec > 0 ? rec + "개 있음" : "없음") + " — APFS 안의 볼륨은 이 표에 나오지 않음";
    }

    /** One line per partition for the manifest. */
    static String manifest(Layout l, String clone) {
        StringBuilder sb = new StringBuilder();
        sb.append("run_clone_disk_gpt=").append(l.gpt ? "yes sector=" + l.sector : "no (" + l.error + ")").append('\n');
        if (!l.gpt) return sb.toString();
        for (int i = 0; i < l.parts.size(); i++) { Part p = l.parts.get(i); sb.append("run_clone_disk_part").append(i + 1).append('=').append(typeName(p.type)).append(" name=\"").append(p.name).append("\" bytes=").append(p.bytes()).append(" first_lba=").append(p.firstLba).append('\n'); }
        sb.append("run_clone_disk_recovery_container=").append(count(l, APFS_RECOVERY) > 0 ? "present" : "absent in GPT (volumes inside an APFS container are not looked at)").append('\n');
        return sb.toString();
    }
}
