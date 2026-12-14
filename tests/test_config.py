"""Exercise validation and code generation through the real ESPHome CLI."""

import subprocess
import sys
import tempfile
import unittest
from importlib import import_module
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[1]
# components/ is an ESPHome namespace directory, not an installed Python package.
helper_comfoair = import_module("components.comfoair").helper_comfoair


class ConfigTests(unittest.TestCase):
    """Validate optional entities and the UART contract."""

    @staticmethod
    def add_proxy(config, proxy):
        """Add a second UART (uart_proxy) and set proxy_uart.

        None values in proxy remove keys. The key "use" sets proxy_uart directly.
        """
        proxy_uart = {"id": "uart_proxy", "tx_pin": "GPIO17", "rx_pin": "GPIO18", "baud_rate": 9600}
        for key, value in proxy.items():
            if key == "use":
                continue
            if value is None:
                proxy_uart.pop(key, None)
            else:
                proxy_uart[key] = value
        config["uart"] = [config["uart"], proxy_uart]
        config["comfoair"]["proxy_uart"] = proxy.get("use", "uart_proxy")

    def run_config(self, *, uart=None, proxy=None, entities=None, remove=(), generate=False):
        """Run an isolated config, optionally returning its generated C++.

        Keys in remove are deleted from the comfoair block.
        """
        config = yaml.safe_load((ROOT / "tests/minimal.yaml").read_text())
        config["external_components"][0]["source"]["path"] = str(ROOT / "components")
        if uart:
            for key, value in uart.items():
                if value is None:
                    config["uart"].pop(key, None)
                else:
                    config["uart"][key] = value
        if proxy is not None:
            self.add_proxy(config, proxy)
        if entities:
            config["comfoair"].update(entities)
        for key in remove:
            config["comfoair"].pop(key, None)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "test.yaml"
            path.write_text(yaml.safe_dump(config))
            command = [sys.executable, "-m", "esphome"]
            command += ["compile", "--only-generate"] if generate else ["config"]
            result = subprocess.run(
                command + [str(path)], capture_output=True, text=True, check=False
            )
            generated = ""
            if generate and result.returncode == 0:
                source = Path(directory) / ".esphome/build/comfoair-minimal/src/main.cpp"
                generated = source.read_text()
            return result, generated

    def test_minimal_without_size_select(self):
        """Issue #97: an omitted select must not create an entity."""
        result, generated = self.run_config(generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("set_size_select", generated)

    def test_climate_name(self):
        """ESPHome's entity registration names the climate; no custom setter remains."""
        result, generated = self.run_config(generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        # Preserve the entity name and object ID across ESPHome versions.
        self.assertRegex(
            generated,
            r"App\.register_climate\(comfoair_id, "
            r'(?:"ComfoAir"|ESPHOME_PSTR\("ComfoAir"\)), '
            r"1682560679,",
        )
        self.assertNotIn("set_name(", generated)

        # Like other entities, the climate may be ID-only (internal).
        result, _ = self.run_config(remove=("name",))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_climate_temperature_source(self):
        """Only return and supply air are accepted, with supply air as the default."""
        for entities, expected in (
            ({}, "true"),
            ({"climate_temperature_source": "return_air"}, "false"),
            ({"climate_temperature_source": "supply_air"}, "true"),
        ):
            with self.subTest(entities=entities):
                result, generated = self.run_config(entities=entities, generate=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(f"set_climate_use_supply_air({expected})", generated)
                self.assertNotIn("set_supply_air_temperature(", generated)
                self.assertNotIn("set_return_air_temperature(", generated)

        result, _ = self.run_config(entities={"climate_temperature_source": "outside_air"})
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("climate_temperature_source", result.stdout + result.stderr)

    def test_temperature_smoothing(self):
        """T1-T4 get a 30-sample moving average unless the YAML sets filters."""
        temps = ("outside", "supply", "return", "exhaust")
        entities = {f"{name}_air_temperature": {"name": name} for name in temps}
        result, generated = self.run_config(entities=entities, generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(generated.count("SlidingWindowMovingAverageFilter(30, 1, 1)"), 4)

        entities = {name: {**value, "filters": []} for name, value in entities.items()}
        entities["supply_air_temperature"]["filters"] = [{"offset": 1.0}]
        result, generated = self.run_config(entities=entities, generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("SlidingWindowMovingAverageFilter", generated)
        self.assertIn("OffsetFilter", generated)

    def test_climate_absent_and_off_mode(self):
        """Absent keeps Quiet and Off stays hidden unless configured."""
        result, generated = self.run_config(generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("set_climate_off_mode(false)", generated)
        self.assertNotIn("set_absent_fan_mode_name(", generated)

        entities = {"climate_absent_fan_mode": "Abwesend", "climate_off_mode": True}
        result, generated = self.run_config(entities=entities, generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("set_climate_off_mode(true)", generated)
        self.assertRegex(generated, r'set_absent_fan_mode_name\((?:ESPHOME_PSTR\()?"Abwesend"')

        result, _ = self.run_config(entities={"climate_absent_fan_mode": ""})
        self.assertNotEqual(result.returncode, 0)

    def test_explicit_size_select(self):
        """Existing named and ID-only selects still generate code."""
        for select in ({"name": "Unit size"}, {"id": "unit_size"}):
            with self.subTest(select=select):
                result, generated = self.run_config(entities={"size_select": select}, generate=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("set_size_select", generated)

    def test_all_entities(self):
        """Every supported entity must validate and keep its codegen setter."""
        entities = {key: {"name": key} for keys in helper_comfoair.values() for key in keys}
        result, generated = self.run_config(entities=entities, generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for key in entities:
            self.assertIn(f"set_{key}(", generated)
        result, _ = self.run_config(entities=entities)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        validated = yaml.safe_load(result.stdout)["comfoair"]
        counters = {
            "level0_hours",
            "level1_hours",
            "level2_hours",
            "level3_hours",
            "bypass_open_hours",
            "preheating_hours",
            "frost_protection_hours",
            "filter_hours",
        }
        for key in helper_comfoair["sensor"]:
            with self.subTest(state_class=key):
                expected = "total_increasing" if key in counters else "measurement"
                self.assertEqual(validated[key]["state_class"], expected)
        # Durations and binary states use HA device classes; units are unchanged.
        device_classes = {
            **{key: "duration" for key in counters},
            "response_age": "duration",
            "frost_protection_minutes": "duration",
            "bathroom_switch_on_delay_minutes": "duration",
            "boost_ventilation_minutes": "duration",
            "bypass_valve_open": "opening",
            "filter_status_full": "problem",
            "supply_fan_active": "running",
            "frost_protection_active": "cold",
            "preheating_state": "heat",
            "preheating_active": "heat",
        }
        for key, device_class in device_classes.items():
            with self.subTest(device_class=key):
                self.assertEqual(validated[key].get("device_class"), device_class)
        for key in counters:
            self.assertEqual(validated[key]["unit_of_measurement"], "h")
        # Entities without a device class icon get an mdi icon by default.
        for key in (
            "intake_fan_speed",
            "bypass_valve",
            "filter_status",
            "error_status",
            "summer_mode",
            "p10_active",
            "bypass_present",
            "filter_warning_weeks",
        ):
            with self.subTest(icon=key):
                self.assertTrue(validated[key].get("icon", "").startswith("mdi:"))
        self.assertEqual(validated["icon"], "mdi:hvac")
        self.check_settings(validated)
        # Home Assistant has no device class for these values. A wrong class
        # gives a warning and, for volume, a unit conversion.
        units = {
            "intake_fan_speed": "%",
            "exhaust_fan_speed": "%",
            "intake_fan_speed_rpm": "RPM",
            "exhaust_fan_speed_rpm": "RPM",
            "return_air_level": "%",
            "supply_air_level": "%",
            "bypass_valve": "%",
            "bypass_factor": None,
            "bypass_step": None,
            "bypass_correction": None,
            "motor_current_bypass": None,
            "motor_current_preheating": None,
            "filter_warning_weeks": "w",
        }
        for key, unit in units.items():
            with self.subTest(sensor=key):
                self.assertFalse(validated[key].get("device_class"))
                self.assertEqual(validated[key].get("unit_of_measurement"), unit)

    def check_settings(self, validated):
        """Writable settings default to the unit's limits and stay hidden until enabled."""
        # Fan levels default to the unit's limits per level (P30..P37).
        fan_limits = {"absent": (0, 97), "low": (16, 98), "medium": (17, 99), "high": (18, 100)}
        # Settings default to the unit's limits from the installer manual.
        setting_limits = {
            "bathroom_switch_on_delay": (0, 15, 1, "min"),
            "bathroom_switch_off_delay": (0, 120, 1, "min"),
            "l1_switch_off_delay": (0, 120, 1, "min"),
            "boost_ventilation_time": (0, 120, 1, "min"),
            "filter_warning_interval": (10, 26, 1, "w"),
            "rf_high_time_short": (1, 20, 1, "min"),
            "rf_high_time_long": (1, 120, 1, "min"),
            "extractor_hood_switch_off_delay": (0, 120, 1, "min"),
            "comfort_temperature_number": (12, 28, 0.5, "°C"),
        }
        for key in helper_comfoair["number"]:
            with self.subTest(number=key):
                self.assertNotIn("initial_value", validated[key])
                self.assertEqual(validated[key]["entity_category"], "config")
                self.assertTrue(validated[key]["disabled_by_default"])
                if key in setting_limits:
                    low, high, step, unit = setting_limits[key]
                else:
                    low, high = fan_limits[key.rsplit("_", 1)[1]]
                    step, unit = 1, "%"
                self.assertEqual(validated[key]["min_value"], low)
                self.assertEqual(validated[key]["max_value"], high)
                self.assertEqual(validated[key]["step"], step)
                self.assertEqual(validated[key]["unit_of_measurement"], unit)
        # Installer settings are hidden until enabled and never restored by the ESP.
        for key in helper_comfoair["switch"] + helper_comfoair["select"]:
            with self.subTest(setting=key):
                self.assertEqual(validated[key]["entity_category"], "config")
                self.assertTrue(validated[key]["disabled_by_default"])
        for key in helper_comfoair["switch"]:
            self.assertEqual(validated[key]["restore_mode"], "DISABLED")
        self.assertTrue(validated["settings_reset"]["disabled_by_default"])
        self.assertTrue(validated["self_test"]["disabled_by_default"])
        self.assertEqual(validated["efficiency_min_temperature_difference"], 5.0)

    def test_fan_limits(self):
        """Reject unsupported limits and the formerly ignored initial_value."""
        for options in (
            {"min_value": 0},
            {"min_value": 15},
            {"max_value": 99},
            {"step": 0.5},
            {"min_value": 70, "max_value": 35},
            {"initial_value": 50},
        ):
            with self.subTest(options=options):
                result, _ = self.run_config(
                    entities={"return_air_level_low": {"name": "Low", **options}}
                )
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        # Absent may stop a fan (0); high may run at 100 %. Old limits stay valid.
        for key, options in (
            ("supply_air_level_absent", {"min_value": 0, "max_value": 97}),
            ("return_air_level_high", {"min_value": 18, "max_value": 100}),
            ("return_air_level_medium", {"min_value": 17, "max_value": 95}),
            ("supply_air_level_absent", {"min_value": 15, "max_value": 95}),
        ):
            with self.subTest(key=key, options=options):
                result, _ = self.run_config(entities={key: {"name": key, **options}})
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_setting_limits(self):
        """Writable settings stay inside the unit's limits."""
        for key, options in (
            ("bathroom_switch_on_delay", {"max_value": 16}),
            ("filter_warning_interval", {"min_value": 9}),
            ("rf_high_time_short", {"min_value": 0}),
            ("comfort_temperature_number", {"max_value": 30}),
            ("comfort_temperature_number", {"step": 0.3}),
            ("boost_ventilation_time", {"min_value": 60, "max_value": 30}),
        ):
            with self.subTest(key=key, options=options):
                result, _ = self.run_config(entities={key: {"name": key, **options}})
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        result, _ = self.run_config(
            entities={"efficiency_min_temperature_difference": 0.5}
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_select_options(self):
        """Each select gets its own options, matching the C++ labels."""
        entities = {key: {"name": key} for key in helper_comfoair["select"]}
        result, generated = self.run_config(entities=entities, generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for label in ("Large", "Right", "Present without sensor", "Unregulated", "Weekly program"):
            self.assertIn(f'"{label}"', generated)
        header = (ROOT / "components/comfoair/comfoair.h").read_text()
        for label in ("Left", "Right", "Present without sensor", "Unregulated", "Analog inputs"):
            self.assertIn(f'"{label}"', header)

    def test_invalid_uart(self):
        """Invalid UART settings fail before compilation with useful errors."""
        cases = [
            ({"baud_rate": 19200}, "requires baud rate 9600"),
            ({"data_bits": 7}, "requires 8 data bits"),
            ({"parity": "EVEN"}, "requires parity NONE"),
            ({"stop_bits": 2}, "requires 1 stop bits"),
            ({"rx_pin": None}, "declare a rx_pin"),
            ({"tx_pin": None}, "declare a tx_pin"),
        ]
        for uart, message in cases:
            with self.subTest(uart=uart):
                result, _ = self.run_config(uart=uart)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stdout + result.stderr)

    def test_proxy_uart(self):
        """A valid second UART generates the proxy setter."""
        result, generated = self.run_config(proxy={}, generate=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("set_proxy_uart_component(", generated)

    def test_invalid_proxy_uart(self):
        """The display UART needs 9600 8N1 with RX and TX, on its own UART."""
        cases = [
            ({"baud_rate": 115200}, "requires baud rate 9600"),
            ({"data_bits": 7}, "requires 8 data bits"),
            ({"parity": "EVEN"}, "requires parity NONE"),
            ({"stop_bits": 2}, "requires 1 stop bits"),
            ({"rx_pin": None}, "declare a rx_pin"),
            ({"tx_pin": None}, "declare a tx_pin"),
            ({"use": "uart_bus"}, "proxy_uart must use a different UART than uart_id"),
        ]
        for proxy, message in cases:
            with self.subTest(proxy=proxy):
                result, _ = self.run_config(proxy=proxy)
                output = result.stdout + result.stderr
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, output)
                if "use" not in proxy:
                    self.assertIn("comfoair proxy_uart", output)


if __name__ == "__main__":
    unittest.main()
