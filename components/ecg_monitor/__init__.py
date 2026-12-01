from esphome import pins
import esphome.codegen as cg
from esphome.components import ble_client, esp32
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["ble_client", "display"]

monitor_ns = cg.esphome_ns.namespace("ecg_monitor")
ECGMonitor = monitor_ns.class_("ECGMonitor", cg.Component, ble_client.BLEClientNode)
CONF_SD_MODE_PIN = "sd_mode_pin"

CONFIG_SCHEMA = (
    cv.Schema({
        cv.GenerateID(CONF_ID): cv.declare_id(ECGMonitor),
        cv.Required(CONF_SD_MODE_PIN): pins.gpio_output_pin_schema,
    })
    .extend(cv.COMPONENT_SCHEMA)
    .extend(ble_client.BLE_CLIENT_SCHEMA)
)


async def to_code(config):
    esp32.require_fatfs()
    esp32.require_vfs_dir()
    esp32.include_builtin_idf_component("fatfs")
    esp32.include_builtin_idf_component("esp_driver_sdmmc")
    esp32.include_builtin_idf_component("sdmmc")
    var = await ble_client.new_ble_node_component(config)
    pin = await cg.gpio_pin_expression(config[CONF_SD_MODE_PIN])
    cg.add(var.set_sd_mode_pin(pin))
