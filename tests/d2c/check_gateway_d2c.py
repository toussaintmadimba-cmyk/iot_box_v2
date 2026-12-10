"""Vecteur croise : trames D2C produites par le C++ firmware, donnees au vrai parseur passerelle.

Aucune ecriture cote passerelle : pas de bytecode, pas de SQLite, pas de MQTT.
Usage : python check_gateway_d2c.py --gateway-root ../../../DJUA_SMS
"""
import argparse
import json
from pathlib import Path
import random
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_tests import D2CFirmwareTests  # noqa: E402

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--gateway-root", type=Path, required=True)
parser.add_argument("--random", type=int, default=200, help="nombre de trames aleatoires valides")
args = parser.parse_args()
sys.path.insert(0, str(args.gateway_root / "src"))
from djua_sms_gateway.protocol.d2 import D2AuthStatus  # noqa: E402
from djua_sms_gateway.protocol.d2c import (  # noqa: E402
    normalize_d2c_to_backend,
    parse_d2c,
    verify_d2c_security,
)

KEY = bytes(range(32))


def random_frame(rng):
    boot = rng.random() < 0.2
    state = rng.randrange(128)
    faults = 0
    for slot in range(5):
        if state & (1 << slot):
            continue
        fault = rng.choice((0, 1, 9)) if slot == 4 else rng.randrange(13)
        faults |= fault << (4 * slot)
    rtc_valid = rng.random() < 0.8
    return {
        "device": rng.choice(("DJUA-KIN-000001", "A", "Z" * 32, "KIT-42")),
        "sequence": rng.randrange(1, 2 ** 32),
        "rtc": rng.randrange(946684800, 4102444800) if rtc_valid else None,
        "uptime": rng.randrange(2 ** 32),
        "changed": 0 if boot else rng.randrange(1, 128),
        "state": state,
        "faults": faults,
        "csq": rng.choice(list(range(32)) + [99]),
        "flags": (1 if rtc_valid else 0) | (2 if boot else 0),
    }


D2CFirmwareTests.setUpClass()
try:
    test = D2CFirmwareTests("test_cpp_scenarios")
    document = json.loads((args.gateway_root / "tests/vectors/d2c_conformance.json").read_text(encoding="utf-8"))
    local = json.loads((Path(__file__).parent / "d2c_conformance.json").read_text(encoding="utf-8"))
    assert document == local, "Les vecteurs firmware et passerelle different"
    rng = random.Random(20261209)
    frames = [v["frame"] for v in document["valid"] if v["signed"]]
    frames += [random_frame(rng) for _ in range(args.random)]
    for frame in frames:
        rtc = "-" if frame["rtc"] is None else frame["rtc"]
        output = test.run_cpp("encode", frame["device"], frame["sequence"], rtc, frame["uptime"],
            frame["changed"], frame["state"], frame["faults"], frame["csq"], frame["flags"], "signed").split()
        assert output[0] == "OK", (frame, output)
        wire = output[1]
        message = parse_d2c(wire)
        assert verify_d2c_security(message, mode="development", key=KEY) is D2AuthStatus.VERIFIED, wire
        assert (message.device_id, message.sequence, message.rtc_epoch_s, message.uptime_ms, message.changed,
                message.state, message.faults, message.csq, message.flags) == (
            frame["device"], frame["sequence"], frame["rtc"], frame["uptime"], frame["changed"],
            frame["state"], frame["faults"], frame["csq"], frame["flags"]), wire
        normalize_d2c_to_backend(message, gateway_received_at="x", auth_status=D2AuthStatus.VERIFIED)
    example = document["valid"][1]["wire"]
    print(f"PASS vecteur croise : {len(frames)} trames C++ acceptees telles quelles par la passerelle (HMAC verifie)")
    print("Exemple :", example)
    print(json.dumps(normalize_d2c_to_backend(parse_d2c(example), gateway_received_at="2025-12-09T12:00:07+00:00",
        auth_status=D2AuthStatus.VERIFIED), indent=2, ensure_ascii=False, sort_keys=True))
finally:
    D2CFirmwareTests.tearDownClass()
