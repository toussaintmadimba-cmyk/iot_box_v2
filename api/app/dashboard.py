"""Persistent MQTT data and the frontend's per-installation dashboard view."""

import json
import math
import sqlite3
from contextlib import closing
from datetime import datetime, timedelta, timezone
from pathlib import Path
from typing import Any

COMPONENTS = ("solar", "battery", "inverter", "ac", "gps", "gsm", "dc_loads", "rtc")


def as_object(value: Any) -> dict[str, Any]:
    return value if isinstance(value, dict) else {}


def number(value: Any) -> float | None:
    if type(value) not in (int, float):
        return None
    try:
        return float(value) if math.isfinite(value) else None
    except OverflowError:
        return None


def instant(value: Any) -> datetime | None:
    if isinstance(value, str):
        try:
            parsed = datetime.fromisoformat(value)
            if parsed.utcoffset() is not None:
                return parsed.astimezone(timezone.utc)
        except (ValueError, OverflowError):
            pass
    return None


def load_installations(path: str | None) -> dict[str, dict[str, Any]]:
    if path is None:
        return {}
    entries = json.loads(Path(path).read_text(encoding="utf-8"))
    if not isinstance(entries, dict) or any(not isinstance(v, dict) for v in entries.values()):
        raise ValueError("DJUA_INSTALLATIONS_FILE must contain an object keyed by kit ID")
    return entries


def within_power_range(power: float | None, configured_range: Any) -> bool | None:
    limits = as_object(configured_range)
    low = number(limits.get("min"))
    high = number(limits.get("max"))
    if power is None or low is None or high is None or low > high:
        return None
    return low <= power <= high


class DashboardStore:
    def __init__(self, path: Path):
        self.path = path

    def initialize(self) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        with closing(sqlite3.connect(self.path)) as db, db:
            db.execute("PRAGMA journal_mode=WAL")
            db.executescript("""
                CREATE TABLE IF NOT EXISTS dashboard_messages (
                    kit_id TEXT NOT NULL,
                    kind TEXT NOT NULL,
                    identity TEXT NOT NULL,
                    event_time REAL NOT NULL,
                    received_time REAL NOT NULL,
                    payload_sequence INTEGER,
                    interval_seconds REAL,
                    solar_wh REAL,
                    ac_w REAL,
                    record TEXT NOT NULL,
                    PRIMARY KEY (kit_id, kind, identity)
                );
                CREATE INDEX IF NOT EXISTS dashboard_by_period
                    ON dashboard_messages(kit_id, kind, event_time);
                CREATE INDEX IF NOT EXISTS dashboard_by_sequence
                    ON dashboard_messages(kit_id, kind, payload_sequence DESC);
                CREATE INDEX IF NOT EXISTS dashboard_by_receipt
                    ON dashboard_messages(kit_id, kind, received_time DESC);
            """)

    def ingest(self, record: dict[str, Any]) -> None:
        data = record["data"]
        validity = as_object(data.get("validity"))
        measured_at = instant(data.get("timestamp")) if validity.get("rtc") is not False else None
        received_at = instant(data.get("gateway_received_at")) or instant(record["received_at"])
        event_time = (measured_at or received_at).timestamp()
        sequence = data.get("sequence")
        if type(sequence) is not int or not 1 <= sequence <= 0xFFFFFFFF:
            sequence = None
        if sequence is not None and str(data.get("protocol", "")).startswith("D2"):
            identity = f"d2:{sequence}"
        elif isinstance(data.get("message_id"), str) and data["message_id"]:
            identity = f"id:{data['message_id']}"
        else:
            # Direct MQTT reports have no gateway ID. A device timestamp, when
            # available, gives retransmissions of the same payload a stable key.
            identity = json.dumps(
                [event_time, data], sort_keys=True, separators=(",", ":")
            )
        solar = as_object(data.get("solar"))
        solar_wh = number(solar.get("energy_interval_wh"))
        if validity.get("solar_energy") is False or validity.get("solar") is False:
            solar_wh = None
        ac_w = number(as_object(data.get("ac_load")).get("active_power_w"))
        if validity.get("ac") is False:
            ac_w = None
        interval = number(data.get("interval_seconds"))
        if interval is not None and interval <= 0:
            interval = None
        with closing(sqlite3.connect(self.path)) as db, db:
            db.execute(
                """INSERT INTO dashboard_messages VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                   ON CONFLICT(kit_id, kind, identity) DO NOTHING""",
                (
                    record["device_id"], record["message_type"], identity, event_time,
                    received_at.timestamp(), sequence, interval, solar_wh, ac_w, json.dumps(record),
                ),
            )

    def devices(self) -> dict[str, dict[str, str]]:
        result: dict[str, dict[str, str]] = {}
        with closing(sqlite3.connect(self.path)) as db:
            rows = db.execute(
                """SELECT kit_id, kind, MAX(json_extract(record, '$.received_at'))
                   FROM dashboard_messages GROUP BY kit_id, kind"""
            )
            for kit_id, kind, received in rows:
                result.setdefault(kit_id, {})[kind] = received
        return result

    def read(
        self, kit_id: str, now: datetime, days: int
    ) -> tuple[dict[str, Any], sqlite3.Row]:
        with closing(sqlite3.connect(self.path)) as db:
            db.row_factory = sqlite3.Row
            db.execute("BEGIN")
            latest = {}
            for kind in ("telemetry", "component_event", "location"):
                order = "payload_sequence DESC, event_time DESC" if kind == "component_event" else "event_time DESC, payload_sequence DESC"
                row = db.execute(
                    f"""SELECT record FROM dashboard_messages WHERE kit_id = ? AND kind = ?
                         ORDER BY {order} LIMIT 1""",
                    (kit_id, kind),
                ).fetchone()
                if row:
                    latest[kind] = json.loads(row["record"])
            metrics = db.execute(
                """SELECT SUM(solar_wh) AS solar_wh, COUNT(solar_wh) AS solar_windows,
                          COUNT(*) AS telemetry_windows, AVG(ac_w) AS usual_ac_w,
                          SUM(CASE WHEN solar_wh IS NOT NULL THEN interval_seconds END)
                              AS recorded_solar_seconds,
                          (SELECT MAX(received_time) FROM dashboard_messages
                           WHERE kit_id = ? AND kind = 'telemetry') AS last_telemetry_receipt
                   FROM dashboard_messages
                   WHERE kit_id = ? AND kind = 'telemetry' AND event_time > ? AND event_time <= ?""",
                (kit_id, kit_id, (now - timedelta(days=days)).timestamp(), now.timestamp()),
            ).fetchone()
        return latest, metrics


def dashboard_view(
    store: DashboardStore, kit_id: str, installation: dict[str, Any] | None,
    now: datetime, days: int,
) -> dict[str, Any] | None:
    latest, metrics = store.read(kit_id, now, days)
    if not latest and installation is None:
        return None
    installation = installation or {}
    telemetry = latest.get("telemetry", {})
    component_event = latest.get("component_event", {})
    geofence = latest.get("location", {})
    data = as_object(telemetry.get("data"))
    d2c = as_object(component_event.get("data"))
    validity = as_object(data.get("validity"))
    solar = as_object(data.get("solar")) if validity.get("solar") is not False else {}
    battery = as_object(data.get("battery")) if validity.get("battery") is not False else {}
    ac = as_object(data.get("ac_load")) if validity.get("ac") is not False else {}
    dc = as_object(data.get("dc_load"))
    current = number(battery.get("current_a"))
    solar_power = number(solar.get("power_w"))
    ac_power = number(ac.get("active_power_w"))
    normal_ranges = as_object(installation.get("normal_power_ranges_w"))
    battery_state = None
    if current is not None:
        battery_state = "idle" if abs(current) < 0.1 else ("charging" if current > 0 else "discharging")

    reported = as_object(d2c.get("components"))
    expected = as_object(installation.get("expected_components"))
    component_at = d2c.get("timestamp") or d2c.get("gateway_received_at") or component_event.get("received_at")
    components = {}
    for name in COMPONENTS:
        entry = as_object(reported.get(name))
        present = entry.get("present")
        present = present if isinstance(present, bool) else None
        fault = entry.get("fault")
        status = "unknown"
        if fault == "DISABLED":
            status = "disabled"
        elif present is not None:
            status = "connected" if present else "disconnected"
        components[name] = {
            "expected": expected.get(name),
            "present": present,
            "status": status,
            "fault": fault,
            "fault_code": entry.get("fault_code"),
            "reported_at": component_at if entry else None,
            "source": "d2c" if entry else None,
        }
    ac_component = components["ac"]
    battery_component = components["battery"]
    if ac_component["present"] is True:
        inverter_status = "probably_running"
    elif ac_component["present"] is False and ac_component["fault"] == "NONE":
        inverter_status = (
            "probably_unpowered" if battery_component["present"] is False else "probably_off_or_fault"
        )
    else:
        inverter_status = "unknown"
    if inverter_status != "unknown":
        components["inverter"].update(
            status=inverter_status, reported_at=component_at, source="inferred_from_d2c"
        )
    components["solar"]["power_w"] = solar_power
    components["battery"].update(voltage_v=number(battery.get("voltage_v")), operating_state=battery_state)
    components["ac"].update(
        voltage_v=number(ac.get("voltage_v")), power_w=ac_power,
        supplying_load=ac_power > 0 if ac_power is not None else None,
    )
    components["inverter"]["output_voltage_v"] = number(ac.get("voltage_v"))
    csq = as_object(d2c.get("gsm_signal")).get("csq")
    csq = csq if type(csq) is int and 0 <= csq <= 31 else None
    components["gsm"]["signal_csq"] = csq

    receipt = metrics["last_telemetry_receipt"]
    last_data = datetime.fromtimestamp(receipt, timezone.utc) if receipt is not None else None
    interval = number(installation.get("report_interval_seconds"))
    if interval is None or interval <= 0:
        interval = number(data.get("interval_seconds"))
    if interval is None or interval <= 0:
        interval = 600
    active = None if last_data is None else (now - last_data).total_seconds() <= 3 * interval
    lat = number(data.get("latitude"))
    lon = number(data.get("longitude"))
    has_position = (
        validity.get("gps") is not False and lat is not None and lon is not None
        and -90 <= lat <= 90 and -180 <= lon <= 180
    )
    fix_at = instant(data.get("timestamp")) if validity.get("rtc") is not False else None
    fix_at = fix_at or instant(data.get("gateway_received_at")) or instant(telemetry.get("received_at"))
    gps_at = fix_at.isoformat() if has_position and fix_at else None
    components["gps"]["position_reported_at"] = gps_at
    solar_wh = metrics["solar_wh"]
    return {
        "device_id": kit_id,
        "installation": {
            key: installation.get(key) for key in
            ("customer_name", "installation_reference", "property_type", "address")
        },
        "period": {
            "days": days, "from": (now - timedelta(days=days)).isoformat(), "to": now.isoformat(),
        },
        "solar": {
            "voltage_v": number(solar.get("voltage_v")),
            "current_a": number(solar.get("current_a")),
            "power_w": solar_power,
            "producing": solar_power > 0 if solar_power is not None else None,
            "component_status": components["solar"]["status"],
            "within_configured_range": within_power_range(solar_power, normal_ranges.get("solar")),
            "production_kwh": round(solar_wh / 1000, 6) if solar_wh is not None else None,
            "valid_energy_windows": metrics["solar_windows"],
            "received_windows": metrics["telemetry_windows"],
            "recorded_interval_seconds": metrics["recorded_solar_seconds"],
        },
        "consumption": {
            "ac_power_w": ac_power,
            "dc_power_w": number(dc.get("power_w")),
            "usual_ac_power_w": metrics["usual_ac_w"],
            "ac_supply_status": components["ac"]["status"],
            "within_configured_range": within_power_range(ac_power, normal_ranges.get("ac")),
        },
        "battery": {
            "voltage_v": number(battery.get("voltage_v")), "current_a": current,
            "power_w": number(battery.get("power_w")), "state": battery_state,
        },
        "ac_output": {
            "voltage_v": number(ac.get("voltage_v")), "current_a": number(ac.get("current_a")),
            "active_power_w": ac_power,
        },
        "communication": {
            "active": active, "gsm_registered": components["gsm"]["present"],
            "signal_csq": csq, "network_type": None,
            "last_data_at": last_data.isoformat() if last_data else None,
            "last_component_report_at": component_at,
        },
        "location": {
            "position_confirmed": has_position if telemetry else None,
            "latitude": lat if has_position else None, "longitude": lon if has_position else None,
            "position_reported_at": gps_at, "geofence": geofence.get("data"),
            "enclosure_integrity": installation.get("enclosure_integrity"),
        },
        "components": components,
    }
