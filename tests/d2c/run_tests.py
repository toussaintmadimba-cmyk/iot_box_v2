"""Tests host D2C (MSVC) : scenarios C++ et vecteurs de conformite partages."""
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
# Meme nom de fichier que tests/sms/run_tests.py : chargement sous un nom distinct.
_spec = importlib.util.spec_from_file_location("sms_run_tests", HERE.parent / "sms" / "run_tests.py")
_sms = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_sms)
compiler_environment = _sms.compiler_environment

SOURCES = [HERE / "d2c_host.cpp"] + [ROOT / "iot_box/src/communication" / name
    for name in ("d2_codec.cpp", "d2t2_codec.cpp", "d3_codec.cpp", "d2_store.cpp", "gsm.cpp")] + [
    ROOT / "iot_box/src/status/component_monitor.cpp"]


class D2CFirmwareTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="djua-d2c-host-")
        cls.binary = Path(cls.temporary.name) / "d2c_host.exe"
        environment = compiler_environment()
        compiler = shutil.which("cl.exe", path=environment.get("PATH"))
        if not compiler:
            raise RuntimeError("VsDevCmd n'a pas fourni de compilateur C++ utilisable.")
        command = [compiler, "/nologo", "/std:c++17", "/EHsc", "/W4", "/utf-8", "/D_CRT_SECURE_NO_WARNINGS",
            *map(str, SOURCES), f"/Fe:{cls.binary}"]
        result = subprocess.run(command, cwd=cls.temporary.name,
            env=environment, capture_output=True, text=True, errors="replace")
        if result.returncode:
            raise RuntimeError(result.stderr or result.stdout)
        cls.document = json.loads((HERE / "d2c_conformance.json").read_text(encoding="utf-8"))

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def run_cpp(self, *args):
        result = subprocess.run([str(self.binary), *map(str, args)],
            capture_output=True, text=True, encoding="utf-8", errors="replace")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_cpp_scenarios(self):
        print(self.run_cpp(), end="")

    def test_valid_vectors_encode_and_decode_exactly(self):
        for vector in self.document["valid"]:
            with self.subTest(vector["name"]):
                f = vector["frame"]
                mode = "signed" if vector["signed"] else "unsigned"
                rtc = "-" if f["rtc"] is None else f["rtc"]
                encoded = self.run_cpp("encode", f["device"], f["sequence"], rtc, f["uptime"], f["changed"],
                    f["state"], f["faults"], f["csq"], f["flags"], mode).strip()
                self.assertEqual(encoded, "OK " + vector["wire"])
                decoded = self.run_cpp("decode", vector["wire"], mode).split()
                self.assertEqual(decoded, ["OK", f["device"], str(f["sequence"]), str(f["rtc"] or 0),
                    str(f["uptime"]), str(f["changed"]), str(f["state"]), str(f["faults"]),
                    str(f["csq"]), str(f["flags"])])

    def test_invalid_vectors_fail_for_declared_reason(self):
        for vector in self.document["invalid"]:
            with self.subTest(vector["name"]):
                self.assertEqual(self.run_cpp("decode", vector["wire"], "signed").strip(),
                    "ERR " + vector["firmware_error"])

    def test_production_requires_hmac(self):
        unsigned = next(v for v in self.document["valid"] if not v["signed"])
        self.assertEqual(self.run_cpp("decode", unsigned["wire"], "signed").strip(), "ERR AUTH_REQUIRED")


if __name__ == "__main__":
    unittest.main(verbosity=1)
