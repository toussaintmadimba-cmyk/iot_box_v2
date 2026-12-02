"""Compile le parseur GSM et la decision RTC sans Arduino (MSVC/Windows)."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/sms"))
from run_tests import compiler_environment

environment = compiler_environment()
compiler = shutil.which("cl.exe", path=environment.get("PATH"))
if not compiler:
    raise RuntimeError("VsDevCmd n'a pas fourni de compilateur C++ utilisable.")

sources = [
    ROOT / "tests/rtc_sync/rtc_sync_test.cpp",
    ROOT / "iot_box/src/communication/gsm.cpp",
    ROOT / "iot_box/src/communication/d2_codec.cpp",
    ROOT / "iot_box/src/communication/d2t2_codec.cpp",
    ROOT / "iot_box/src/sensors/rtc_sync_logic.cpp",
]
with tempfile.TemporaryDirectory(prefix="iot-rtc-sync-host-") as directory:
    binary = Path(directory) / "rtc_sync_test.exe"
    command = [compiler, "/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/utf-8",
               "/D_CRT_SECURE_NO_WARNINGS", *map(str, sources), f"/Fe:{binary}"]
    result = subprocess.run(command, cwd=directory, env=environment,
                            capture_output=True, text=True, errors="replace")
    print(result.stdout, end="")
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    subprocess.run([str(binary)], check=True)
