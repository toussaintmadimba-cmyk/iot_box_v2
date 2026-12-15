# Djua Box Telemetry API

This FastAPI service receives telemetry published by the ESP32 and exposes it
to a dashboard or any other HTTP client. It works across different networks:
both the ESP32 and this API connect to the same MQTT broker over the internet.

## Run locally

From this `api` folder:

```powershell
uv sync
if (!(Test-Path .env)) { Copy-Item .env.example .env }
uv run uvicorn app.main:app --env-file .env
```

Open `http://127.0.0.1:8000/docs` for the interactive API documentation.

### Connect the SMS gateway

The included settings use a broker on the same machine as DJUA_SMS and FastAPI.
For a loopback-only development broker, run `uvx --from amqtt amqtt -c mqtt-local.yaml`
in a second terminal from the API directory. Alternatively configure the existing
broker in both services. The gateway needs a build with D2C publishing enabled.
Set these values in the gateway's existing configuration, preserving its SIM,
sender and HMAC settings.

```dotenv
DELIVERY_MODE=MQTT_ONLY
MQTT_HOST=127.0.0.1
MQTT_PORT=1883
MQTT_TLS=false
MQTT_TOPIC_PREFIX=djua/test
MQTT_QOS=1
```

Use `MQTT_AND_HTTP` if the gateway also delivers HTTP. For separate hosts,
use a shared broker hostname, `MQTT_TLS=true`, the broker's TLS port (usually
8883), and the appropriate `MQTT_USERNAME` and `MQTT_PASSWORD` for each
service. The API needs read access to `<prefix>/+/#`. Use one API worker with
a unique, stable `DJUA_API_MQTT_CLIENT_ID` to resume its broker session.

Verify that `GET /health` shows both `mqtt.connected` and `mqtt.subscribed`
as true. Confirm the actual device appears in `GET /devices`, then check
`GET /devices/{device_id}/dashboard?days=30`. Start the subscriber before
the box boots to capture its initial component snapshot.

## Test topic

The default configuration subscribes to every structured data topic of each
device:

```text
djua/test/+/#
```

That includes the firmware topics:

```text
djua/test/DJUA-KIN-000001/telemetry
djua/test/DJUA-KIN-000001/geofence
djua/test/DJUA-KIN-000001/geofence/events
djua/test/DJUA-KIN-000001/components/events
```

## Endpoints

| Endpoint | Purpose |
| --- | --- |
| `GET /health` | MQTT connection state and received-device count |
| `GET /devices` | Devices that have sent telemetry |
| `GET /devices/{device_id}/dashboard?days=30` | Installation overview, live values, solar total, GPS, communication, and component status |
| `GET /devices/{device_id}/telemetry/latest` | Most recent device message |
| `GET /devices/{device_id}/telemetry?limit=100` | Recent messages for a device |
| `GET /devices/{device_id}/geofence/latest` | Latest calculated geofence state |
| `GET /devices/{device_id}/geofence?limit=100` | Geofence snapshots and events |
| `WS /ws/telemetry` | Direct sensor values and calculated telemetry |
| `WS /ws/geofence` | Calculated geofence states and enter/exit events |

The telemetry record preserves every field emitted by the ESP32: RTC timestamp,
GPS coordinates, INA228/INA3221 DC measurements, PZEM AC measurements, telemetry interval, and the
currently defined solar and AC fields. Geofence records preserve the position,
distance to the zone, state, transition event, and confirmation calculation.

## Installation dashboard

`GET /devices/{device_id}/dashboard` defaults to a rolling 30-day period. Pass
`days` from 1 to 30 for a shorter period. A device is visible after its first
message or once it appears in the configured installation records.

| Screen | Response fields |
| --- | --- |
| Header | `installation.customer_name`, `installation.installation_reference`, `installation.property_type`, `installation.address`, `communication.active`, `communication.last_data_at` |
| Production solaire | `solar.production_kwh`, `solar.power_w` |
| Consommation | `consumption.ac_power_w`, `consumption.usual_ac_power_w`, `consumption.dc_power_w` |
| Communication | `communication.gsm_registered`, `communication.signal_csq`, `communication.last_data_at` |
| Boîtier et localisation | `location.position_confirmed`, coordinates, position report time, geofence, and configured enclosure integrity |
| Mesures techniques | `solar`, `battery`, `ac_output`, `location`, and `communication` |
| État des composants requis | `components.solar`, `battery`, `inverter`, `ac`, `gps`, and `gsm`, plus `dc_loads` and `rtc` |

The API sums valid `solar.energy_interval_wh` values for unique reports whose
measurement windows end in the selected period and converts Wh to kWh. When the
device clock is unavailable, it uses gateway receipt time, then API receipt
time. A total of `null` means there are no valid energy windows, while zero is
a measured total. The response includes valid and received window counts and the
sum of the reported durations for valid windows. Gaps in delivery reduce the
observed total. SQLite starts collecting when this API is first run and
preserves dashboard data across restarts.

`usual_ac_power_w` is the mean of the valid AC power readings in the selected
period. `communication.active` uses the latest unique telemetry receipt and a
threshold of three reporting intervals. Reported GSM registration, signal
quality, and component faults come from the highest-sequence D2C snapshot.
The inverter status is inferred from battery and AC status. Radio technology
such as 4G stays `null` because D2C reports signal quality rather than network
technology. For the overview badges, `within_configured_range` compares the
latest solar or AC power with the optional installation ranges in watts. It
stays `null` when readings or limits are unavailable. A range check alone
carries no day/night or equipment health diagnosis.

Use `DJUA_INSTALLATIONS_FILE` to supply an optional JSON file keyed by firmware
kit ID. Installation values stay `null` until supplied. The status for a
component stays `unknown` until the gateway publishes a D2C snapshot for it.

```json
{
  "DJUA-KIN-000001": {
    "customer_name": "Example customer",
    "installation_reference": "INS-00001",
    "property_type": "Maison individuelle",
    "address": "Example address",
    "report_interval_seconds": 600,
    "expected_components": {"solar": true, "battery": true, "inverter": true, "ac": true, "gps": true, "gsm": true},
    "normal_power_ranges_w": {"ac": {"min": 0, "max": 500}},
    "enclosure_integrity": null
  }
}
```

Enclosure integrity is optional externally provided status. Installations with
customer data should serve this API behind the dashboard's access control.

For the SMS path, configure the gateway and API to use the same MQTT broker and
topic prefix. The gateway build must publish normalized D2C JSON at
`djua/test/<kit_id>/components/events`. Use a persistent volume for the
database in deployments. Set `DJUA_DASHBOARD_DB` to use a different path.

## Delivery reliability

The current Arduino-compatible firmware uses PubSubClient with MQTT QoS 0. A
telemetry record emitted while the broker connection is unavailable is not
retried. Geofence events are temporarily retained in RAM until reconnection,
but do not survive an ESP32 restart.

The existing telemetry and geofence history endpoints and WebSocket buffers
keep up to 500 messages in memory by default. Set `TELEMETRY_HISTORY_LIMIT`
to change that limit. The dashboard uses its separate durable SQLite history.

## Configuration

Uvicorn loads the local file with `--env-file .env`. Existing environment
variables take precedence. The original `MQTT_BROKER_HOST`, `MQTT_BROKER_PORT`,
and full `MQTT_TOPIC` overrides take priority over gateway-style variables.
Without broker configuration the legacy test default is test.mosquitto.org.

For production, replace the public test broker with an authenticated TLS broker
and replace the open CORS policy with the URL of your dashboard.
