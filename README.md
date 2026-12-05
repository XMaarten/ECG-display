# ECG Display

An ESPHome monitor for the **Waveshare ESP32-S3-Touch-LCD-7B** (1024 × 600, 16 MB flash, 8 MB PSRAM), **Polar H10**, and **Shelly BLU Button1**. The black screen shows a large heart-rate number above a green five-second ECG trace with orange Shelly event markers. The board saves raw ECG and symptom markers to microSD. It can also stream both over MQTT to a separate analysis container.

## Using the monitor

- Enter your Bluetooth MAC addresses and network details in `secrets.yaml` using `secrets.example.yaml` as a template. Insert a FAT32-formatted microSD card and configure the Shelly to send unencrypted BTHome v2 advertisements.
- Moisten the electrodes, clip the H10 transmitter onto the chest strap, and put it on. The monitor connects automatically to the configured Bluetooth address. If it has trouble connecting, close other apps that are reading ECG from the H10.
- The graph shows five seconds at a fixed ±1 mV scale. About 800 ms of display buffering lets the trace scroll steadily between Bluetooth packets. Display-only baseline correction keeps slow drift and electrode offset around zero. CSV and MQTT contain the raw samples. Missing ECG packets appear as gaps. Recording starts automatically when valid samples arrive and resumes when the signal returns.
- Press the Shelly button to log a symptom whenever the microSD card is available. An orange line marks the button event on the ECG graph and scrolls out of view with the trace. Repeated Bluetooth advertisements with the same packet ID produce one marker.

  | Button presses | Symptom marker |
  | --- | --- |
  | 1 | Symptom |
  | 2 | Dizziness |
  | 3 | Heart palpitations |

- Before removing the card, take off the chest strap. Once the trace clears, wait at least two more seconds for buffered samples to sync, then switch off the monitor. If the ESPHome logs report a microSD write error, switch off the monitor and check the card before restarting.

## Updating the firmware

ESPHome checks GitHub `main` for both external components each time it validates the configuration because `refresh` is set to `0s`. Build and upload the firmware through ESPHome to apply the updates to the board. Apply any changes to `ecg-display.yaml` separately to your device configuration. [ESPHome external component refresh](https://esphome.io/components/external_components/#refresh)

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
- [Espressif RGB LCD guidance for screen drift and DMA buffering](https://docs.espressif.com/projects/esp-techpedia/en/latest/esp-friends/advanced-development/lcd-application-note/rgb-summary.html).
- [Polar BLE SDK for the H10](https://github.com/polarofficial/polar-ble-sdk/blob/master/documentation/products/PolarH10.md).
- [BTHome v2 packet format](https://bthome.io/format/) and [Shelly BLU Button1](https://www.shelly.com/products/shelly-blu-button1-white).
