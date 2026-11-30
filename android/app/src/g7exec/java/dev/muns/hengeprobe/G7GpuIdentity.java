package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.TreeSet;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * "Which GPU / driver was this run on" for export-info.txt, taken ONLY from the run's own logs (no Android API, host-testable):
 * the library log's g7-vkdev id / exts lines and GPU-probe log line, and for a Turnip run the VM log's g7-turnip dev0 lines.
 * Purpose: one export tells a Galaxy Tab S8 (Adreno 730, device id 0x7030001) from a Y700 (device id 0x7030002 = what Mesa names "Adreno 725"),
 * and shows the Vulkan API level, driver, whether dynamicRendering exists, and the full device extension list. A run with GPU execution OFF has no library log:
 * the lines then say UNKNOWN and name the app's own GPU compatibility check as the way to get them. Nothing here is guessed.
 */
final class G7GpuIdentity {
    private G7GpuIdentity() { }

    /** Mesa chip ids of the Adreno 7xx parts seen so far (docs/g7-adreno7xx-compat.md section 0; Mesa freedreno_devices.py comment "Adreno730v3 or Adreno725v1" for 0x07030002). */
    static String chipNote(String deviceHex) {
        if (deviceHex == null) return "unknown";
        switch (deviceHex.toLowerCase()) {
            case "0x7030001": return "Mesa chip id 0x07030001 = Adreno 730 (v1); Galaxy Tab S8 class";
            case "0x7030002": return "Mesa chip id 0x07030002 = the id Mesa labels 'Adreno 725' and also 'Adreno 730 v3'; a stock-driver run prints the marketing name and settles 725 vs 730";
            case "0x44050a31": return "Adreno 840 (Snapdragon 8 Elite Gen 5 class)";
            default: return "no note for this chip id";
        }
    }

    private static String head(File f, int max) {
        if (f == null || !f.isFile()) return null;
        try (InputStream in = Files.newInputStream(f.toPath())) {
            byte[] b = in.readNBytes(max);
            return new String(b, StandardCharsets.UTF_8);
        } catch (IOException | RuntimeException e) { return null; }
    }

    private static String g(String text, String regex) {
        if (text == null) return null;
        Matcher m = Pattern.compile(regex).matcher(text);
        return m.find() ? m.group(1) : null;
    }

    /** Lines "gpu_*=..." (each ends with a newline). lagfx = the run's library log, cboot = the run's VM log; either may be null. */
    static String lines(File lagfx, File cboot) {
        String lg = head(lagfx, 1 << 20), cb = head(cboot, 128 * 1024);
        StringBuilder o = new StringBuilder();
        String id = null;
        if (lg != null) { Matcher m = Pattern.compile("g7-vkdev: id [^\\n]*").matcher(lg); if (m.find()) id = m.group(); }
        String name = g(id, "name='([^']*)'"), dev = g(id, " device=(0x[0-9a-fA-F]+)"), vendor = g(id, "vendor=(0x[0-9a-fA-F]+)"), api = g(id, " api=([0-9.]+)");
        String dname = g(id, "driverName='([^']*)'"), dinfo = g(id, "driverInfo='([^']*)'"), dver = g(id, "driverVersion=(0x[0-9a-fA-F]+)"), did = g(id, "driverID=(\\d+)");
        String src = "library log " + (lagfx == null ? "" : lagfx.getName()) + " (g7-vkdev id line)";
        if (id == null && cb != null) {   // a Turnip run that never reached the library: the VM log's own driver probe
            String t = g(cb, "g7-turnip: dev0 name='([^']*)' api=([0-9.]+) driverVersion=(0x[0-9a-fA-F]+)");
            Matcher m = Pattern.compile("g7-turnip: dev0 name='([^']*)' api=([0-9.]+) driverVersion=(0x[0-9a-fA-F]+)").matcher(cb);
            if (t != null && m.find()) { name = m.group(1); api = m.group(2); dver = m.group(3); dname = g(cb, "dev0 driverName='([^']*)'"); dinfo = g(cb, "driverInfo='([^']*)'"); did = g(cb, "driverID=(\\d+)"); src = "VM log " + cboot.getName() + " (g7-turnip dev0 lines; no chip id there)"; }
        }
        if (name == null) {
            o.append("gpu_name=UNKNOWN (no g7-vkdev line in the library log and no g7-turnip line in the VM log: GPU execution was OFF or the run never reached Vulkan init; ")
             .append("the 'GPU 호환 검사' (G7GpuCompat) or 'Vulkan 보고' button prints the device on its own)\n");
            return o.toString();
        }
        o.append("gpu_name=").append(name).append("   (source: ").append(src).append(")\n");
        o.append("gpu_vendor_id=").append(vendor == null ? "n/a" : vendor).append(" gpu_device_id=").append(dev == null ? "n/a" : dev).append("   (").append(chipNote(dev)).append(")\n");
        o.append("gpu_vulkan_api=").append(api == null ? "n/a" : api).append(" gpu_driver_name=").append(dname == null ? "n/a" : dname).append(" gpu_driver_version=").append(dver == null ? "n/a" : dver)
         .append(" gpu_driver_id=").append(did == null ? "n/a" : did).append(" gpu_driver_info=").append(dinfo == null ? "n/a" : dinfo).append('\n');
        String probe = lg == null ? null : g(lg, "g7-" + "probe: ([^\\n]*)");
        o.append("gpu_probe=").append(probe == null ? "n/a (no GPU-probe log line)" : probe).append('\n');
        String dyn = probe == null ? null : g(probe, "v13\\{dynr=(\\d)");
        String dynExt = probe == null ? null : g(probe, "ext\\{dynr=(\\d)");
        if (dyn != null || dynExt != null) {
            boolean ok = "1".equals(dyn) || "1".equals(dynExt);
            o.append("gpu_lagfx_hard_requirement_dynamicRendering=").append(ok ? "present" : "ABSENT (init is refused unless LAGFX_VK_LEGACY_RENDERPASS_GPU=1; the legacy render-pass path is then used)").append('\n');
        }
        if (lg != null) {   // extension list: "g7-vkdev: exts n=172 part=1/9 VK_xxx/ver VK_yyy/ver ..."
            TreeSet<String> ex = new TreeSet<>(); String n = null;
            Matcher m = Pattern.compile("g7-vkdev: exts n=(\\d+) part=\\d+/\\d+ ([^\\n]*)").matcher(lg);
            while (m.find()) { n = m.group(1); for (String t : m.group(2).trim().split("\\s+")) if (t.startsWith("VK_")) ex.add(t.substring(0, t.indexOf('/') < 0 ? t.length() : t.indexOf('/'))); }
            if (n != null) {
                o.append("gpu_extensions_reported=").append(n).append(" gpu_extensions_parsed=").append(ex.size()).append(ex.size() == Integer.parseInt(n) ? "" : "   (MISMATCH: the log lost part of the list)").append('\n');
                o.append("gpu_extensions=").append(String.join(",", ex)).append('\n');
            } else o.append("gpu_extensions=n/a (no g7-vkdev exts lines in the first 1 MiB of the library log)\n");
        }
        return o.toString();
    }
}
