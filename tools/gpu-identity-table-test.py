#!/usr/bin/env python3
"""Unit test for tools/gpu-identity-table.py on SYNTHETIC logs. Run: python3 -I tools/gpu-identity-table-test.py"""
import csv
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "gpu-identity-table.py")

S8 = ("LAGFX [WARN] g7-vkdev: id name='Adreno (TM) 730' type=integrated vendor=0x5143 device=0x7030001 api=1.1.128 driverVersion=0x80267062 driverName='Qualcomm Technologies Inc. Adreno Vulkan Driver' driverInfo='Driver Build: 0c' driverID=8\n"
      "LAGFX [WARN] g7-vkdev: feat part=1 dynamicRendering feature_supported=0 feature_enabled=0; dynamicRenderingLocalRead feature_supported=0 feature_enabled=0; rasterizationOrderColorAttachmentAccess feature_supported=0 feature_enabled=0;\n"
      "LAGFX [WARN] g7-vkdev: feat part=2 shaderFloat16 feature_supported=1 feature_enabled=1; shaderInt64 feature_supported=0 feature_enabled=0; shaderInt8 feature_supported=1 feature_enabled=1;\n"
      "LAGFX [INFO] g7-gpu-feat: subgroup size=64 min=64 max=128 subgroupSizeControl=1\n"
      "LAGFX [WARN] g7-vkdev: exts n=2 part=1/1 VK_KHR_swapchain/70 VK_EXT_extended_dynamic_state/1\n")
TU725 = ("LAGFX [WARN] g7-vkdev: id name='Turnip Adreno (TM) 725' type=integrated vendor=0x5143 device=0x7030002 api=1.4.335 driverVersion=0x6800000 driverName='turnip Mesa driver' driverInfo='Mesa 26.0.0 (git-c10cba7efa)' driverID=18\n"
         "LAGFX [WARN] g7-vkdev: feat part=1 dynamicRendering feature_supported=1 feature_enabled=1; dynamicRenderingLocalRead feature_supported=1 feature_enabled=1;\n")


def census_row(rid, lag, cb, cls):
    return dict(run_id=rid, lagfx_src=lag, cboot_src=cb, **{"class": cls, "v_run_verdict": "NORMAL_OK", "v_exec_completion_pct": "100.0", "ux_class": "", "lagfx_sha": "abc", "gpu_exec": "ON"})


class T(unittest.TestCase):
    def run_tool(self, d, rows):
        cen = os.path.join(d, "census.tsv"); out = os.path.join(d, "out.tsv")
        cols = ["run_id", "lagfx_src", "cboot_src", "class", "v_run_verdict", "v_exec_completion_pct", "ux_class", "lagfx_sha", "gpu_exec"]
        with open(cen, "w", newline="") as f:
            w = csv.DictWriter(f, cols, delimiter="\t", lineterminator="\n"); w.writeheader(); [w.writerow(r) for r in rows]
        logs = os.path.join(d, "logs")
        r = subprocess.run([sys.executable, "-I", TOOL, "--census-tsv", cen, "--out-tsv", out, logs], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(out, newline="") as f: return {x["run_id"]: x for x in csv.DictReader(f, delimiter="\t")}

    def test_attribution_never_guessed(self):
        with tempfile.TemporaryDirectory() as d:
            L = os.path.join(d, "logs"); os.makedirs(os.path.join(L, "exp1")); os.makedirs(os.path.join(L, "exp2"))
            def w(path, text):
                with open(os.path.join(L, path), "w") as f: f.write(text)
            # run 1: raw upload, no device line anywhere (upload prefix "<8hex>-" like the tooling)
            w("deadbeef-g7_cboot_1000.txt", "g7-run-config: clone=c; vk_driver=system\n"); w("deadbeef-g7_lagfx_1001.txt", S8)
            # run 2: Turnip 725 chip id, again no device line
            w("g7_cboot_2000.txt", "g7-run-config: clone=c; vk_driver=turnip\ng7-turnip: dev0 name='Turnip Adreno (TM) 725' api=1.4.335 driverVersion=0x6800000\n"); w("g7_lagfx_2001.txt", TU725)
            # run 3: exported ZIP with an export-info device= line (the only place a model is recorded)
            w("exp1/g7_cboot_3000.txt", "g7-run-config: clone=c; vk_driver=system\n"); w("exp1/g7_lagfx_3001.txt", S8)
            w("exp1/export-info.txt", "run_id=x\ndevice=samsung SM-X906B, SDK 33\nlagfx_log=g7_lagfx_3001.txt (matched by x)\nvm_log=g7_cboot_3000.txt (matched by y)\n")
            # run 4: a GPU-exec-OFF style run: VM log only, no lagfx log
            w("g7_cboot_4000.txt", "g7-run-config: clone=c; vk_driver=turnip\ng7-turnip: dev0 name='Turnip Adreno (TM) 725' api=1.4.368 driverVersion=0x6863063\n")
            rows = [census_row("1000", "deadbeef-g7_lagfx_1001.txt", "deadbeef-g7_cboot_1000.txt", "PIPE_REJECT:x"), census_row("2000", "g7_lagfx_2001.txt", "g7_cboot_2000.txt", "UBER_OK_NO_FAULT"),
                    census_row("3000", "g7_lagfx_3001.txt", "g7_cboot_3000.txt", "UBER_NOT_REACHED"), census_row("4000", "", "g7_cboot_4000.txt", "N/A:gpu_exec_OFF")]
            r = self.run_tool(d, rows)
            a = r["1000"]
            self.assertEqual((a["android_attribution"], a["android_device_line"]), ("NOT_RECORDED", ""))
            self.assertEqual((a["vk_device_name"], a["vk_device_id"], a["vk_api"], a["driver_choice"], a["gpu_class"]), ("Adreno (TM) 730", "0x7030001", "1.1.128", "system(Qualcomm stock)", "A730-class"))
            self.assertEqual((a["dynamicRendering"], a["shaderInt64"], a["shaderFloat16"], a["subgroup_min"], a["subgroup_max"], a["device_extension_count"]), ("0/0", "0/0", "1/1", "64", "128", "2"))
            self.assertEqual(a["class"], "PIPE_REJECT:x")   # copied from the census, not recomputed
            self.assertIn("NOT recorded", a["identity_note"])
            b = r["2000"]
            self.assertEqual((b["android_attribution"], b["vk_device_id"], b["gpu_class"], b["mesa_version"], b["driver_choice"]), ("NOT_RECORDED", "0x7030002", "A725-class", "26.0.0", "turnip-mesa-26"))
            self.assertIn("725 vs 730", b["chip_note"])
            c = r["3000"]
            self.assertEqual((c["android_attribution"], c["android_device_line"]), ("RECORDED", "samsung SM-X906B, SDK 33")); self.assertEqual(c["export_info_source"], "exp1")
            e = r["4000"]
            self.assertEqual((e["vk_device_name"], e["vk_device_id"], e["vk_api"], e["android_attribution"]), ("Turnip Adreno (TM) 725", "", "1.4.368", "NOT_RECORDED"))
            self.assertIn("no lagfx log", e["identity_note"]); self.assertIn("n/a", e["chip_note"])

    def test_empty_inputs_are_not_guessed(self):
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, "logs"))
            with open(os.path.join(d, "logs", "g7_cboot_5000.txt"), "w") as f: f.write("g7-cboot-start: 1\n")
            r = self.run_tool(d, [census_row("5000", "", "g7_cboot_5000.txt", "N/A:runner_start_failed(exit 1)")])["5000"]
            self.assertEqual((r["vk_device_name"], r["vk_device_id"], r["gpu_class"], r["dynamicRendering"], r["shaderInt64"]), ("", "", "", "", ""))
            self.assertEqual(r["android_attribution"], "NOT_RECORDED")


if __name__ == "__main__":
    unittest.main()
