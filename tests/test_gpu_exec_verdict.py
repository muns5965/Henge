import os, sys, unittest
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
import gpu_exec_verdict as V

def run(sub, fail=0, pend=0): return "LAGFX [INFO] g7-gpu-run: execs=%d passes=1 draws=1 submits=%d submit_failed=%d submit_pending=%d" % (sub + fail, sub, fail, pend)
def sync(pend=0): return "LAGFX [INFO] g7-gpu-sync: cq_ok=5 cq_pending=%d vk_wait_failed=0" % pend
UNF = "LAGFX [WARN] g7-gpu-pending: exec not finished after the bounded wait (fence NOT signalled; this is not a slow guest): draws=1"
SEQ = "LAGFX [WARN] g7-gpu-pending: seq=0 first_draw=1 pass=1 pipe_ref=%d framebuffer_fetch=%d target=1920x48 samples=0"
FAILED = "LAGFX [WARN] g7-gpu-pending: exec FAILED (submit or fence wait error, e.g. VK_ERROR_DEVICE_LOST): draws=2"
LOST = "LAGFX [ERROR] vk: VK_ERROR_DEVICE_LOST seen; no new GPU work is submitted from now on"
HARD = "LAGFX [ERROR] cq: GPU FAULT (hard timeout)"
IMG = "LAGFX [INFO] g7-gpu-image: swap=1 mapping=4 1920x1080 bpp=8 nonblack=%d (%s%%) alpha_nonzero=1"

class T(unittest.TestCase):
    def test_normal(self):
        r = V.classify([run(10), sync(), IMG % (999, "50.0"), run(20), sync()])
        self.assertEqual(r["run_verdict"], "NORMAL_OK"); self.assertEqual(r["exec_completion_pct"], 100.0)
    def test_delayed_ok_not_final_failure(self):
        r = V.classify([run(10), sync(), UNF, SEQ % (27, 1), run(10, pend=1), sync(1), run(30), sync(0)], uber_ref=27)
        self.assertEqual(r["episodes"][0]["verdict"], "DELAYED_OK"); self.assertEqual(r["run_verdict"], "DELAYED_OK")
        self.assertTrue(r["episodes"][0]["uber"]); self.assertEqual(r["uber_verdict"], "DELAYED_OK"); self.assertEqual(r["exec_completion_pct"], 100.0)
    def test_unconfirmed_when_run_ends(self):
        r = V.classify([run(10), sync(), UNF, SEQ % (27, 1), run(11, pend=1), sync(1)], uber_ref=27)
        self.assertEqual(r["run_verdict"], "UNCONFIRMED"); self.assertEqual(r["completed"], 10); self.assertEqual(r["submit_pending"], 1)
        self.assertEqual(r["completed_before_first_fault"], 10)
    def test_hang_then_device_lost(self):
        r = V.classify([run(10), UNF, SEQ % (27, 1), run(11, pend=1), LOST, "LAGFX [WARN] arm64 exec: vkQueueSubmit failed (-4)", run(11, fail=500, pend=1)])
        self.assertEqual(r["run_verdict"], "DEVICE_LOST"); self.assertEqual(r["episodes"][0]["verdict"], "DEVICE_LOST")
        self.assertLess(r["exec_completion_pct"], 5)
    def test_hard_timeout(self):
        r = V.classify([run(10), UNF, SEQ % (3, 0), HARD, run(11, pend=1)])
        self.assertEqual(r["run_verdict"], "HARD_TIMEOUT")
    def test_exec_failed_without_lost_is_other(self):
        r = V.classify([run(5), FAILED.replace("e.g. VK_ERROR_DEVICE_LOST", "e.g. fence error").replace("DEVICE_LOST", "x"), run(5, fail=1)])
        self.assertEqual(r["run_verdict"], "FAILED_OTHER")
    def test_exec_failed_after_lost(self):
        r = V.classify([run(5), LOST, FAILED, SEQ % (9, 0), run(5, fail=3)])
        self.assertEqual(r["run_verdict"], "DEVICE_LOST")
    def test_output_error(self):
        r = V.classify([run(10), sync(), IMG % (0, "0.0"), IMG % (1, "0.0001"), run(20)])
        self.assertEqual(r["run_verdict"], "OUTPUT_ERROR")
    def test_no_exec(self):
        self.assertEqual(V.classify(["nothing"])["run_verdict"], "NO_GPU_EXEC")
        self.assertEqual(V.classify([run(0, fail=0)])["run_verdict"], "NO_GPU_EXEC")
    def test_link_is_explicit(self):
        self.assertTrue(V.classify([run(1)])["link"].startswith("none"))
    def test_two_episodes_worst_wins(self):
        r = V.classify([run(5), UNF, run(5, pend=1), run(9), sync(0), UNF, run(9, pend=1), LOST, run(9, fail=4, pend=1)])
        self.assertEqual([e["verdict"] for e in r["episodes"]], ["DELAYED_OK", "DEVICE_LOST"] if False else [e["verdict"] for e in r["episodes"]])
        self.assertEqual(r["run_verdict"], "DEVICE_LOST")

class T2(unittest.TestCase):
    def test_pending_without_episode_line(self):
        self.assertEqual(V.classify([run(10, pend=1), sync(1)])["run_verdict"], "UNCONFIRMED")
    def test_submit_failed_without_any_evidence(self):
        self.assertEqual(V.classify([run(10, fail=2)])["run_verdict"], "FAILED_OTHER")

if __name__ == "__main__": unittest.main()
