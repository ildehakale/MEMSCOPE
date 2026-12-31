"""Runs memscope against real programs."""
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

tool, bin_dir, root = sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
suffix = ".exe" if os.name == "nt" else ""
failed = []


def memscope(*args, stdin=None, cwd=None):
    done = subprocess.run([tool, *map(str, args)], input=stdin, capture_output=True, text=True,
                          encoding="utf-8", timeout=90, cwd=cwd, env={**os.environ, "MEMSCOPE_LANG": "en"})
    return done.returncode, done.stdout, done.stderr


def expect(name, condition, detail=""):
    print("ok   " if condition else "FAIL ", name)
    if not condition:
        failed.append(name)
        print(detail)


def example(name):
    return bin_dir / f"example_{name}{suffix}"


code, out, err = memscope("run", "--json", "-", "--", example("leaky"))
data = json.loads(out)
expect("leak is found", code == 3 and data["leak"] == "confirmed", out + err)
origins = {o["location"].replace("\\", "/").split("/")[-1]: o
           for p in data["processes"] for o in p["origins"] if o["lost_bytes"]}
if sys.platform == "linux":
    expect("exactly 11 blocks lost", data["lost_blocks"] == 11, out)
    expect("line number is right", origins.get("leaky.cpp:22", {}).get("lost_bytes") == 20480, str(origins))

code, out, err = memscope("run", "--json", "-", "--", example("clean"))
expect("clean program passes", code == 0 and json.loads(out)["leak"] == "none", out + err)
if sys.platform == "linux":
    expect("peak of a short process is realistic", json.loads(out)["peak_rss_bytes"] > 1 << 20, out)

code, out, err = memscope("run", "--headless", "--limit", "3MB", "--kill-on-limit", "--", example("service"), "stable", "30")
expect("limit violation is caught", code == 2, out + err)

def growth_of_service():
    """A running service: the agent is loaded by hand."""
    with tempfile.TemporaryDirectory() as reports:
        service = subprocess.Popen([example("service"), "leak", "30"], env={
            **os.environ, "LD_PRELOAD": str(bin_dir / "libmemscope_agent.so"), "MEMSCOPE_REPORT_DIR": reports})
        time.sleep(2)
        result = memscope("growth", reports, "--duration", "3")
        service.kill()
        service.wait()
        return result


# These take time; run them together.
linux = sys.platform == "linux"
with ThreadPoolExecutor() as pool:
    growth = pool.submit(growth_of_service) if linux else None
    trend = {mode: pool.submit(memscope, "run", "--no-agent", "--headless", "--duration", "8", "--",
                               example("service"), mode, "30") for mode in ("leak", "stable")}
code, out, err = trend["leak"].result()
expect("leak suspected from the trend", code == 3, out + err)
code, out, err = trend["stable"].result()
expect("noisy but stable service passes", code == 0, out + err)

if linux:
    code, out, err = growth.result()
    expect("growth names the leaking code", code == 0 and "service.cpp" in out, out + err)

service = subprocess.Popen([example("service"), "stable", "30"])
code, out, err = memscope("attach", "--pid", service.pid, "--headless", "--duration", "1")
expect("attaches without touching the service", code == 0 and service.poll() is None, out + err)
service.kill()
service.wait()

code, out, err = memscope("run", "--", "missing-program-xyz")
expect("missing program is an error", code == 1, out + err)

code, out, err = memscope("run", "--json", "-", "--", example("clean").name, cwd=bin_dir)
expect("program in the current folder runs without ./", code == 0, out + err)

code, out, err = memscope("scan", root / "examples", "--json", "-")
rules = {(f["file"], f["rule"]) for f in json.loads(out)["findings"]}
expect("static analysis catches the example", code == 3 and ("leaky.cpp", "local-leak") in rules, out + err)

code, out, err = memscope("scan", "-", stdin="void f(){ int* p = new int; }")
expect("code block from stdin", code == 3, out + err)

# --- baseline, exports, config ---
work = pathlib.Path(tempfile.mkdtemp())
memscope("run", "--json", work / "leaky.json", "--", example("leaky"))
memscope("run", "--json", work / "clean.json", "--", example("clean"))
code, out, err = memscope("run", "--headless", "--baseline", work / "leaky.json", "--", example("leaky"))
expect("known leaks pass with a baseline", code == 0 and "Not worse" in out, out + err)
code, out, err = memscope("run", "--headless", "--baseline", work / "clean.json", "--", example("leaky"))
expect("new leaks fail against the baseline", code == 5 and "+ new" in out, out + err)
(work / "broken.json").write_text("{")
code, out, err = memscope("run", "--baseline", work / "broken.json", "--", example("clean"))
expect("broken baseline is an error", code == 1 and "invalid JSON" in err, out + err)
code, out, err = memscope("run", "--headless", "--baseline", work / "clean.json", "--lang", "tr", "--", example("clean"))
expect("messages in Turkish", code == 0 and "Karar" in out, out + err)

code, out, err = memscope("run", "--headless", "--details", "--html", work / "r.html", "--folded", work / "r.txt",
                          "--metric", "lost", "--", example("leaky"))
page = (work / "r.html").read_text(encoding="utf-8")
folded = (work / "r.txt").read_text(encoding="utf-8")
expect("html report is complete", page.endswith("</html>\n") and "@@" not in page, page[-200:])
expect("folded stacks", folded and all(re.fullmatch(r".+ \d+", line) for line in folded.splitlines()), folded)
expect("details list hot spots", "Most allocations" in out, out + err)

project = work / "project"
project.mkdir()
(project / "a.cpp").write_text("""#include <cstdio>
void one() { int* p = new int; }
void two() {
    // memscope-ignore: local-leak
    int* p = new int;
}
void three() { FILE* f = fopen("x", "r"); fgetc(f); }
""")
code, out, err = memscope("scan", project, "--json", work / "scan.json", "--sarif", work / "scan.sarif")
found = json.loads((work / "scan.json").read_text(encoding="utf-8"))
expect("comment suppresses one finding", found["suppressed"] == 1 and code == 3 and
       sorted(f["rule"] for f in found["findings"]) == ["local-leak", "resource-leak"], str(found["findings"]))
sarif = json.loads((work / "scan.sarif").read_text(encoding="utf-8"))
places = [r["locations"][0]["physicalLocation"]["artifactLocation"]["uri"] for r in sarif["runs"][0]["results"]]
expect("sarif paths are relative", sarif["version"] == "2.1.0" and places == ["a.cpp", "a.cpp"], str(places))
(project / "a.cpp").write_text("\n\n" + (project / "a.cpp").read_text())
code, out, err = memscope("scan", project, "--baseline", work / "scan.json")
expect("moved lines are not new findings", code == 0, out + err)
(project / "a.cpp").write_text((project / "a.cpp").read_text() + "void four() { int* q = new int; }\n")
code, out, err = memscope("scan", project, "--baseline", work / "scan.json")
expect("a new finding fails", code == 5 and "'q'" in out, out + err)
(project / ".memscope").write_text("# settings\ndisable = local-leak, resource-leak\n")
expect("config file is used", memscope("scan", project)[0] == 0)
expect("config file can be skipped", memscope("scan", project, "--no-config")[0] == 3)
(project / ".memscope").write_text("json = /tmp/evil\n")
expect("config cannot name output files", memscope("scan", project)[0] == 1)

if linux:
    code, out, err = memscope("run", "--json", "-", "--guard", "--", example("heap_errors"))
    data = json.loads(out)
    kinds = sorted(e["kind"] for p in data["processes"] for e in p["errors"])
    expect("heap errors are found", code == 6 and kinds == ["double-free", "mismatch", "mismatch", "overflow"], out + err)

    code, out, err = memscope("run", "--json", "-", "--", example("heavy"))
    exact = json.loads(out)["processes"][0]
    code, out, err = memscope("run", "--json", "-", "--sample", "64KB", "--", example("heavy"))
    sampled = json.loads(out)["processes"][0]
    ratio = sampled["allocations"] / exact["allocations"]
    expect("sampling is unbiased", 0.85 < ratio < 1.15 and sampled["sample_interval_bytes"] == 65536, str(ratio))

# --- every message has a translation ---
source = "".join(p.read_text(encoding="utf-8") for p in sorted((root / "src").rglob("*.?pp")) if "messages" not in p.name)
catalog = set(re.findall(r'^\s+\{"((?:[^"\\]|\\.)*)",', (root / "src/core/messages_tr.cpp").read_text(encoding="utf-8"), re.M))
used = {text for call in re.findall(r'(?<![\w.])(?:t|label|list)\((?:[^"()]*\?\s*)?("(?:[^"\\]|\\.)*"(?:\s*:\s*"(?:[^"\\]|\\.)*")?)', source)
        for text in re.findall(r'"((?:[^"\\]|\\.)*)"', call)}
expect("no message lacks a translation", used and used <= catalog, str(used - catalog))

shutil.rmtree(work)
sys.exit(1 if failed else 0)
