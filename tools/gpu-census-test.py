#!/usr/bin/env python3
"""Unit test for tools/gpu-census.py on SYNTHETIC logs (no device files). Run: python3 -I tools/gpu-census-test.py"""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
CENSUS = os.path.join(HERE, "gpu-census.py")

UBER_VS = "832025a0a2babf46"
UBER_FS = "42efc320b0621ead"


def cboot(sha, exec_on=True, lagfx_name=None, clone="clone-003"):
    L = ["g7-gpu-options: gpu_exec=%s (x); jit_mb=256; jit_exact=OFF; build henge=1111111111111111111111111111111111111111 lagfx=%s; spv_ssa=OFF (unset)"
         % ("ON" if exec_on else "OFF", sha * 12),
         "g7-run-config: clone=%s; usb_mode=0; vk_driver=turnip-a8xx" % clone]
    if lagfx_name:
        L.append("g7-lagfx-log: %s (the GPU log of this run)" % lagfx_name)
    L.append("ui_runner_vm_clone VERDICT: vm_stop_confirmed=1 stop_kind=time-limit outcome=host-stop uptime_s=181")
    return "\n".join(L) + "\n"


def vkdev(turnip=True):
    if turnip:
        return ("LAGFX [WARN] g7-vkdev: id name='Adreno (TM) 840' type=integrated vendor=0x5143 device=0x44050a31 api=1.4.368 "
                "driverVersion=0x6863063 driverName='turnip Mesa driver' driverInfo='Mesa 27.0.0-devel (git-x)' driverID=18")
    return ("LAGFX [WARN] g7-vkdev: id name='Adreno (TM) 840' type=integrated vendor=0x5143 device=0x44050a31 api=1.3.0 "
            "driverVersion=0x8034a013 driverName='Qualcomm Technologies Inc. Adreno Vulkan Driver' driverInfo='512.x' driverID=1")


def lagfx(turnip=True, uber="ok", fault=(), image=None, submit_failed=0, draws_ok=10):
    """uber: ok | fail | xlate | none; fault: tuple of 'unfinished' | 'lost'; image: nonblack % or None"""
    L = ["LAGFX [INIT ] pid=1 level=trace build=Nov 29 2026 12:03:56 - /x/g7_lagfx_2.txt opened", vkdev(turnip),
         "LAGFX [trace] air_bitcode_reader: STRTAB resolved fn[0] 'VfxXgh' (arena+1, len=6)",
         "LAGFX [trace] air_bitcode_reader: STRTAB resolved fn[0] 'A2Xghfc' (arena+2, len=7)"]
    if uber == "ok":
        L.append("LAGFX [WARN] g7-pipe-slow-vk: vkCreateGraphicsPipelines alone took 30000 ms (VkResult 0) vs_spirv=7628 B hash=%s fs_spirv=255588 B hash=%s" % (UBER_VS, UBER_FS))
    elif uber == "fail":
        L.append("LAGFX [WARN] g7-pipe-slow-vk: vkCreateGraphicsPipelines alone took 200 ms (VkResult -13) vs_spirv=7628 B hash=%s fs_spirv=255588 B hash=%s" % (UBER_VS, UBER_FS))
    elif uber == "xlate":
        L.append("LAGFX [WARN] translate: 'VfxXgh' (bitcode hash b3ff20dfe0a6ec31) not translated (status -4, Int64 narrowing refusal)")
    L.append("LAGFX [INFO] g7-gpu-pipe: resolved=3 failed=0[x=0] built=3 build_failed=0")
    for f in fault:
        if f == "unfinished":
            L.append("LAGFX [WARN] g7-gpu-pending: exec not finished after the bounded wait (fence NOT signalled; this is not a slow guest)")
        elif f == "lost":
            L.append("LAGFX [ERROR] VK_ERROR_DEVICE_LOST seen")
    L.append("LAGFX [INFO] g7-gpu-run: execs=5 passes=5 draws=10 submits=5 submit_failed=%d" % submit_failed)
    L.append("LAGFX [INFO] g7-draw-summary: draws=10(+10) ok=%d(+%d) no_pipeline=0(+0)" % (draws_ok, draws_ok))
    if image is not None:
        L.append("LAGFX [INFO] g7-gpu-image: swap=1 mapping=1 1920x1080 bpp=8 nonblack=1325 (%s%%) alpha_nonzero=1 brightest=1.0000 at (1,1)" % image)
    return "\n".join(L) + "\n"


def make_run(d, rid, sha, **kw):
    exec_on = kw.pop("exec_on", True)
    lname = "g7_lagfx_%d.txt" % (rid + 1)
    with open(os.path.join(d, "g7_cboot_%d.txt" % rid), "w") as f:
        f.write(cboot(sha, exec_on, lname if exec_on else None))
    if exec_on:
        with open(os.path.join(d, lname), "w") as f:
            f.write(lagfx(**kw))


class CensusTest(unittest.TestCase):
    def run_census(self, d, *extra):
        out = os.path.join(d, "out.tsv")
        p = subprocess.run([sys.executable, "-I", CENSUS, "--out-tsv", out] + list(extra) + [d],
                           capture_output=True, text=True, timeout=60)
        self.assertEqual(p.returncode, 0, p.stderr)
        with open(out) as f:
            rows = [ln.rstrip("\n").split("\t") for ln in f]
        hdr = rows[0]
        return [dict(zip(hdr, r)) for r in rows[1:]], p.stdout

    def test_classification_and_staged(self):
        with tempfile.TemporaryDirectory() as d:
            make_run(d, 1000, "a", uber="ok", fault=("unfinished", "lost"), image=0.5)       # hang then DEVICE_LOST
            make_run(d, 2000, "a", uber="ok", fault=("unfinished",), image=3.0)               # hang, run ended (clone-004 shape)
            make_run(d, 3000, "b", uber="ok", image=50.0)                                     # no fault
            make_run(d, 4000, "b", turnip=False, uber="fail")                                 # QC -13
            make_run(d, 5000, "b", turnip=False, uber="xlate")                                # translate refused
            make_run(d, 6000, "b", exec_on=False)                                             # GPU exec off
            rows, out = self.run_census(d, "--staged")
            cls = {r["run_id"]: r["class"] for r in rows}
            self.assertEqual(cls["1000"], "FINAL_FAIL:uber_built_then_gpu_fault")
            # fence unfinished WITHOUT DEVICE_LOST must be its own class, never a success
            self.assertEqual(cls["2000"], "UNCONFIRMED:uber_built_fence_unfinished_at_end")
            self.assertEqual(cls["3000"], "UBER_OK_NO_FAULT")
            self.assertEqual(cls["4000"], "PIPE_FAIL:uber_build_failed")
            self.assertTrue(cls["5000"].startswith("XLATE_REFUSED"), cls["5000"])
            self.assertEqual(cls["6000"], "N/A:gpu_exec_OFF")
            by = {r["run_id"]: r for r in rows}
            self.assertEqual(by["2000"]["n_exec_unfinished_pending"], "1")
            self.assertEqual(by["2000"]["n_device_lost_seen"], "0")
            # staged summary: 5 ON runs; Uber built 3; correct output never measured
            self.assertIn("| ALL GPU-ON runs | 5 | 3/5 (60%) |", out)
            self.assertIn("Fence (no unsignalled/lost/timeout)", out)
            self.assertIn("| 3 | 1 | 2 | 2 | 1 |", out)  # ST2: built 3, no fault 1, unsigned 2, before-lost 2, lost 1
            for line in out.splitlines():
                if line.startswith("| ALL GPU-ON runs | 5 | 3/5"):
                    self.assertTrue(line.rstrip().endswith("| unmeasured |"), line)

    def test_verdict_columns(self):
        vp = os.environ.get("GPU_EXEC_VERDICT_PY")
        cands = [vp, os.path.join(HERE, "gpu_exec_verdict.py"), "/home/claude/wt6-I-henge/tools/gpu_exec_verdict.py"]
        vp = next((c for c in cands if c and os.path.isfile(c)), None)
        if not vp:
            self.skipTest("tools/gpu_exec_verdict.py not in this checkout")
        env = dict(os.environ, GPU_EXEC_VERDICT_PY=vp)
        with tempfile.TemporaryDirectory() as d:
            make_run(d, 1000, "a", uber="ok", fault=("unfinished", "lost"), image=0.5)
            make_run(d, 2000, "a", uber="ok", fault=("unfinished",), image=3.0)
            make_run(d, 3000, "b", uber="ok", image=50.0)
            out = os.path.join(d, "o.tsv")
            p = subprocess.run([sys.executable, "-I", CENSUS, "--out-tsv", out, "--staged", d], capture_output=True, text=True, timeout=60, env=env)
            self.assertEqual(p.returncode, 0, p.stderr)
            with open(out) as f:
                rows = [ln.rstrip("\n").split("\t") for ln in f]
            by = {r["run_id"]: r for r in (dict(zip(rows[0], x)) for x in rows[1:])}
            self.assertEqual(by["1000"]["v_run_verdict"], "DEVICE_LOST")
            self.assertEqual(by["2000"]["v_run_verdict"], "UNCONFIRMED")   # fence unsigned, run ended: not a success, not DEVICE_LOST
            self.assertEqual(by["3000"]["v_run_verdict"], "NORMAL_OK")
            self.assertIn("### ST5.", p.stdout)
            self.assertIn("| ALL GPU-ON runs | 3 | 1 | 0 | 1 | 0 | 0 | 1 |", p.stdout)

    def test_no_verdict_module_degrades(self):
        with tempfile.TemporaryDirectory() as d:
            make_run(d, 1000, "a", uber="ok")
            env = dict(os.environ, GPU_EXEC_VERDICT_PY=os.path.join(d, "missing.py"))
            p = subprocess.run([sys.executable, "-I", CENSUS, "--staged", d], capture_output=True, text=True, timeout=60, env=env)
            self.assertEqual(p.returncode, 0, p.stderr)
            if not os.path.isfile(os.path.join(HERE, "gpu_exec_verdict.py")):
                self.assertIn("verdict module tools/gpu_exec_verdict.py not available", p.stdout)

    def test_unmeasured_output_without_readback(self):
        with tempfile.TemporaryDirectory() as d:
            make_run(d, 1000, "a", uber="ok", image=None)
            _, out = self.run_census(d, "--staged")
            row = [ln for ln in out.splitlines() if ln.startswith("| ALL GPU-ON runs")][0]
            cells = [c.strip() for c in row.strip("|").split("|")]
            self.assertEqual(cells[6], "unmeasured")  # Output signal: no gpu_image line -> unmeasured, not 0 %
            self.assertEqual(cells[7], "unmeasured")

    def test_prefixed_names_and_sha_groups(self):
        with tempfile.TemporaryDirectory() as d:
            make_run(d, 1000, "a", uber="ok", fault=("unfinished", "lost"))
            make_run(d, 2000, "b", uber="ok")
            for n in os.listdir(d):  # upload tooling prefixes an 8-hex id
                if n.startswith("g7_"):
                    os.rename(os.path.join(d, n), os.path.join(d, "0a1b2c3d-" + n))
            rows, out = self.run_census(d, "--staged")
            self.assertEqual(len(rows), 2)
            self.assertIn("aaaaaaaaa / TU", out)
            self.assertIn("bbbbbbbbb / TU", out)
            self.assertIn("Fence +100", out)  # previous sha failed the fence, next did not

    def test_staged_md_file(self):
        with tempfile.TemporaryDirectory() as d:
            make_run(d, 1000, "a", uber="ok")
            md = os.path.join(d, "st.md")
            self.run_census(d, "--staged-md", md)
            with open(md) as f:
                self.assertIn("ST4.", f.read())


if __name__ == "__main__":
    unittest.main(verbosity=2)
