# ECG-display

ESPHome-monitor voor de **Waveshare ESP32-S3-Touch-LCD-7B** (1024 × 600, 16 MB flash, 8 MB PSRAM), de **Polar H10** en een **Shelly BLU Button1**. Het scherm toont vijf seconden ruw ECG op 130 Hz, hartslag en opnamestatus. Het bord bewaart ECG en symptoommarkeringen op microSD. Je kunt beide gegevensstromen ook via MQTT aanbieden aan een analysecontainer.

## Installatie

1. Gebruik ESPHome **2026.11.1 of nieuwer**. Clone de repository en kopieer `secrets.example.yaml` naar `secrets.yaml`.
2. Vul je wifi-gegevens, een OTA-wachtwoord en de Bluetooth-MAC-adressen van je H10 en Shelly in. Met een Bluetooth LE-scanner kun je de adressen vinden. Doe de H10 om zodat hij adverteert en klik op de Shelly om zijn advertentie te zien. Gebruik op de Shelly onversleutelde BTHome v2-advertenties.
3. Plaats een FAT32-geformatteerde microSD-kaart in de Waveshare. De firmware gebruikt het bestaande bestandssysteem van de kaart en formatteert de kaart nooit.
4. Sluit een datakabel aan op de **USB TO UART**-poort. Selecteer zo nodig de USB-naar-UART-stand van de UART-schakelaar op het bord. Flash de Waveshare vanuit de repository.

   ```sh
   esphome run ecg-display.yaml --device /dev/ttyUSB0
   ```

   Vervang `/dev/ttyUSB0` door de poort die jouw computer toont. Als de upload blijft wachten, houd **BOOT** ingedrukt terwijl je het bord reset en herhaal de upload. Via het ESPHome Dashboard kun je `ecg-display.yaml` gebruiken als ook `components/`, `packages/` en je `secrets.yaml` in dezelfde configuratiemap staan.

5. Voor volgende updates gebruik je **Wirelessly** in het ESPHome Dashboard, of bouw en upload je via het IP-adres van de monitor.

   ```sh
   esphome compile ecg-display.yaml
   esphome upload ecg-display.yaml --device 192.168.1.50
   ```

## Gebruik

- Bevochtig de elektroden, klik de H10-zender op de borstband en doe de band om. De monitor koppelt automatisch met het geconfigureerde adres. Maak bij verbindingsproblemen de H10 vrij door andere apps die ECG uitlezen tijdelijk te sluiten.
- Tik op de grafiekschaal om te wisselen tussen ±0,5, ±1, ±2 en ±4 mV. **Pauzeren** bevriest alleen de grafiek. De opname en hartslagweergave lopen door. Ontbrekende ECG-pakketten laten een opening in de grafiek achter.
- Gebruik de Shelly voor een markering. Het scherm bevestigt zodra de markering op de kaart is weggeschreven. Herhaalde Bluetooth-advertenties met hetzelfde pakketnummer leveren één markering op.

  | Shelly | Markering |
  | --- | --- |
  | 1× | Symptoom |
  | 2× | Duizeligheid |
  | 3× | Hartkloppingen |

- De opname start automatisch na inschakelen met een kaart. Tik op **Stoppen** en wacht op **SD: veilig te verwijderen** voordat je de kaart uitneemt. Met **Starten** open je een nieuwe opname.

## Bestanden op de microSD-kaart

Elke opname heeft een eigen map (`R` gevolgd door zeven hexadecimale tekens) met twee CSV-bestanden.

| Bestand | Kolommen |
| --- | --- |
| `ecg.csv` | `boot_us`, `polar_ns`, `ecg_uv`, `connection` |
| `events.csv` | `boot_us`, `utc_ms`, `sequence`, `presses`, `symptom` |

Koppel ECG en symptomen op `boot_us`, de tijd sinds het inschakelen in microseconden. De monitor legt de Polar-sensortijd bij het eerste ontvangen pakket op die tijdas. De BLE-ontvangstvertraging en de tijd die de Shelly nodig heeft om meerdere klikken te herkennen kunnen de uitlijning beïnvloeden. `polar_ns` bewaart de Polar-tijd per sample en `connection` verandert na een nieuwe verbinding of een sprong in de sensortijd. `utc_ms` wordt ingevuld zodra de klok via SNTP gesynchroniseerd is. Opnemen en uitlijnen op `boot_us` werken ook zonder wifi.

## Optioneel MQTT

Activeer het `packages`-blok onderaan `ecg-display.yaml` en vul de MQTT-instellingen in `secrets.yaml` in. Abonneer je analysecontainer op `${device_name}/ecg` en `${device_name}/symptom`. Standaard is `${device_name}` gelijk aan `ecg-display`.

- **`ecg-display/ecg`** bevat één JSON-bericht per BLE-frame met `boot_id`, `connection`, `last_boot_us`, `last_polar_ns`, `sample_rate_hz` en `ecg_uv`. De array loopt van oudste naar nieuwste sample. `last_polar_ns` is een string om de volledige 64-bits waarde te behouden. Elke sample ligt ongeveer `1_000_000 / sample_rate_hz` µs vóór de volgende.
- **`ecg-display/symptom`** bevat `boot_id`, `boot_us`, `utc_ms` (of `null`), `sequence`, `presses` en `symptom`. Gebruik `boot_id` om berichten uit dezelfde startsessie samen te voegen.
- Beide topics gebruiken QoS 0 zonder retain. MQTT stuurt alleen live berichten wanneer de broker bereikbaar is. De microSD-opname loopt dan zelfstandig door.

## Tests

```sh
esphome config ecg-display.yaml
esphome compile ecg-display.yaml
cc -std=c17 -Wall -Wextra -Werror -I components/ecg_monitor \
  components/ecg_monitor/ecg_data.c tests/ecg_data_test.c -o /tmp/ecg_data_test
/tmp/ecg_data_test
```

## Bronnen

- [Waveshare 7B-documentatie](https://docs.waveshare.com/ESP32-S3-Touch-LCD-7B) en [Waveshare-voorbeelden voor RGB, GT911 en SDMMC](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-7B/tree/master/examples/ESP-IDF).
- [Polar BLE SDK voor de H10](https://github.com/polarofficial/polar-ble-sdk/blob/master/documentation/products/PolarH10.md).
- [BTHome v2-pakketformaat](https://bthome.io/format/) en [Shelly BLU Button1](https://www.shelly.com/products/shelly-blu-button1-white).
