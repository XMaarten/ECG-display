# ECG Display

An ESPHome monitor for the **Waveshare ESP32-S3-Touch-LCD-7B** (1024 × 600, 16 MB flash, 8 MB PSRAM), **Polar H10**, and **Shelly BLU Button1**. The screen shows five seconds of raw ECG at 130 Hz, the current heart rate, and the recording status. The board saves ECG and symptom markers to microSD. It can also stream both over MQTT to a separate analysis container.

## Installation

1. Use ESPHome **2026.11.1 or later**. Clone this repository and copy `secrets.example.yaml` to `secrets.yaml`.
2. Enter your Wi-Fi details, an OTA password, and the Bluetooth MAC addresses of your H10 and Shelly. You can find the addresses with a Bluetooth LE scanner. Wear the H10 so it starts advertising, and press the Shelly button to see its advertisement. Configure the Shelly to send unencrypted BTHome v2 advertisements.
3. Insert a FAT32-formatted microSD card into the Waveshare. The firmware uses the card's existing file system and never formats it.
4. Connect a data cable to the **USB TO UART** port. If needed, set the UART selector on the board to USB-to-UART. Flash the board from the repository directory.

   ```sh
   esphome run ecg-display.yaml --device /dev/ttyUSB0
   ```

   Replace `/dev/ttyUSB0` with the port shown on your computer. If the upload stalls, hold **BOOT** while resetting the board, then retry. To use the ESPHome Dashboard, place `ecg-display.yaml`, `components/`, `packages/`, and your `secrets.yaml` in the same configuration directory.

5. For later updates, choose **Wirelessly** in the ESPHome Dashboard or build and upload to the monitor's IP address.

   ```sh
   esphome compile ecg-display.yaml
   esphome upload ecg-display.yaml --device 192.168.1.50
   ```

## Using the monitor

- Moisten the electrodes, clip the H10 transmitter onto the chest strap, and put it on. The monitor connects automatically to the configured Bluetooth address. If it has trouble connecting, close other apps that are reading ECG from the H10.
- The graph shows the last five seconds at a fixed ±1 mV scale. Missing ECG packets appear as gaps. ECG recording starts automatically when the monitor receives valid samples and resumes when the signal returns.
- Press the Shelly button to log a symptom whenever the microSD card is available. The screen confirms when the marker has been written. Repeated Bluetooth advertisements with the same packet ID produce one marker.

  | Button presses | Symptom marker |
  | --- | --- |
  | 1 | Symptom |
  | 2 | Dizziness |
  | 3 | Heart palpitations |

- Before removing the card, take off the chest strap. Once the trace clears, wait at least two more seconds for buffered samples to sync, then switch off the monitor. If the screen shows a write error, switch off the monitor and check the card before restarting.

## microSD files

The monitor creates a directory when it receives the first ECG packet or symptom marker it can save after power-on. The directory name starts with `R` followed by seven hexadecimal characters. Its two CSV files cover the same power-on session, including Bluetooth reconnections.

| File | Columns |
| --- | --- |
| `ecg.csv` | `boot_us`, `polar_ns`, `ecg_uv`, `connection` |
| `events.csv` | `boot_us`, `utc_ms`, `sequence`, `presses`, `symptom` |

Join ECG samples and symptom markers using `boot_us`, the number of microseconds since the monitor started. The monitor aligns the first received Polar packet with that clock. Bluetooth reception latency and the time the Shelly needs to recognize multiple presses can affect alignment. `polar_ns` stores the Polar timestamp for each sample. `connection` changes after a reconnection or a jump in sensor time. `utc_ms` is populated once SNTP synchronizes the clock. Recording and alignment via `boot_us` work offline.

The `symptom` field in CSV and MQTT uses `symptom`, `dizziness`, or `heart palpitations`. Use the numeric `presses` field to combine recordings from different firmware versions.

## Optional MQTT

Uncomment the `packages` block at the bottom of `ecg-display.yaml` and fill in the MQTT settings in `secrets.yaml`. Subscribe your analysis container to `${device_name}/ecg` and `${device_name}/symptom`. `${device_name}` defaults to `ecg-display`.

- **`ecg-display/ecg`** publishes one JSON message per Bluetooth frame with `boot_id`, `connection`, `last_boot_us`, `last_polar_ns`, `sample_rate_hz`, and `ecg_uv`. Samples in the array run from oldest to newest. `last_polar_ns` is a string to preserve the full 64-bit value. Consecutive samples are approximately `1_000_000 / sample_rate_hz` microseconds apart.
- **`ecg-display/symptom`** publishes `boot_id`, `boot_us`, `utc_ms` (or `null`), `sequence`, `presses`, and `symptom`. Use `boot_id` to group messages from the same boot session.
- Both topics use QoS 0 with retain disabled. Live messages are sent while the broker is reachable. The microSD recording runs independently.

## Tests

```sh
esphome config ecg-display.yaml
esphome compile ecg-display.yaml
cc -std=c17 -Wall -Wextra -Werror -I components/ecg_monitor \
  components/ecg_monitor/ecg_data.c tests/ecg_data_test.c -o /tmp/ecg_data_test
/tmp/ecg_data_test
```

## References

- [Waveshare 7B documentation](https://docs.waveshare.com/ESP32-S3-Touch-LCD-7B) and [Waveshare RGB, GT911, and SDMMC examples](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-7B/tree/master/examples/ESP-IDF).
- [Polar BLE SDK for the H10](https://github.com/polarofficial/polar-ble-sdk/blob/master/documentation/products/PolarH10.md).
- [BTHome v2 packet format](https://bthome.io/format/) and [Shelly BLU Button1](https://www.shelly.com/products/shelly-blu-button1-white).
