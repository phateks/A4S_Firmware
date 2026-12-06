# House Master

Firmware propriu pentru controlerul central al casei: **Kincony KC868-A4S** + placa de extensie **IOExtender** (70 de intrări). Înlocuiește vechea configurație ESPHome.

- Întrerupătoarele de perete comandă luminile **local, pe placă**. Merg și fără rețea, MQTT sau Home Assistant.
- Configurarea se face dintr-o **interfață web servită de placă**: rețea, legături intrare → ieșire, termostate Modbus, zone de încălzire. Nu e nevoie de recompilare.
- Totul apare automat în **Home Assistant** prin MQTT discovery.

![Interfața – tabul Stare](docs/img/02-stare.png)

## Ce face

| Funcție | Pe scurt |
|---|---|
| Rețea | WiFi sau LAN (Ethernet), DHCP sau IP fix, alese din interfață. AP de configurare la prima pornire și când rețeaua lipsește. |
| Lumini și relee | Comutatoare (buton, întrerupător clasic, urmărire) și dimmere 0-10V/PWM (cu 2 butoane sau cu unul). Până la 8 locuri de comandă pe dispozitiv. |
| Senzori | Orice intrare poate apărea în HA ca `binary_sensor` (ușă, fereastră, mișcare…). |
| Modbus RTU | Scanare bus, citire/scriere manuală, șabloane de dispozitive construite din manual, termostate ca entități `climate`. |
| Încălzire | Zone pe termostat, cu decizia luată fie de termostat, fie de placă. Releu pentru cererea centralei, pompă de circulație cu întârziere la oprire. |
| Întreținere | Backup/restaurare configurație, actualizare firmware **direct din release-urile GitHub** (cu verificare SHA-256) sau din browser, parolă pe interfață, stare live a tuturor intrărilor și ieșirilor. |
| Release | Automat pe GitHub la fiecare tag `fw-v*`: `.bin` de actualizare + imagine completă pentru plăci noi. |

## Pornire rapidă

1. **Compilează și încarcă** prin USB: `pio run -e kc868_a4s -t upload` ([detalii](docs/01-instalare.md)).
2. **Conectează-te la AP-ul plăcii** `HouseMaster-XXXX` (parola `housemaster`). Interfața se deschide singură, sau mergi la `http://192.168.4.1`.
3. În tabul **Rețea** alege WiFi sau LAN și salvează. Placa repornește și intră în rețeaua ta ([detalii](docs/02-prima-pornire.md)).
4. În tabul **MQTT** pune broker-ul. Placa apare singură în Home Assistant.
5. În tabul **Dispozitive** leagă întrerupătoarele de lumini ([detalii](docs/04-lumini-si-relee.md)). În tabul **Modbus** adaugă termostatele ([detalii](docs/05-modbus-si-incalzire.md)).

## Documentație

| Ghid | Conține |
|---|---|
| [01 – Instalare](docs/01-instalare.md) | Compilare, prima încărcare prin USB, actualizare din GitHub, release-uri, teste pe PC |
| [02 – Prima pornire](docs/02-prima-pornire.md) | AP de configurare, WiFi/LAN, MQTT, parolă, revenire în modul AP |
| [03 – Interfața web](docs/03-interfata.md) | Ce face fiecare tab, cu capturi |
| [04 – Lumini și relee](docs/04-lumini-si-relee.md) | Comutatoare, dimmere, senzori: cum se configurează și cum reacționează |
| [05 – Modbus și încălzire](docs/05-modbus-si-incalzire.md) | Scanare, șabloane, termostate, zone, centrală și pompă |
| [06 – Home Assistant și MQTT](docs/06-home-assistant-mqtt.md) | Entitățile create, topicurile și comenzile |
| [07 – Hardware](docs/07-hardware.md) | Harta fixă a canalelor, pinilor și adreselor I²C |
| [08 – Depanare](docs/08-depanare.md) | Probleme frecvente și cum le rezolvi |

## Structura proiectului

```
src/hw_map.*       canalele fizice (nume ↔ index)
src/hal.*          I²C: PCF8574, MCP23017, PCA9685, filtrare intrări 30 ms
src/logic.*        comutatoare și dimmere (fără Arduino, testabil pe PC)
src/config*.cpp    configurație JSON + validare
src/storage.cpp    LittleFS (/config.json) + NVS (stări, flag-uri)
src/net.*          WiFi / Ethernet / AP de configurare + captive portal + mDNS
src/mqtt.*         MQTT + Home Assistant discovery
src/mb_core.*      Modbus: cadre, CRC, decodare, plan de citire, logica zonelor (testabil pe PC)
src/modbus.*       taskul Modbus: citire periodică, zone, scanare / citire / scriere manuală
src/web.*          server web, API REST, WebSocket live, OTA
src/ghupdate.*     actualizare din release-urile GitHub (caută / instalează, SHA-256)
src/main.cpp       taskul I/O (10 ms) + bucla principală
web/index.html     interfața (inclusă automat în firmware la compilare)
templates/         șabloane Modbus gata de importat
test/host/         teste unitare pe PC
docs/              documentația și capturile de ecran
.github/workflows/ build + release automat la tag fw-v*
```
