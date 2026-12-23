"""Rehearse the Windows file upgrade in a disposable, unregistered Inno installation.

Uses the staged files. Never run a release installer against the developer's
installation. Registry, shortcuts, previous installations and the default app
directory are deliberately outside this test. Run on a clean VM for those.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid
import zipfile

REPO = Path(__file__).resolve().parents[2]
ISS = REPO / "native/app/windows/rudra.iss"
ISCC = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs/Inno Setup 6/ISCC.exe"


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def digest(stream):
    result = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        result.update(block)
    return result.hexdigest()


def sha(path):
    with path.open("rb") as stream:
        return digest(stream)


def inventory(folder):
    return {p.relative_to(folder).as_posix(): sha(p) for p in folder.rglob("*") if p.is_file()}


def verify_archive(folder):
    expected = inventory(folder)
    for part in ("RUDRA.exe", "rudra-native.exe", "ffmpeg/ffmpeg.exe", "ffmpeg/ffprobe.exe",
                 "ffmpeg/LICENSE.txt", "ffmpeg/SOURCE.txt", "ofx/RUDRA.ofx.bundle/Contents/Win64/RUDRA.ofx"):
        require(part in expected, f"missing {part}")
    for suffix in (".zip", "-setup.exe"):
        file = folder.with_name(folder.name + suffix)
        record = Path(str(file) + ".sha256").read_text(encoding="ascii").split()
        require(record == [sha(file), file.name], f"bad checksum for {file}")
    actual = {}
    with zipfile.ZipFile(str(folder) + ".zip") as z:
        for entry in z.infolist():
            if entry.is_dir():
                continue
            parent, _, name = entry.filename.replace("\\", "/").partition("/")
            require(parent == folder.name and name not in actual, f"unexpected ZIP entry {entry}")
            with z.open(entry) as stream:
                actual[name] = digest(stream)
    require(expected == actual, "ZIP and staging differ")
    print(f"Verified ZIP and setup hashes and {len(expected)} ZIP members", flush=True)
    return expected


def rehearse(previous, current, viewer=None):
    expected = verify_archive(current)
    before = inventory(previous)
    job = uuid.uuid4().hex
    root = REPO / "reports/rc1_app_audit" / ("install-" + job)
    root.mkdir(parents=True)
    dest = root / "app"
    print(root, flush=True)
    # Use exactly the install file and obsolete-model rules. Keep the preview
    # installer independent of the product identity and any OS integration.
    recipe = ISS.read_text(encoding="utf-8-sig")
    files = recipe[recipe.index("[InstallDelete]"):recipe.index("#ifndef ModelFreeEvaluation\n[Registry]")]
    for line in files.splitlines():
        if line.startswith("Type:"):
            require('Name: "{app}\\models\\' in line, line)
    test = root / "files.iss"
    test.write_text(f"""[Setup]
AppId=RUDRA-Rehearsal-{job}
AppName=RUDRA Rehearsal
AppVersion={{#AppVersion}}
DefaultDirName={dest}
UsePreviousAppDir=no
DisableDirPage=yes
PrivilegesRequired=lowest
ArchitecturesInstallIn64BitMode=x64compatible
CreateUninstallRegKey=no
CloseApplications=no
RestartApplications=no
OutputDir={root}
OutputBaseFilename={{#AppVersion}}
Compression=zip/1
{files}
""", encoding="utf-8-sig")
    env = dict(os.environ, TEMP=str(root), TMP=str(root), PATH=os.pathsep.join(
        [os.environ["SystemRoot"] + r"\System32", os.environ["SystemRoot"]]))
    for key in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM"):
        env.pop(key, None)

    def run(cmd):
        subprocess.run(cmd, check=True, cwd=root, env=env, timeout=420)

    def build(folder, name):
        run([ISCC, "/Q", "/DAppVersion=" + name, "/DSourceDir=" + str(folder), test])
        return root / (name + ".exe")

    old = build(previous, previous.name.split("-")[1])
    new = build(current, current.name.split("-")[1])
    sentinel = dest / "user.rudra"
    opts = ["/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"]
    stages = []

    def install(exe, stage, wanted):
        require(dest.resolve() == dest and dest.parent == root, "unsafe rehearsal directory")
        run([exe, *opts, "/LOG=" + str(root / (stage + ".log"))])
        for name, expected_sha in wanted.items():
            require(sha(dest / name) == expected_sha, f"{stage} failed for {name}")
        theme = root / (stage + ".json")
        run([dest / "RUDRA.exe", "--theme-check", theme])
        require(json.loads(theme.read_bytes()), "missing theme report")
        if exe == new:
            version = subprocess.check_output([dest / "rudra-native.exe", "version"], cwd=root, env=env, timeout=30)
            require(version.decode().startswith("rudra-native " + new.stem + " "), "wrong version")
        print(stage, "OK", flush=True)
        stages.append(stage)

    def uninstall(stage):
        require(dest.resolve() == dest and dest.parent == root, "unsafe uninstall path")
        tools = list(dest.glob("unins[0-9][0-9][0-9].exe"))
        require(len(tools) == 1, f"Expected one rehearsal uninstaller, got {tools}")
        run([tools[0], *opts, "/LOG=" + str(root / (stage + ".log"))])
        # Inno can finish deleting its own executable after the parent exits.
        # Reinstalling too early can cause the next copy to be numbered 001.
        deadline = time.monotonic() + 30
        while tools[0].exists() and time.monotonic() < deadline:
            time.sleep(.1)
        require(not tools[0].exists(), f"Uninstaller still present after {stage}")
        require(not (dest / "RUDRA.exe").exists() and not (dest / "rudra-native.exe").exists(), stage)
        require(sentinel.read_bytes() == b"preserve", "user file changed")
        stages.append(stage)

    install(new, "clean", expected)
    sentinel.write_bytes(b"preserve")
    uninstall("remove-clean")
    install(old, "previous", before)
    legacy = dest / "models/sdr2hdr_retired"
    legacy.mkdir(parents=True)
    (legacy / "marker").write_bytes(b"test")
    install(new, "upgrade", expected)
    require(not legacy.exists() and sentinel.read_bytes() == b"preserve", "upgrade cleanup")
    if viewer:
        tests, plate = viewer
        subprocess.run([sys.executable, Path(__file__).with_name("windows_viewer.py"),
                        dest / "RUDRA.exe", tests.resolve(), plate.resolve(), root / "viewer"],
                       check=True, timeout=300)
        stages.append("viewer")
    uninstall("remove-upgrade")
    install(old, "rollback", before)
    uninstall("remove-rollback")
    summary = dict(previous=old.stem, current=new.stem, stages=stages, files=len(expected),
                   app=expected["RUDRA.exe"], cli=expected["rudra-native.exe"])
    (root / "result.json").write_text(json.dumps(summary, indent=2))
    print(summary)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("previous", type=Path)
    parser.add_argument("current", type=Path)
    parser.add_argument("--viewer", type=Path, nargs=2, metavar=("TESTS", "PLATE"))
    args = parser.parse_args()
    rehearse(args.previous.resolve(), args.current.resolve(), args.viewer)
