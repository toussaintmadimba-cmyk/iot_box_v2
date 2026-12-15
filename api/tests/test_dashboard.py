import json
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

from fastapi import HTTPException

from app import main
from app.dashboard import DashboardStore, dashboard_view

KIT = "DJUA-TEST-01"
NOW = datetime(2026, 12, 14, 12, tzinfo=timezone.utc)


class DashboardTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.db_path = Path(directory.name) / "dashboard.sqlite"
        self.store = DashboardStore(self.db_path)
        self.store.initialize()
        self.addCleanup(patch.stopall)
        patch.object(main, "dashboard_store", self.store).start()
        patch.object(main, "utc_now", return_value=NOW.isoformat()).start()

    def publish(self, suffix, payload):
        message = SimpleNamespace(
            topic=f"djua/test/{KIT}/{suffix}",
            payload=json.dumps({"kit_id": KIT, **payload}).encode(),
        )
        main.on_message(None, None, message)

    def telemetry(self, sequence, hours_ago, solar_wh, valid=True, **overrides):
        self.publish("telemetry", {
            "protocol": "D2T2",
            "sequence": sequence,
            "message_id": f"D2:{KIT}:{sequence}",
            "timestamp": (NOW - timedelta(hours=hours_ago)).isoformat(),
            "gateway_received_at": (NOW - timedelta(minutes=2)).isoformat(),
            "interval_seconds": 600,
            "solar": {
                "voltage_v": 42.6, "current_a": 8.4, "power_w": 358,
                "energy_interval_wh": solar_wh,
            },
            "battery": {"voltage_v": 25.4, "current_a": -3.2},
            "ac_load": {"voltage_v": 221, "current_a": 3.5, "active_power_w": 358},
            "latitude": -4.3, "longitude": 15.3,
            "validity": {"solar_energy": valid, "gps": True},
            **overrides,
        })

    def component_event(self, sequence, ac_present, ac_fault="NONE"):
        self.publish("components/events", {
            "protocol": "D2C", "sequence": sequence,
            "timestamp": (NOW - timedelta(minutes=4)).isoformat(),
            "gateway_received_at": NOW.isoformat(),
            "gsm_signal": {"csq": 18},
            "components": {
                "solar": {"present": True, "fault": "NONE"},
                "battery": {"present": True, "fault": "NONE"},
                "ac": {"present": ac_present, "fault": ac_fault},
                "gps": {"present": True, "fault": "NONE"},
                "gsm": {"present": True},
            },
        })

    def view(self, installation=None):
        # A fresh store instance reads previously recorded state from SQLite.
        return dashboard_view(DashboardStore(self.db_path), KIT, installation, NOW, 30)

    def test_sums_only_valid_unique_solar_windows_ending_in_the_period(self):
        self.telemetry(1, 721, 1000)
        self.telemetry(2, 48, 750)
        self.telemetry(2, 48, 750)
        self.telemetry(3, 5, 500, valid=False)
        self.telemetry(4, 2, 0)
        self.telemetry(5, 0, 250)
        self.telemetry(6, -1, 1000)
        solar = self.view()["solar"]
        self.assertEqual(solar["production_kwh"], 1)
        self.assertEqual(solar["received_windows"], 4)
        self.assertEqual(solar["valid_energy_windows"], 3)
        self.assertEqual(solar["recorded_interval_seconds"], 1800)

    def test_latest_component_sequence_and_chart_data_survive_restart(self):
        self.telemetry(15, 0, 59)
        self.component_event(17, True)
        self.component_event(16, False)
        self.component_event(17, False)
        view = self.view({
            "customer_name": "Test installation",
            "expected_components": {"solar": True},
            "normal_power_ranges_w": {"ac": {"min": 0, "max": 500}},
        })
        self.assertEqual(view["installation"]["customer_name"], "Test installation")
        self.assertEqual(view["solar"]["power_w"], 358)
        self.assertEqual(view["battery"]["state"], "discharging")
        self.assertEqual(view["consumption"]["usual_ac_power_w"], 358)
        self.assertTrue(view["consumption"]["within_configured_range"])
        self.assertIsNone(view["solar"]["within_configured_range"])
        self.assertTrue(view["communication"]["active"])
        self.assertTrue(view["communication"]["gsm_registered"])
        self.assertEqual(view["communication"]["signal_csq"], 18)
        self.assertIsNone(view["communication"]["network_type"])
        self.assertTrue(view["location"]["position_confirmed"])
        self.assertIsNone(view["location"]["enclosure_integrity"])
        self.assertTrue(view["components"]["solar"]["expected"])
        self.assertTrue(view["components"]["ac"]["present"])
        self.assertEqual(view["components"]["inverter"]["status"], "probably_running")
        self.assertIn(KIT, self.store.devices())

        self.component_event(18, False, "TIMEOUT")
        self.assertEqual(self.view()["components"]["inverter"]["status"], "unknown")

    def test_component_only_and_unknown_devices(self):
        self.assertIsNone(self.view())
        with self.assertRaises(HTTPException) as error:
            main.device_dashboard(KIT, days=30)
        self.assertEqual(error.exception.status_code, 404)
        self.component_event(1, False)
        view = main.device_dashboard(KIT, days=30)
        self.assertIsNone(view["solar"]["production_kwh"])
        self.assertIsNone(view["communication"]["active"])
        self.assertEqual(view["components"]["inverter"]["status"], "probably_off_or_fault")

    def test_no_rtc_uses_gateway_time_and_replayed_sms_keeps_original_receipt(self):
        self.telemetry(1, 1000, 0, validity={"rtc": False, "solar_energy": True})
        original = self.view()["communication"]["last_data_at"]
        self.telemetry(1, 1000, 0, gateway_received_at=NOW.isoformat(),
                       validity={"rtc": False, "solar_energy": True})
        view = self.view()
        self.assertEqual(view["solar"]["production_kwh"], 0)
        self.assertEqual(view["solar"]["received_windows"], 1)
        self.assertEqual(view["communication"]["last_data_at"], original)
