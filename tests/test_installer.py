"""Exercise the actual shell scripts in an isolated fake Toon tree, without root."""
import pathlib
import os
import re
import shutil
import subprocess
import tempfile
import time

root = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    t = pathlib.Path(tmp)
    base = t / "mnt/data/tsc/toon-ecoflow"
    apps = t / "qmf/qml/apps"
    init = t / "etc/init.d/toon-ecoflow"
    rc = t / "etc/rc5.d/S95toon-ecoflow"
    pkg = t / "package"
    fakebin = t / "bin"
    for d in (base.parent, apps, init.parent, rc.parent, pkg, fakebin, t / "tmp"):
        d.mkdir(parents=True, exist_ok=True)
    for name, script in {
        "id": "#!/bin/sh\necho 0\n",
        "uname": "#!/bin/sh\necho armv5tejl\n",
        "update-rc.d": f'#!/bin/sh\nln -sf ../init.d/toon-ecoflow "{rc}"\n',
    }.items():
        p = fakebin / name
        p.write_text(script)
        p.chmod(0o755)
    for name in ("install.sh", "toon-ecoflow.init"):
        s = (root / "packaging" / name).read_text()
        # Redirect only known absolute destination paths; actual /proc is used.
        s = re.sub(r"/mnt/data/tsc|/qmf/qml/apps|/etc/init.d|/etc/rc5.d|/tmp/", lambda m: str(t) + m.group(), s)
        s = s.replace("PATH=/sbin:/bin:/usr/sbin:/usr/bin", f"PATH={fakebin}:/sbin:/bin:/usr/sbin:/usr/bin")
        (pkg / name).write_text(s)
    # Native fake worker: behaves like a long-running process and retains
    # a real /proc/PID/exe, so the PID verification/stop path is exercised.
    worker = t / "worker.c"
    version = (root / "app/ecoFlow/version.txt").read_text().strip()
    worker.write_text("#include <unistd.h>\n#include <stdio.h>\n#include <string.h>\n"
                      'int main(int argc,char **argv){if(argc==2&&!strcmp(argv[1],"--version"))'
                      '{puts("toon-ecoflow ' + version + '");return 0;}for(;;)sleep(1);return 0;}\n')
    subprocess.run(["cc", str(worker), "-o", str(pkg / "toon-ecoflow")], check=True)
    shutil.copytree(root / "app/ecoFlow", pkg / "ecoFlow")
    shutil.copyfile(root / "LICENSE", pkg / "LICENSE")
    # Emulate already installed QML symlink and matching source files.
    target = apps / ("ecoFlow-" + (pkg / "ecoFlow/version.txt").read_text().strip())
    shutil.copytree(pkg / "ecoFlow", target)
    (apps / "ecoFlow").symlink_to(target)
    files = ["toon-ecoflow", "install.sh", "toon-ecoflow.init", "LICENSE"] + [
        str(p.relative_to(pkg)) for p in sorted((pkg / "ecoFlow").iterdir())]
    with (pkg / "SHA256SUMS").open("w") as f:
        subprocess.run(["sha256sum", *files], cwd=pkg, stdout=f, check=True)
    state = t / "old.state"
    checkpoint = "STREAM1 1439240194 5 4052 13 1798644353 0\n"
    state.write_text(checkpoint)
    env = dict(os.environ, PATH=f"{fakebin}:" + os.environ["PATH"])
    def run(*args, expected=0):
        p = subprocess.run(args, env=env, text=True, capture_output=True, timeout=30)
        assert p.returncode == expected, (args, p.returncode, p.stdout, p.stderr)
    nohost = ("sh", str(pkg / "install.sh"))
    args = (*nohost, "--host", "192.168.1.128")
    # Test checksum failure before any persistent install files.
    original = (pkg / "LICENSE").read_bytes()
    (pkg / "LICENSE").write_text("bad")
    run(*args, "--state-from", str(state), expected=1)
    assert not base.exists()
    (pkg / "LICENSE").write_bytes(original)
    # Internally valid checksums with an incompatible executable must fail.
    binary = pkg / "toon-ecoflow"
    good_binary = binary.read_bytes()
    binary.write_text("#!/bin/sh\nexit 2\n")
    with (pkg / "SHA256SUMS").open("w") as f:
        subprocess.run(["sha256sum", *files], cwd=pkg, stdout=f, check=True)
    run(*args, expected=1)
    assert not base.exists()
    binary.write_bytes(good_binary)
    with (pkg / "SHA256SUMS").open("w") as f:
        subprocess.run(["sha256sum", *files], cwd=pkg, stdout=f, check=True)
    try:
        # First installation without an IP or network access.
        run(*nohost)
        assert (base / "host").read_text() == "UNCONFIGURED\n"
        assert not (base / "counter.state").exists()
        run(str(init), "status")
        run(str(init), "stop")
        run(*nohost)  # reinstall while still unconfigured
        assert not (base / "counter.state").exists()
        run(str(init), "stop")
        # Reset only the isolated test tree to exercise import on fresh setup.
        (base / "host").unlink()
        run(*nohost, "--state-from", str(state))
        assert (base / "host").read_text() == "UNCONFIGURED\n"
        assert (base / "counter.state").read_text() == checkpoint
        run(str(init), "stop")
        # Simulate the verified address saved by the native driver.
        (base / "host").write_text("192.168.1.128\n")
        run(*nohost)
        assert (base / "counter.state").read_text() == checkpoint
        assert rc.is_symlink()
        run(str(init), "status")
        run(str(init), "start")  # idempotent
        run(*args, expected=1)  # running process blocks replacement
        run(str(init), "stop")
        run(str(init), "status", expected=3)
        run(*args, "--state-from", str(state), expected=1)  # no overwrite
        (base / "toon-ecoflow").write_text("#!/bin/sh\nexit 2\n")
        run(*nohost, "--upgrade")  # repair an incompatible binary at the same UI version
        assert (base / "toon-ecoflow").read_bytes() == good_binary
        assert (base / "counter.state").read_text() == checkpoint
        run(str(init), "stop")
        # Exercise the shipped 0.2.3 init-script hash migration path.
        old = init.read_bytes() + b"\n# simulated prior shipped version\n"
        import hashlib
        prior_hash = hashlib.sha256(old).hexdigest()
        installer = pkg / "install.sh"
        installer.write_text(installer.read_text().replace(
            "98ff6c908c20f2b51ec52791ddcf4dadc15423e13e993a9a3895775617b8cc20", prior_hash))
        with (pkg / "SHA256SUMS").open("w") as f:
            subprocess.run(["sha256sum", *files], cwd=pkg, stdout=f, check=True)
        # All previous versions can upgrade directly, with state preserved.
        daily = base / "counter.state.daily"
        daily.write_text("test daily checkpoint\n")
        for version in ("0.1.0", "0.2.0", "0.2.1", "0.2.2", "0.2.3", "0.2.4", "0.2.5"):
            previous = apps / ("ecoFlow-" + version)
            shutil.copytree(target, previous)
            (previous / "version.txt").write_text(version + "\n")
            (apps / "ecoFlow").unlink()
            (apps / "ecoFlow").symlink_to(previous)
            run(*args, expected=1)
            if version == "0.2.3": init.write_bytes(old)
            run(*nohost, "--upgrade")
            assert (base / "host").read_text() == "192.168.1.128\n"
            assert (apps / "ecoFlow").resolve() == target
            assert previous.is_dir()
            assert (base / ("backup-" + version) / "counter.state").read_text() == checkpoint
            assert (base / ("backup-" + version) / "toon-ecoflow.init").exists()
            assert (base / "counter.state").read_text() == checkpoint
            assert daily.read_text() == "test daily checkpoint\n"
            assert (base / ("backup-" + version) / "counter.state.daily").read_bytes() == daily.read_bytes()
            run(str(init), "stop")
        run(*nohost, "--host", "192.168.1.129", expected=1)
        (base / "counter.state").unlink()
        run(str(init), "start", expected=1)  # no silent reset
        run(*nohost, expected=1)
    finally:
        if init.exists():
            subprocess.run([str(init), "stop"], env=env, timeout=30, check=False)
print("Installer, migration, conflict, boot-link and service lifecycle tests passed")
