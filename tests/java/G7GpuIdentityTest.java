package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** export-info GPU identity lines from a run's own logs: S8-class (stock 730, 1.1), Y700-style Turnip with chip id 0x7030002, GPU-off run, truncated extension list. */
public class G7GpuIdentityTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static File w(File d, String n, String s) throws Exception { File f = new File(d, n); Files.write(f.toPath(), s.getBytes(StandardCharsets.UTF_8)); return f; }
    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("gid").toFile();
        String s8 = "LAGFX [WARN] g7-vkdev: id name='Adreno (TM) 730' type=integrated vendor=0x5143 device=0x7030001 api=1.1.128 driverVersion=0x80267062 driverName='Qualcomm Technologies Inc. Adreno Vulkan Driver' driverInfo='Driver Build: 0c393b63cf' driverID=0 conformance=1.1.0.0\n"
            + "LAGFX [WARN] g7-vkdev: exts n=3 part=1/2 VK_KHR_swapchain/70 VK_EXT_extended_dynamic_state/1\n"
            + "LAGFX [WARN] g7-vkdev: exts n=3 part=2/2 VK_KHR_maintenance1/2\n"
            + "LAGFX [WARN] g7-probe: api=1.1.128 v12{f16=0 i8=0 sb8=0 bda=0} v11{sb16=1 vptr=1 vptrsb=1} v13{dynr=0 sync2=0} ext{dynr=0 bda=0 sync2=0}\n";
        String o = G7GpuIdentity.lines(w(d, "g7_lagfx_1.txt", s8), null);
        check("S8: name, chip id 0x7030001, api 1.1.128, stock driver", o.contains("gpu_name=Adreno (TM) 730") && o.contains("gpu_device_id=0x7030001") && o.contains("Adreno 730 (v1)") && o.contains("gpu_vulkan_api=1.1.128") && o.contains("Qualcomm Technologies Inc. Adreno Vulkan Driver"));
        check("S8: dynamicRendering ABSENT is stated with the legacy env", o.contains("gpu_lagfx_hard_requirement_dynamicRendering=ABSENT") && o.contains("LAGFX_VK_LEGACY_RENDERPASS_GPU=1"));
        check("S8: extension list parsed from both parts, sorted, count matches", o.contains("gpu_extensions_reported=3 gpu_extensions_parsed=3") && o.contains("gpu_extensions=VK_EXT_extended_dynamic_state,VK_KHR_maintenance1,VK_KHR_swapchain") && !o.contains("MISMATCH"));
        String y = "LAGFX [WARN] g7-vkdev: id name='Turnip Adreno (TM) 725' type=integrated vendor=0x5143 device=0x7030002 api=1.4.368 driverVersion=0x6863063 driverName='turnip Mesa driver' driverInfo='Mesa 27.0.0-devel (git-674c54fd70)' driverID=18 conformance=1.4.6.1\n"
            + "LAGFX [INFO] g7-probe: api=1.4.368 v12{f16=1 i8=1 sb8=1 bda=1} v11{sb16=1 vptr=1 vptrsb=1} v13{dynr=1 sync2=1} ext{dynr=1 bda=1 sync2=1}\n"
            + "LAGFX [WARN] g7-vkdev: exts n=5 part=1/1 VK_KHR_swapchain/70\n";
        o = G7GpuIdentity.lines(w(d, "g7_lagfx_2.txt", y), null);
        check("Y700-style Turnip: device id 0x7030002 with the 725/730 note, api 1.4.368, dynamicRendering present", o.contains("gpu_device_id=0x7030002") && o.contains("'Adreno 725'") && o.contains("settles 725 vs 730") && o.contains("gpu_vulkan_api=1.4.368") && o.contains("dynamicRendering=present") && o.contains("gpu_driver_id=18"));
        check("a list shorter than the reported count is flagged", o.contains("gpu_extensions_reported=5 gpu_extensions_parsed=1") && o.contains("MISMATCH"));
        String cb = "g7-turnip: dev0 name='Turnip Adreno (TM) 725' api=1.4.368 driverVersion=0x6863063\ng7-turnip: dev0 driverName='turnip Mesa driver' driverID=18 driverInfo='Mesa 27.0.0-devel (git-x)'\n";
        o = G7GpuIdentity.lines(null, w(d, "g7_cboot_3.txt", cb));
        check("no library log (GPU OFF) but a Turnip VM log: name from g7-turnip, says there is no chip id", o.contains("gpu_name=Turnip Adreno (TM) 725") && o.contains("no chip id there") && o.contains("gpu_vulkan_api=1.4.368"));
        o = G7GpuIdentity.lines(null, w(d, "g7_cboot_4.txt", "g7-cboot-start: 1\n"));
        check("nothing logged: UNKNOWN plus the way to get it, one line", o.startsWith("gpu_name=UNKNOWN") && o.contains("GPU 호환 검사") && o.indexOf('\n') == o.length() - 1);
        o = G7GpuIdentity.lines(new File(d, "missing"), null);
        check("missing files never throw", o.startsWith("gpu_name=UNKNOWN"));
        // --- one-line identity (task #21): Android model + SoC + Vulkan name / device id / chip / driver / attribution; never guessed from the chip id
        String tag = G7GpuIdentity.deviceTag("samsung", "SM-X906B", 33, "gts8;x", "qcom", "QTI", "SM8450");
        check("deviceTag: model, SDK, device, hardware, soc; ';' and ',' inside a value are scrubbed", tag.equals("samsung SM-X906B, SDK 33, device gts8 x, hardware qcom, soc QTI SM8450"));
        check("deviceTag: missing parts become n/a", G7GpuIdentity.deviceTag(null, "", 29, null, null, null, null).equals("n/a n/a, SDK 29, device n/a, hardware n/a, soc n/a n/a"));
        String cbDev = "g7-run-config: clone=c; run_id=1; usb_mode=0; vk_driver=system; rom_sha256=x; rom_bytes=5; device=" + tag + "\n";
        check("deviceFromCboot reads the device= option; absent -> null", G7GpuIdentity.deviceFromCboot(cbDev).equals(tag) && G7GpuIdentity.deviceFromCboot("g7-run-config: clone=c; vk_driver=system\n") == null && G7GpuIdentity.deviceFromCboot(null) == null);
        o = G7GpuIdentity.lines(w(d, "g7_lagfx_5.txt", s8), w(d, "g7_cboot_5.txt", cbDev));
        String idl = o.substring(o.indexOf("gpu_identity="), o.indexOf('\n', o.indexOf("gpu_identity=")));
        check("identity line (S8-class log + VM log device=): android, SoC, name, chip id 0x7030001, api, driver, RECORDED", idl.contains("android=\"" + tag + "\"") && idl.contains("soc=\"QTI SM8450\"") && idl.contains("vk_name=\"Adreno (TM) 730\"")
            && idl.contains("vendor=0x5143 device_id=0x7030001") && idl.contains("Adreno 730 (v1)") && idl.contains("api=1.1.128") && idl.contains("Qualcomm Technologies Inc. Adreno Vulkan Driver") && idl.endsWith("attribution=RECORDED"));
        check("identity line is exactly one line", idl.indexOf('\n') < 0 && o.indexOf("gpu_identity=") < o.indexOf("gpu_name="));
        o = G7GpuIdentity.lines(w(d, "g7_lagfx_6.txt", y), null);
        idl = o.substring(o.indexOf("gpu_identity="), o.indexOf('\n', o.indexOf("gpu_identity=")));
        check("no device anywhere: attribution=NOT_RECORDED, soc NOT_RECORDED, chip 0x7030002 note still printed (725 vs 730 NOT decided)", idl.contains("android=\"NOT_RECORDED\"") && idl.contains("soc=\"NOT_RECORDED\"") && idl.endsWith("attribution=NOT_RECORDED") && idl.contains("device_id=0x7030002") && idl.contains("settles 725 vs 730"));
        o = G7GpuIdentity.lines(w(d, "g7_lagfx_7.txt", y), null, "samsung SM-S948N, SDK 37");
        idl = o.substring(o.indexOf("gpu_identity="), o.indexOf('\n', o.indexOf("gpu_identity=")));
        check("only the exporter's device (older VM log): labelled RECORDED_BY_EXPORTER_ONLY, SoC still NOT_RECORDED when the line has none", idl.contains("android=\"samsung SM-S948N, SDK 37\"") && idl.contains("soc=\"NOT_RECORDED\"") && idl.endsWith("attribution=RECORDED_BY_EXPORTER_ONLY"));
        o = G7GpuIdentity.lines(w(d, "g7_lagfx_8.txt", y), w(d, "g7_cboot_8.txt", cbDev), "OTHER PHONE");
        check("the VM log's own device wins over the exporter's", o.contains("android=\"" + tag + "\"") && !o.contains("OTHER PHONE"));
        o = G7GpuIdentity.lines(null, w(d, "g7_cboot_9.txt", cbDev));
        check("GPU OFF run with a device= in the VM log: identity line (vk n/a) then the UNKNOWN line", o.startsWith("gpu_identity=android=\"" + tag + "\"") && o.contains("vk_name=\"n/a\"") && o.contains("\ngpu_name=UNKNOWN"));
        System.out.println(failed == 0 ? "ALL PASS" : "FAILED " + failed);
        System.exit(failed == 0 ? 0 : 1);
    }
}
