import argparse
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / ".cache"
CORE = ROOT / "third_party/metamod-source/core"
NAME = "signonfix_mm_i486.so"


def find_zig(path):
    path = path or shutil.which("zig")
    if not path:
        package = importlib.util.find_spec("ziglang")
        if package and package.submodule_search_locations:
            path = Path(next(iter(package.submodule_search_locations))) / (
                "zig.exe" if os.name == "nt" else "zig")
    if not path or not Path(path).is_file():
        raise SystemExit("Install requirements-dev.txt or supply --zig PATH.")
    version = subprocess.check_output([path, "version"], text=True).strip()
    if version != "0.15.2":
        raise SystemExit(f"Expected Zig 0.15.2, got {version}")
    return Path(path).resolve()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--zig", default=os.environ.get("ZIG"))
    zig = find_zig(parser.parse_args().zig)
    CACHE.mkdir(exist_ok=True)
    subprocess.run([
        zig, "c++", "-target", "x86-linux-gnu.2.17", "-std=c++17", "-O2", "-shared", "-s", "-fPIC",
        "-fvisibility=hidden", "-fno-exceptions", "-fno-rtti", "-nostdlib++", "-fno-strict-aliasing",
        "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-DMETA_NO_HL2SDK",
        "-isystem", CORE, "-isystem", CORE / "sourcehook",
        "-Wl,--no-undefined", "-Wl,-z,relro,-z,now", "-Wl,--version-script=src/signonfix.exports",
        "src/signonfix.cpp", "-ldl", "-o", CACHE / NAME,
    ], cwd=ROOT, check=True)

    library = ROOT / "dist/addons/signonfix/bin" / NAME
    vdf = ROOT / "dist/addons/metamod/signonfix.vdf"
    for target, source in ((library, CACHE / NAME), (vdf, ROOT / "addons/metamod/signonfix.vdf")):
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        print(target)


if __name__ == "__main__":
    main()
