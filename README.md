# House Master – firmware pentru Kincony KC868-A4S + IOExtender

Firmware propriu (fără ESPHome) pentru controlerul central al casei. Întrerupătoarele de perete intră în placă, iar logica rulează **local pe placă**, deci luminile merg și fără rețea, MQTT sau Home Assistant. Configurarea se face dintr-o interfață web servită chiar de placă. Home Assistant primește totul automat prin MQTT discovery.

## Ce face

- **Prima pornire:** placa deschide AP-ul `HouseMaster-XXXX` (parola `housemaster`). Te conectezi la el și interfața se deschide singură (sau mergi la `http://192.168.4.1`). Alegi **WiFi** (cu scanare de rețele) sau **LAN**, DHCP sau IP fix, apoi salvezi. Placa repornește și se conectează.
- **După conectare:** interfața e la `http://housemaster.local` sau la IP-ul plăcii.
- **Dispozitive:** legi intrările de ieșiri. Ieșirile sunt cele fixe ale plăcii (R1–4, AO1–8, PW1–8), nu se pot inventa altele.
  - **Comutator** (releu sau ieșire PCA9685 folosită on/off). Are 3 moduri:
    - buton cu revenire: fiecare apăsare comută;
    - întrerupător clasic: fiecare schimbare de poziție comută, merge cu oricâte întrerupătoare, ca la scară;
    - urmărește intrarea: ieșirea e ON cât timp intrarea e activă.
  - **Dimmer** (doar AO1–8 sau PW1–8). Poate fi cu butoane „sus” și „jos” (ca înainte) sau cu un singur buton, unde apăsarea lungă alternează direcția. Se setează pasul, viteza, pragul pentru apăsarea lungă, ieșirea minimă și maximă, și curba gamma.
  - Fiecare dispozitiv poate avea până la 8 intrări pe listă, adică poate fi comandat din mai multe locuri.
  - Butonul **Învață**: apeși întrerupătorul de pe perete și intrarea se completează singură.
- **Senzori:** orice intrare poate apărea în HA ca `binary_sensor` (ușă, fereastră, mișcare etc.).
- **Tabul Stare:** harta live a tuturor celor 82 de intrări și 20 de ieșiri, cu ce dispozitiv folosește fiecare canal. Ieșirile libere se pot testa direct de aici. Tot aici vezi starea cipurilor I²C.
- **Validare la salvare:** o ieșire nu poate fi folosită de două dispozitive, un dimmer nu poate fi pus pe releu, ID-urile trebuie să fie unice.
- **Revenire după pană de curent:** fiecare dispozitiv revine la ultima stare (se poate dezactiva per dispozitiv).
- **Sistem:**
  - backup și restaurare a configurației (JSON);
  - actualizare firmware din browser (OTA);
  - parolă opțională pe interfață (utilizator `admin`);
  - frecvența PWM;
  - repornire, mod configurare, resetare din fabrică.
- **Revenire în modul AP:**
  - automat, dacă placa nu are rețea 60 s (cât timp nu are rețea, reîncearcă WiFi-ul la fiecare 2 minute);
  - sau ții butonul **BOOT (IO0)** apăsat 10 s;
  - sau din Sistem → Mod configurare.

## Hardware (fix, în `src/hal.cpp` și `src/hw_map.h`)

| Canal | Ce e | Detalii |
|---|---|---|
| DI1–DI8 | intrări A4S | PCF8574 0x22, P0–P7, activ pe 0 |
| DI9–DI12 | intrări A4S | PCF8574 0x24, P4–P7, activ pe 0 |
| R1–R4 | relee A4S | PCF8574 0x24, P0–P3, activ pe 0 |
| AO1–AO8 | ieșiri 0-10V | PCA9685 0x40, canalele 0–7 |
| PW1–PW8 | ieșiri PWM | PCA9685 0x40, canalele 8–15 ⚠️ |
| X1–X70 | IOExtender | 5× MCP23017 (0x20, 0x21, 0x23, 0x25, 0x26), 14 pe cip, ordinea GPB6…GPB0, GPA0…GPA6 (GPA7/GPB7 nefolosite) |
| AI1–AI4 | intrări analogice | GPIO36, 39, 34, 35 (doar afișate în interfață) |
| I²C | magistrală | SDA GPIO4, SCL GPIO16, 400 kHz |
| Ethernet | LAN8720 | MDC 23, MDIO 18, ceas GPIO17_OUT, PHY 0 |
| RS485 | rezervat | GPIO32/33 (pentru Modbus în v2) |

⚠️ **De verificat pe placă:**
- Forumul Kincony confirmă că AO1–8 sunt canalele 0–7. Că PW1–8 sunt canalele 8–15 e dedus. Verifică din tabul Stare: click pe PW1 și măsori ieșirea.
- Ieșirea 0-10V a A4S nu e liniară (Kincony confirmă). Pentru fiecare dimmer, folosește „ieșire minimă/maximă” și „gamma” până merge bine.

## MQTT / Home Assistant

| Topic | Rol |
|---|---|
| `housemaster/status` | `online` / `offline` (LWT, păstrat) |
| `housemaster/<id>/state` | lumini: JSON `{"state":"ON","brightness":0-255}`; switch și senzori: `ON` / `OFF` |
| `housemaster/<id>/set` | comenzi: JSON pentru lumini, `ON` / `OFF` / `TOGGLE` pentru switch |
| `housemaster/<id>/attr` | ce ieșire și ce intrări are dispozitivul (atribute în HA) |
| `homeassistant/<light\|switch\|binary_sensor>/<uid>/<id>/config` | discovery |

- Toate entitățile apar sub un singur device în HA.
- Entitățile șterse din configurație dispar automat și din HA.
- Când HA repornește (`homeassistant/status` = `online`), placa retrimite discovery-ul.

## Compilare și încărcare

Ai nevoie de VS Code + extensia PlatformIO. Platforma e **pioarduino** (Arduino-ESP32 3.x) și se descarcă singură la prima compilare.

```bash
pio run -e kc868_a4s                 # compilare
pio run -e kc868_a4s -t upload       # prima dată, prin USB
pio device monitor                   # log serial 115200
pio run -e kc868_a4s_ota -t upload   # ulterior, prin rețea (curl către /update)
```

Sau încarci `.pio/build/kc868_a4s/firmware.bin` din Sistem → Actualizare firmware.

`web/index.html` e sursa interfeței. La fiecare compilare, `scripts/embed_web.py` îl comprimă în `src/web_index.h`.

**Teste pe PC** (logica și validarea, fără placă). ArduinoJson e header-only: `git clone https://github.com/bblanchon/ArduinoJson`.

```bash
g++ -std=c++17 -I src -I <ArduinoJson>/src test/host/test_main.cpp src/logic.cpp src/hw_map.cpp src/config_json.cpp src/mb_core.cpp -o hmtest && ./hmtest
```

## Structura

```
src/hw_map.*       canalele fizice (nume ↔ index)
src/hal.*          I²C: PCF8574, MCP23017, PCA9685, debounce 30 ms
src/logic.*        comutatoare și dimmere (fără Arduino, testabil pe PC)
src/config*.cpp    configurație JSON + validare
src/storage.cpp    LittleFS (/config.json) + NVS (stări, flag-uri)
src/mb_core.*      Modbus: cadre, CRC, decodare, plan de citire, logica zonelor (testabil pe PC)
src/modbus.*       taskul Modbus: polling, zone, scanare / citire / scriere manuală
src/net.*          WiFi / Ethernet / AP de configurare + captive portal + mDNS
src/mqtt.*         MQTT + Home Assistant discovery
src/web.*          server web, API REST, WebSocket live, OTA
src/main.cpp       taskul I/O (10 ms, core 1) + bucla principală
web/index.html     interfața
test/host/         teste unitare pentru PC
```

Taskul I/O citește intrările, rulează logica și scrie ieșirile la fiecare 10 ms, independent de rețea. O reconectare MQTT blocată sau un client web lent nu întârzie luminile.

## Modbus RTU (RS485) – tabul „Modbus”

Placa este master pe bus-ul RS485 al A4S (UART2: TX GPIO32, RX GPIO33). Direcția pe RS485 se comută automat din circuitul plăcii, deci firmware-ul nu are de comandat niciun pin.

1. **Scanare & citire**:
   - **Scanare:** placa întreabă pe rând fiecare adresă dintr-un interval, cu viteza și formatul alese, și listează cine răspunde. Un răspuns cu „registru inexistent” confirmă și el că la adresa respectivă e un dispozitiv.
   - **Citire manuală:** citești un bloc de registre, iar fiecare valoare apare în hex, U16, S16, ×0.1 și pe biți. Poate repeta citirea la 1 s, iar ce se schimbă se aprinde. Fiecare registru se poate trimite direct în șablon cu „+ în șablon”.
   - **Scriere manuală** (FC05/06/16), cu confirmare și jurnal TX/RX în hex.
2. **Șabloane**: un șablon = un model de dispozitiv, construit din manual.
   - Pentru fiecare registru alegi:
     - funcția (01/02/03/04);
     - adresa;
     - tipul (U16, S16, U32, S32, float32, bit n);
     - scala și unitatea;
     - dacă e RW și limitele;
     - un **rol**.
   - Fiecare registru poate fi testat sau scris direct din editor.
   - Rolurile `onoff`, `setpoint`, `temp`, `humidity` și `demand` formează entitatea `climate` în HA, dacă șablonul e bifat „e termostat”.
   - Rolul `entitate` produce `sensor`, `number`, `switch` sau `binary_sensor`, după tip și acces.
   - Șabloanele se exportă și se importă ca JSON.
3. **Dispozitive pe bus & zone**:
   - Setările bus-ului: viteza, formatul și timeout-ul.
   - Fiecare dispozitiv de pe bus are un nume, o adresă și un șablon. În HA apare ca device separat, legat de „House Master”.
   - O **zonă** se leagă de un termostat și poate funcționa în două moduri:
     - *Termostatul decide*: termostatul își comandă singur releul, iar placa citește doar registrul cu rolul `demand` („cere căldură”).
     - *Placa decide*: termostatul e doar senzor + setpoint. Placa pornește circuitul sub setpoint − histerezis și îl oprește la setpoint, printr-un releu A4S sau un releu Modbus. Dacă termostatul nu răspunde, zona fie se oprește, fie merge un procent fix din timp (anti-îngheț).
   - **Cerere centrală:** un releu local cuplat cât timp o zonă încălzește.
   - **Pompă:** un releu local, cu întârziere la oprire.
   - Ieșirile folosite de încălzire sunt rezervate și nu mai pot fi alese pentru lumini.

Logica zonelor rulează local, la fiecare secundă, fără HA. Topicuri MQTT:

| Topic | Rol |
|---|---|
| `housemaster/mb/<dispozitiv>/state` | JSON cu valorile registrelor |
| `housemaster/mb/<dispozitiv>/avail` | `online` / `offline` |
| `housemaster/mb/<dispozitiv>/<registru>/set` | scriere |
| `housemaster/mb/<dispozitiv>/mode/set` | climate heat/off |
| `housemaster/zone/<id>/state` | zona încălzește: `ON` / `OFF` |
| `housemaster/heat/demand` | cererea către centrală |
| `housemaster/heat/pump` | pompa |

Termostatele actuale (adresele 1–11, 9600 8N1) au un șablon gata de făcut din registrele cunoscute:
- `0x0000` bit 0, RW: pornit/oprit, rol `onoff`;
- `0x0004` U16 ×0.1, RW, 15–35: rol `setpoint`;
- `0x0006` U16 ×0.1: rol `temp`;
- `0x0008` bit 0: încălzește (releul intern), rol `demand`.

Șablonul complet e în `templates/termostat-pardoseala.json` (Modbus → Șabloane → Importă JSON).

Pentru un model nou de termostat, registrul „cere căldură” se caută cu citirea manuală live: schimbi setpoint-ul până face clic releul și vezi care registru se schimbă.
