import esphome.codegen as cg
from esphome.components import esp32
from esphome.components.mipi_rgb import display as mipi_rgb
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_MODEL, CONF_SPI_ID

AUTO_LOAD = ["mipi_rgb"]
DEPENDENCIES = ["psram"]

buffered_rgb = cg.esphome_ns.namespace("buffered_rgb").class_(
    "BufferedRgb", mipi_rgb.mipi_rgb
)


def validate(config):
    config = mipi_rgb.CONFIG_SCHEMA(config)
    if config[CONF_MODEL] != "RPI" or CONF_SPI_ID in config:
        raise cv.Invalid("Buffered RGB requires the parallel RPI model")
    config[CONF_ID].type = buffered_rgb
    return config


CONFIG_SCHEMA = cv.All(
    esp32.only_on_variant(supported=[esp32.VARIANT_ESP32S3]),
    validate,
)
FINAL_VALIDATE_SCHEMA = mipi_rgb.FINAL_VALIDATE_SCHEMA


async def to_code(config):
    esp32.include_builtin_idf_component("esp_lcd")
    await mipi_rgb.to_code(config)
