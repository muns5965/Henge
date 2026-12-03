package dev.muns.hengeprobe;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;

public class G7ExternalDriverTest {
    static int fails = 0;
    static void check(String name, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + name); if (!ok) fails++; }

    /** A minimal ELF64 with a section table: [0]=null, [1]=.dynsym, [2]=.dynstr. Symbols are (name, defined). */
    static byte[] elf(int machine, int cls, int type, String[] names, boolean[] defined, int padTo) {
        ByteArrayOutputStream str = new ByteArrayOutputStream(); str.write(0);
        int[] off = new int[names.length];
        for (int i = 0; i < names.length; i++) { off[i] = str.size(); byte[] nb = names[i].getBytes(); str.write(nb, 0, nb.length); str.write(0); }
        byte[] st = str.toByteArray();
        ByteBuffer sym = ByteBuffer.allocate(24 * (names.length + 1)).order(ByteOrder.LITTLE_ENDIAN);
        for (int i = 0; i < names.length; i++) { int o = 24 * (i + 1); sym.putInt(o, off[i]); sym.putShort(o + 6, (short) (defined[i] ? 5 : 0)); }
        int symOff = 64, strOff = symOff + sym.capacity(), shOff = (strOff + st.length + 7) & ~7;
        int total = Math.max(padTo, shOff + 3 * 64);
        ByteBuffer f = ByteBuffer.allocate(total).order(ByteOrder.LITTLE_ENDIAN);
        f.put(0, (byte) 0x7f); f.put(1, (byte) 'E'); f.put(2, (byte) 'L'); f.put(3, (byte) 'F'); f.put(4, (byte) cls); f.put(5, (byte) 1);
        f.putShort(16, (short) type); f.putShort(18, (short) machine); f.putLong(0x28, shOff); f.putShort(0x3A, (short) 64); f.putShort(0x3C, (short) 3);
        for (int i = 0; i < sym.capacity(); i++) f.put(symOff + i, sym.get(i));
        for (int i = 0; i < st.length; i++) f.put(strOff + i, st[i]);
        int s1 = shOff + 64; f.putInt(s1 + 4, 11); f.putLong(s1 + 0x18, symOff); f.putLong(s1 + 0x20, sym.capacity()); f.putInt(s1 + 0x28, 2);
        int s2 = shOff + 128; f.putInt(s2 + 4, 3); f.putLong(s2 + 0x18, strOff); f.putLong(s2 + 0x20, st.length);
        return f.array();
    }
    static File write(File d, String n, byte[] b) throws IOException { File f = new File(d, n); Files.write(f.toPath(), b); return f; }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("g7extdrv").toFile();
        String[] good = { "vk_icdGetInstanceProcAddr", "vkCreateInstance", "printf" };
        File ok = write(d, "ok.so", elf(183, 2, 3, good, new boolean[] { true, true, false }, 8192));
        G7ExternalDriver.Info i = G7ExternalDriver.inspect(ok);
        check("accepts an AArch64 ET_DYN that exports the ICD symbol", i.ok);
        check("counts defined vk* exports only (imports are not exports): 2", i.vkExports == 2);
        check("stored name is ext- + 12 hex + .so and accepted by isStoredName", G7ExternalDriver.isStoredName(i.storedName) && i.storedName.length() == 19);
        check("isStoredName refuses other names", !G7ExternalDriver.isStoredName("libvulkan_freedreno.so") && !G7ExternalDriver.isStoredName("ext-ZZZZZZZZZZZZ.so") && !G7ExternalDriver.isStoredName("../ext-0123456789ab.so") && !G7ExternalDriver.isStoredName(null));
        check("refuses x86-64", !G7ExternalDriver.inspect(write(d, "x86.so", elf(62, 2, 3, good, new boolean[] { true, true, false }, 8192))).ok);
        check("refuses 32-bit", !G7ExternalDriver.inspect(write(d, "e32.so", elf(183, 1, 3, good, new boolean[] { true, true, false }, 8192))).ok);
        check("refuses an executable (ET_EXEC)", !G7ExternalDriver.inspect(write(d, "exe.so", elf(183, 2, 2, good, new boolean[] { true, true, false }, 8192))).ok);
        check("refuses a library without the ICD export", !G7ExternalDriver.inspect(write(d, "noicd.so", elf(183, 2, 3, new String[] { "vkCreateInstance" }, new boolean[] { true }, 8192))).ok);
        check("an ICD symbol that is only imported does not count", !G7ExternalDriver.inspect(write(d, "imp.so", elf(183, 2, 3, good, new boolean[] { false, true, false }, 8192))).ok);
        check("refuses a text file and a tiny file", !G7ExternalDriver.inspect(write(d, "t.so", new byte[8192])).ok && !G7ExternalDriver.inspect(write(d, "tiny.so", "ELF".getBytes())).ok);
        byte[] cut = elf(183, 2, 3, good, new boolean[] { true, true, false }, 8192); byte[] bad = java.util.Arrays.copyOf(cut, 300);
        check("a truncated ELF is refused without throwing", !G7ExternalDriver.inspect(write(d, "cut.so", java.util.Arrays.copyOf(bad, 4096))).ok);
        check("a missing file is refused", !G7ExternalDriver.inspect(new File(d, "none.so")).ok);
        File store = new File(d, "store");
        G7ExternalDriver.Info imp = G7ExternalDriver.importFrom(new FileInputStream(ok), store, 1 << 30);
        check("import copies under the hash name", imp.ok && new File(store, imp.storedName).isFile() && imp.sha256.equals(i.sha256));
        File[] before = store.listFiles();
        G7ExternalDriver.Info again = G7ExternalDriver.importFrom(new FileInputStream(ok), store, 1 << 30);
        check("importing the same file twice keeps one copy and no .part left", again.ok && store.listFiles().length == before.length && store.listFiles().length == 1);
        G7ExternalDriver.Info rej = G7ExternalDriver.importFrom(new FileInputStream(new File(d, "x86.so")), store, 1 << 30);
        check("a rejected file leaves nothing in the store", !rej.ok && store.listFiles().length == 1);
        G7ExternalDriver.Info big = G7ExternalDriver.importFrom(new FileInputStream(ok), store, 100);
        check("a stream over the limit is refused and leaves nothing", !big.ok && store.listFiles().length == 1);
        System.out.println(fails == 0 ? "G7EXTDRV OK (0 failed)" : "G7EXTDRV FAILED: " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
