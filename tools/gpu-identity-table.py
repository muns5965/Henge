#!/usr/bin/env python3 -I
"""Per-run GPU identity table from existing Henge logs (read-only, stdlib only, nothing from the logs is executed).

  python3 -I tools/gpu-identity-table.py --census-tsv gpu-census-runs.tsv --out-tsv OUT.tsv [--md] DIR [DIR ...]

The outcome class is NOT re-derived here: it is copied from the census TSV that tools/gpu-census.py wrote for the same DIRs
(columns class / v_run_verdict / v_exec_completion_pct / ux_class and the stage counters).  This tool only adds the identity columns:

  * Android model line   - the `device=` line of the export-info.txt whose `vm_log=`/`lagfx_log=` names the run.  No other log carries a model.
                           android_attribution = RECORDED (a device line exists for this run) or NOT_RECORDED (never guessed from the GPU name / chip id).
  * Vulkan identity      - lagfx `g7-vkdev: id` (name, vendor, device id, api, driver) or, without a lagfx log, the VM log `g7-turnip: dev0` lines.
  * driver choice        - cboot `g7-run-config: vk_driver=` (system / turnip / turnip-a8xx; older runs without the option -> `absent`).
  * features             - lagfx `g7-vkdev: feat part=N` (supported/enabled), else `g7-turnip: dev0 features`, else `g7-probe`, else empty (never guessed).
  * chip_note            - what the device id means (Mesa chip id table); it is NOT a statement about the marketing name or the tablet.
"""
import argparse
import csv
import os
import re
import sys

RE_NAME = re.compile(r"^(?:[0-9a-f]{8}-)?(g7_(lagfx|cboot)_(\d+)\.txt)$")
MAX_READ = 1 << 24

CHIP_NOTES = {
    "0x7030001": "Mesa/Turnip chip 0x07030001 = FD730 (S8-class Adreno 730 id; stock Qualcomm driver reports the same id)",
    "0x7030002": "Mesa/Turnip chip 0x07030002 = FD725 (Mesa comment: 'Adreno730v3 or Adreno725v1'); Turnip prints 'Adreno (TM) 725' for it, so 725 vs 730 marketing name is NOT decided by this id",
    "0x44050a31": "Qualcomm id seen for Adreno 840 (SM-S948N class; Turnip A8xx prints the same id)",
}

COLS = ["run_id", "lagfx_file", "cboot_file", "export_info_source", "android_device_line", "android_attribution",
        "vk_driver_opt", "driver_choice", "vk_device_name", "vk_vendor_id", "vk_device_id", "chip_note", "vk_api",
        "driver_name", "driver_version", "driver_id", "driver_info", "mesa_version", "turnip_dev0_name", "turnip_dev0_api",
        "dynamicRendering", "dynamicRenderingLocalRead", "rasterOrderColorAttachmentAccess", "subgroup_size", "subgroup_min", "subgroup_max",
        "shaderInt64", "shaderInt16", "shaderInt8", "shaderFloat16", "device_extension_count",
        "gpu_class", "class", "run_verdict", "exec_completion_pct", "ux_class", "lagfx_sha", "gpu_exec", "identity_note"]


def read_head(path):
    with open(path, errors="replace") as f:
        return f.read(MAX_READ)


def find_logs(dirs):
    """name -> best path (largest copy); export-info dicts keyed by the vm_log / lagfx_log names they name"""
    files, infos = {}, {}
    for d in dirs:
        for root, _, names in os.walk(d):
            for n in names:
                m = RE_NAME.match(n)
                p = os.path.join(root, n)
                if m:
                    key = m.group(1)
                    try: sz = os.path.getsize(p)
                    except OSError: continue
                    if key not in files or sz > files[key][0]: files[key] = (sz, p)
                elif n == "export-info.txt":
                    kv = parse_export_info(read_head(p), p)
                    for k in (kv.get("vm_log"), kv.get("lagfx_log")):
                        if k: infos.setdefault(k, kv)
    return {k: v[1] for k, v in files.items()}, infos


def parse_export_info(text, path):
    kv = {"_path": path}
    for ln in text.splitlines():
        m = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)=(.*)$", ln)
        if m and m.group(1) not in kv:
            v = m.group(2)
            if m.group(1) in ("vm_log", "lagfx_log", "run_id"): v = v.split()[0] if v.split() else ""
            kv[m.group(1)] = v.strip()
    return kv


def tri(sup, en):
    return "" if sup is None else ("%s/%s" % (sup, en if en is not None else "?"))


def parse_lagfx(text):
    d = {}
    m = re.search(r"g7-vkdev: id name='([^']*)'(?: type=\S+)?(?: vendor=(\S+))?(?: device=(\S+))?(?: api=(\S+))?(?: driverVersion=(\S+))?(?: driverName='([^']*)')?(?: driverInfo='([^']*)')?(?: driverID=(\d+))?", text)
    if m:
        d.update(name=m.group(1), vendor=m.group(2), device=m.group(3), api=m.group(4), dver=m.group(5), dname=m.group(6), dinfo=m.group(7), did=m.group(8))
    feats = {}
    for mm in re.finditer(r"g7-vkdev: feat part=\d+ ([^\n]*)", text):
        for t in re.finditer(r"(\w+) feature_supported=(\d) feature_enabled=(\d)", mm.group(1)):
            feats.setdefault(t.group(1), (int(t.group(2)), int(t.group(3))))
    d["feats"] = feats
    m = re.search(r"g7-gpu-feat: local_read_enabled=(\d) raster_order_enabled=(\d)", text)
    if m: d["local_read_enabled"], d["raster_order_enabled"] = int(m.group(1)), int(m.group(2))
    m = re.search(r"g7-gpu-feat: subgroup size=(\d+) min=(\d+) max=(\d+)", text)
    if m: d["sg"] = (int(m.group(1)), int(m.group(2)), int(m.group(3)))
    else:
        m = re.search(r"g7-vkdev: subgroup size=(\d+)", text)
        if m: d["sg"] = (int(m.group(1)), None, None)
    m = re.search(r"g7-gpu-caps: enabled=\[([^\]]*)\] missing=\[([^\]]*)\]", text)
    if m: d["caps_en"], d["caps_mi"] = set(m.group(1).split(",")), set(m.group(2).split(","))
    m = re.search(r"g7-probe: ([^\n]*)", text)
    if m:
        d["probe"] = m.group(1)
        mm = re.search(r"v13\{dynr=(\d)", m.group(1)); me = re.search(r"ext\{dynr=(\d)", m.group(1))
        if mm or me: d["probe_dynr"] = int((mm and mm.group(1) == "1") or (me and me.group(1) == "1"))
    exts = set()
    for mm in re.finditer(r"g7-vkdev: exts n=\d+ part=\d+/\d+ ([^\n]*)", text):
        for t in mm.group(1).split():
            if t.startswith("VK_"): exts.add(t.split("/")[0])
    d["ext_n"] = len(exts) if exts else None
    d["exts"] = exts
    return d


def parse_cboot(text):
    d = {}
    m = re.search(r"g7-run-config: [^\n]*?vk_driver=([a-z0-9_-]+)", text)
    d["vk_driver_opt"] = m.group(1) if m else "absent"
    m = re.search(r"g7-turnip: dev0 name='([^']*)' api=(\S+) driverVersion=(\S+)", text)
    if m: d["tu_name"], d["tu_api"], d["tu_dver"] = m.group(1), m.group(2), m.group(3)
    m = re.search(r"g7-turnip: dev0 driverName='([^']*)' driverID=(\d+) driverInfo='([^']*)'", text)
    if m: d["tu_dname"], d["tu_did"], d["tu_dinfo"] = m.group(1), m.group(2), m.group(3)
    m = re.search(r"g7-turnip: dev0 subgroup size=(\d+)", text)
    if m: d["tu_sg"] = int(m.group(1))
    m = re.search(r"g7-turnip: dev0 features ([^\n]*)", text)
    if m: d["tu_feats"] = dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d)", m.group(1)))
    m = re.search(r"g7-turnip: dev0 device extensions: (\d+)", text)
    if m: d["tu_ext_n"] = int(m.group(1))
    m = re.search(r"g7-probe: ([^\n]*)", text)
    if m: d["probe"] = m.group(1)
    return d


def gpu_class(name, dev):
    """coarse family from the Vulkan name / device id only (a label for grouping, NOT a model attribution)"""
    s = name or ""
    if dev == "0x7030001" or "730" in s: return "A730-class"
    if dev == "0x7030002" or "725" in s: return "A725-class"
    if "840" in s: return "A840"
    return "unknown" if s else ""


def driver_choice(opt, dname, dinfo):
    mesa = re.search(r"Mesa (\S+)", dinfo or "")
    if dname and "turnip" in dname.lower():
        return ("turnip-mesa-%s" % mesa.group(1).split(".")[0] if mesa else "turnip") + ("(a8xx build)" if opt == "turnip-a8xx" else "")
    if dname and "qualcomm" in dname.lower(): return "system(Qualcomm stock)"
    return {"system": "system", "turnip": "turnip", "turnip-a8xx": "turnip(a8xx build)"}.get(opt, "unknown")


def build_row(run, census, files, infos):
    rid = run["run_id"]
    lag_name = (run.get("lagfx_src") or "")[9:] if re.match(r"^[0-9a-f]{8}-", run.get("lagfx_src") or "") else run.get("lagfx_src") or ""
    cb_name = (run.get("cboot_src") or "")[9:] if re.match(r"^[0-9a-f]{8}-", run.get("cboot_src") or "") else run.get("cboot_src") or ""
    lag = parse_lagfx(read_head(files[lag_name])) if lag_name in files else {}
    cb = parse_cboot(read_head(files[cb_name])) if cb_name in files else {}
    info = infos.get(cb_name) or infos.get(lag_name)
    r = dict.fromkeys(COLS, "")
    r.update(run_id=rid, lagfx_file=lag_name, cboot_file=cb_name, lagfx_sha=run.get("lagfx_sha", ""), gpu_exec=run.get("gpu_exec", ""))
    dev_line = (info or {}).get("device", "")
    r["export_info_source"] = os.path.basename(os.path.dirname((info or {}).get("_path", ""))) if info else ""
    r["android_device_line"] = dev_line
    r["android_attribution"] = "RECORDED" if dev_line else "NOT_RECORDED"
    r["vk_driver_opt"] = cb.get("vk_driver_opt", "")
    name = lag.get("name") or cb.get("tu_name") or ""
    dname = lag.get("dname") or cb.get("tu_dname") or ""
    dinfo = lag.get("dinfo") or cb.get("tu_dinfo") or ""
    dev = lag.get("device") or ""
    r.update(vk_device_name=name, vk_vendor_id=lag.get("vendor") or "", vk_device_id=dev, chip_note=CHIP_NOTES.get(dev, "" if dev else "n/a (no lagfx g7-vkdev line; the VM log g7-turnip lines carry no device id)"),
             vk_api=lag.get("api") or cb.get("tu_api", ""), driver_name=dname, driver_version=lag.get("dver") or cb.get("tu_dver", ""),
             driver_id=lag.get("did") or cb.get("tu_did", ""), driver_info=dinfo, mesa_version=(re.search(r"Mesa (\S+)", dinfo) or [None, ""])[1],
             turnip_dev0_name=cb.get("tu_name", ""), turnip_dev0_api=cb.get("tu_api", ""))
    r["driver_choice"] = driver_choice(r["vk_driver_opt"], dname, dinfo)
    r["gpu_class"] = gpu_class(name, dev)
    f = lag.get("feats", {}); tf = cb.get("tu_feats", {})
    dr = tri(*f["dynamicRendering"]) if "dynamicRendering" in f else (("%d/?" % tf["dynamicRendering"]) if "dynamicRendering" in tf else (("%d/?" % lag["probe_dynr"]) if "probe_dynr" in lag else ""))
    r["dynamicRendering"] = dr
    if "dynamicRenderingLocalRead" in f: r["dynamicRenderingLocalRead"] = tri(*f["dynamicRenderingLocalRead"])
    elif "dynamicRenderingLocalRead" in tf: r["dynamicRenderingLocalRead"] = "%d/?" % tf["dynamicRenderingLocalRead"]
    elif "local_read_enabled" in lag: r["dynamicRenderingLocalRead"] = "?/%d" % lag["local_read_enabled"]
    if "rasterizationOrderColorAttachmentAccess" in f: r["rasterOrderColorAttachmentAccess"] = tri(*f["rasterizationOrderColorAttachmentAccess"])
    elif "raster_order_enabled" in lag: r["rasterOrderColorAttachmentAccess"] = "?/%d" % lag["raster_order_enabled"]
    sg = lag.get("sg")
    if sg: r["subgroup_size"], r["subgroup_min"], r["subgroup_max"] = sg[0], "" if sg[1] is None else sg[1], "" if sg[2] is None else sg[2]
    elif "tu_sg" in cb: r["subgroup_size"] = cb["tu_sg"]
    for key, capname in (("shaderInt64", "int64"), ("shaderInt16", "int16"), ("shaderInt8", "int8"), ("shaderFloat16", "float16")):
        if key in f: r[key] = tri(*f[key])
        elif key in tf: r[key] = "%d/?" % tf[key]
        elif "caps_en" in lag:
            if capname in lag["caps_en"]: r[key] = "?/1"
            elif capname in lag["caps_mi"]: r[key] = "?/0"
    r["device_extension_count"] = lag.get("ext_n") or cb.get("tu_ext_n", "")
    for k, src in (("class", "class"), ("run_verdict", "v_run_verdict"), ("exec_completion_pct", "v_exec_completion_pct"), ("ux_class", "ux_class")):
        r[k] = run.get(src, "")
    notes = []
    if not lag: notes.append("no lagfx log (no g7-vkdev line): device id / most features n/a")
    if r["android_attribution"] == "NOT_RECORDED": notes.append("no export-info device line for this run: physical tablet NOT recorded")
    r["identity_note"] = "; ".join(notes)
    return r


def load_census(path):
    with open(path, newline="") as f: return list(csv.DictReader(f, delimiter="\t"))


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--census-tsv", required=True); ap.add_argument("--out-tsv", required=True); ap.add_argument("--md", action="store_true")
    ap.add_argument("dirs", nargs="+")
    a = ap.parse_args(argv)
    files, infos = find_logs(a.dirs)
    rows = [build_row(run, None, files, infos) for run in load_census(a.census_tsv)]
    rows.sort(key=lambda r: int(r["run_id"]))
    with open(a.out_tsv, "w", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n"); w.writerow(COLS)
        for r in rows: w.writerow([str(r[c]).replace("\t", " ").replace("\n", " ") for c in COLS])
    if a.md:
        print("| run | gpu | driver | device id | android | class |\n|---|---|---|---|---|---|")
        for r in rows:
            print("| %s | %s | %s | %s | %s | %s |" % (r["run_id"], r["vk_device_name"], r["driver_choice"], r["vk_device_id"] or "n/a", r["android_device_line"] or "NOT_RECORDED", r["class"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
