"""Check packaging rejects a stale executable even with valid checksums."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile
import tarfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    t = Path(tmp)
    for name in ("app", "scripts", "packaging"):
        shutil.copytree(root / name, t / name)
    for name in ("LICENSE", "toon-ecoflow.c"):
        shutil.copyfile(root / name, t / name)
    out = t / "dist/toon1"
    out.mkdir(parents=True)
    binary = out / "toon-ecoflow"
    shutil.copyfile(root / "toon-ecoflow", binary)
    binary.chmod(0o755)
    stamp = out / "source.sha256"
    stamp.write_text(hashlib.sha256((t / "toon-ecoflow.c").read_bytes()).hexdigest() + "\n")
    def manifest():
        (out / "SHA256SUMS").write_text("".join(
            hashlib.sha256((out / name).read_bytes()).hexdigest() + "  " + name + "\n"
            for name in ("toon-ecoflow", "source.sha256")))
    def package(expected):
        p = subprocess.run(["sh", str(t / "scripts/package-toon1.sh")], capture_output=True, text=True)
        assert p.returncode == expected, (p.stdout, p.stderr)
        assert (out / "toon-ecoflow-toon1.tar.gz").exists() == (expected == 0)
    version = (t / "app/ecoFlow/version.txt").read_text().strip()
    assert subprocess.check_output([str(binary), "--version"], text=True).strip() == "toon-ecoflow " + version
    manifest()
    package(0)
    with tarfile.open(out / "toon-ecoflow-toon1.tar.gz", "r:gz") as archive:
        prefix = "toon-ecoflow-toon1/"
        manifest_text = archive.extractfile(prefix + "SHA256SUMS").read().decode()
        for name in ("EcoFlowPicker.qml", "picker-battery.png", "picker-power.png",
                     "picker-solar.png", "picker-today.png", "picker-energy.png"):
            rel = "ecoFlow/" + name
            assert archive.extractfile(prefix + rel).read() == (t / rel.replace("ecoFlow/", "app/ecoFlow/")).read_bytes()
            assert "  " + rel + "\n" in manifest_text
    good = binary.read_bytes()
    binary.write_text("#!/bin/sh\nexit 2\n")
    manifest()  # valid checksums, wrong driver
    package(1)
    binary.write_bytes(good)
    manifest()
    package(0)
    with (t / "toon-ecoflow.c").open("a") as f:
        f.write("\n/* changed source */\n")
    package(1)
print("Package version and source provenance tests passed")
