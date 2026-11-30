package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.zip.Adler32;

/**
 * [G7-EXEC] NVRAM variable editor for a COPY of an AUX image (Java twin of tools/g7-nvram-edit.py; same rules, same bytes). It never modifies a source file and has NO entry point that
 * writes into an existing file: {@link #writeCopy} creates a NEW file (CREATE_NEW). Nothing in the app calls it on a real clone (a boot-mode variable is not confirmed), it exists so the format
 * can be exercised on synthetic images first. That the guest uses the CHRP 'nvram' format and the bank-flip rule below is [I] (public apple-nvram crate), not confirmed on a real image.
 * Rules: the ACTIVE partition (highest generation) is edited in memory; section sizes and CHRP section headers are kept; unchanged entries keep their raw bytes (escapes included);
 * generation = active + 1; Adler-32 recomputed over bytes 20..end of the 2nd section; target = the other valid partition when there is one, else the active one in place. No Android classes.
 */
public final class G7NvramWrite {
    private G7NvramWrite() { }

    public static final class Result { public final byte[] region; public final int fromOffset, toOffset; public final long generation; public final boolean inPlace;
        Result(byte[] r, int f, int t, long g, boolean ip) { region = r; fromOffset = f; toOffset = t; generation = g; inPlace = ip; } }

    /** 0x00 run -> 0xFF n, 0xFF run -> 0xFF 0x80|n (n up to 0x7f), everything else as is. */
    static byte[] escape(byte[] v) {
        java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
        for (int i = 0; i < v.length; ) {
            int b = v[i] & 0xFF;
            if (b == 0 || b == 0xFF) {
                int n = 1; while (i + n < v.length && (v[i + n] & 0xFF) == b && n < 0x7F) n++;
                o.write(0xFF); o.write((b == 0xFF ? 0x80 : 0) | n); i += n;
            } else { o.write(b); i++; }
        }
        return o.toByteArray();
    }

    private static final class Ent { final byte[] name; byte[] raw; Ent(byte[] n, byte[] r) { name = n; raw = r; } }

    /** op: set (value != null) or delete (value == null). Returns the new region (same length) or throws IOException (nothing is written anywhere). */
    public static Result edit(byte[] region, String section, String name, byte[] value) throws IOException {
        return editAll(region, new String[] {section}, new String[] {name}, new byte[][] {value});
    }

    public static Result editAll(byte[] region, String[] sections, String[] names, byte[][] values) throws IOException {
        List<G7BootEnvCompare.Part> parts = G7BootEnvCompare.findPartitions(region);
        G7BootEnvCompare.Part act = G7BootEnvCompare.active(parts);
        if (act == null) throw new IOException("no valid 'nvram' partition (checksum/Adler) in the region; nothing written");
        if (!act.little) throw new IOException("only the big-endian reading explained this partition; not confirmed, refusing to write");
        G7BootEnvCompare.Part target = act;
        for (G7BootEnvCompare.Part p : parts) if (p.ok && p != act && (target == act || p.offset > target.offset)) target = p;
        List<List<Ent>> secs = new ArrayList<>();
        for (G7BootEnvCompare.Section s : act.sections) {
            List<Ent> l = new ArrayList<>();
            for (G7BootEnvCompare.Entry e : s.entries) l.add(new Ent(e.name, e.raw != null ? e.raw : escape(e.value)));
            secs.add(l);
        }
        for (int k = 0; k < names.length; k++) {
            int si = -1; for (int i = 0; i < act.sections.size(); i++) if (act.sections.get(i).name.equals(sections[k])) si = i;
            if (si < 0) throw new IOException("section '" + sections[k] + "' not in the partition");
            byte[] nm = names[k].getBytes(StandardCharsets.ISO_8859_1);
            if (nm.length == 0 || names[k].indexOf('=') >= 0 || names[k].indexOf('\0') >= 0) throw new IOException("bad variable name");
            List<Ent> l = secs.get(si); int idx = -1;
            for (int i = 0; i < l.size(); i++) if (Arrays.equals(l.get(i).name, nm)) { idx = i; break; }
            if (values[k] == null) { if (idx < 0) throw new IOException("variable " + sections[k] + "/" + names[k] + " not found"); l.remove(idx); }
            else if (idx < 0) l.add(new Ent(nm, escape(values[k]))); else l.get(idx).raw = escape(values[k]);
        }
        byte[] out = region.clone();
        java.io.ByteArrayOutputStream nb = new java.io.ByteArrayOutputStream();
        for (int si = 0; si < act.sections.size(); si++) {
            G7BootEnvCompare.Section s = act.sections.get(si);
            int cap = s.bytes - 16, used = 0;
            java.io.ByteArrayOutputStream body = new java.io.ByteArrayOutputStream();
            for (Ent e : secs.get(si)) { body.write(e.name, 0, e.name.length); body.write('='); body.write(e.raw, 0, e.raw.length); body.write(0); }
            used = body.size();
            if (used > cap) throw new IOException("section '" + s.name + "' is full: " + used + " bytes needed, " + cap + " available; nothing written");
            nb.write(region, act.offset + s.offset, 16); nb.write(body.toByteArray(), 0, used);
            for (int i = used; i < cap; i++) nb.write(0);
        }
        byte[] n = nb.toByteArray(); int t = target.offset;
        System.arraycopy(region, act.offset, out, t, 16);
        long gen = (act.generation + 1) & 0xFFFFFFFFL;
        for (int i = 0; i < 4; i++) out[t + 20 + i] = (byte) (gen >> (8 * i));
        System.arraycopy(region, act.offset + 24, out, t + 24, 8);
        System.arraycopy(n, 0, out, t + 32, n.length);
        Adler32 ad = new Adler32(); ad.update(out, t + 20, 12 + n.length);
        long a = ad.getValue();
        for (int i = 0; i < 4; i++) out[t + 16 + i] = (byte) (a >> (8 * i));
        return new Result(out, act.offset, t, gen, target == act);
    }

    /** Copies srcAux to a NEW file outAux (CREATE_NEW; refused when it exists, is a link, or is the same file as srcAux) and replaces only the NVRAM region bytes in the copy. srcAux is opened read-only. */
    public static Result writeCopy(File srcAux, File outAux, String section, String name, byte[] value) throws IOException {
        if (Files.isSymbolicLink(srcAux.toPath()) || !Files.isRegularFile(srcAux.toPath(), LinkOption.NOFOLLOW_LINKS)) throw new IOException("source is not a regular file");
        if (Files.exists(outAux.toPath(), LinkOption.NOFOLLOW_LINKS)) throw new IOException("output exists, refusing to overwrite");
        byte[] region = G7BootEnvCompare.readRegion(srcAux);
        Result r = edit(region, section, name, value);
        Files.copy(srcAux.toPath(), outAux.toPath());   // REPLACE_EXISTING is not given: fails (and removes nothing) if the file appeared meanwhile
        try (RandomAccessFile f = new RandomAccessFile(outAux, "rw")) { f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(r.region); }
        catch (IOException e) { try { Files.deleteIfExists(outAux.toPath()); } catch (IOException ignored) { } throw e; }   // only our own just-made copy
        return r;
    }

    /** Exact byte differences of two equal-length regions as ranges (ranges closer than 8 equal bytes are merged), text identical to diff_report() of tools/g7-nvram-edit.py. Pure function. */
    public static List<String> diffLines(byte[] a, byte[] b, long start) {
        List<int[]> rng = new ArrayList<>(); int n = a.length, total = 0;
        for (int i = 0; i < n; ) {
            if (a[i] != b[i]) { int j = i, last = i; while (j < n && j - last <= 8) { if (a[j] != b[j]) last = j; j++; } rng.add(new int[] {i, last + 1}); i = last + 1; } else i++;
        }
        for (int i = 0; i < n; i++) if (a[i] != b[i]) total++;
        List<String> l = new ArrayList<>();
        l.add("byte diff (" + rng.size() + " range(s), " + total + " differing byte(s)); offsets = region +0x.. [guest aux 0x..]");
        for (int[] r : rng) l.add("  +0x" + Integer.toHexString(r[0]) + "..+0x" + Integer.toHexString(r[1]) + " [0x" + Long.toHexString(start + r[0]) + "] " + (r[1] - r[0]) + " byte(s) old=" + hex(a, r[0], r[1]) + " new=" + hex(b, r[0], r[1]));
        return l;
    }

    private static String hex(byte[] x, int from, int to) {
        StringBuilder sb = new StringBuilder(); int e = Math.min(to, from + 16);
        for (int i = from; i < e; i++) sb.append(String.format("%02x", x[i] & 0xFF));
        return sb.append(to - from > 16 ? ".." : "").toString();
    }
}
