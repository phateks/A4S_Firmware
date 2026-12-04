# 06 – Home Assistant și MQTT

Placa publică totul prin **MQTT discovery**. Nu trebuie scris nimic în `configuration.yaml`: e nevoie doar de integrarea MQTT din Home Assistant, legată la același broker.

## Ce apare în Home Assistant

| Device în HA | Entități |
|---|---|
| **House Master** (placa) | o `light` sau un `switch` pentru fiecare dispozitiv · un `binary_sensor` pentru fiecare senzor · un `binary_sensor` pentru fiecare zonă de încălzire · Cerere centrală · Pompă circulație · diagnostic: IP, Uptime, Semnal WiFi, Cipuri I2C OK · buton Restart |
| **un device pentru fiecare dispozitiv Modbus** (legat de House Master) | `climate` pentru termostate · `sensor` / `number` / `switch` / `binary_sensor` pentru registrele marcate „entitate separată” |

| Dispozitiv House Master | Entitate în HA |
|---|---|
| Dimmer | `light` cu luminozitate |
| Comutator („În HA apare ca: Lumină”) | `light` on/off |
| Comutator („În HA apare ca: Switch”) | `switch` |

- **Disponibilitate:** când placa pierde conexiunea MQTT, toate entitățile ei devin „indisponibile”. Mesajul `offline` e trimis automat de broker (LWT). Entitățile unui dispozitiv Modbus devin indisponibile și când dispozitivul nu răspunde pe bus.
- **Ștergere:** când ștergi un dispozitiv, un senzor sau o zonă din interfață, entitatea dispare și din HA.
- **Repornirea HA:** placa retrimite automat discovery-ul și stările când Home Assistant repornește.

Entitățile de lumini au ca atribute ieșirea și intrările fizice (de ex. `output: AO1`, `inputs: [X23, X24]`), ca să știi din HA ce e legat unde.

## Topicuri

Prefixul implicit e `housemaster`. Se schimbă din tabul MQTT.

| Topic | Direcție | Conținut |
|---|---|---|
| `housemaster/status` | placă → | `online` / `offline` |
| `housemaster/<id>/state` | placă → | lumini: `{"state":"ON","brightness":0-255,"color_mode":"brightness"}`; switch și senzori: `ON` / `OFF` |
| `housemaster/<id>/set` | → placă | lumini: JSON ca mai sus; switch: `ON` / `OFF` / `TOGGLE` |
| `housemaster/<id>/attr` | placă → | ieșirea și intrările dispozitivului |
| `housemaster/diag` | placă → | `{"ip":…,"up":…,"rssi":…,"chips":"8/8","heap":…}` la fiecare minut |
| `housemaster/cmd` | → placă | `restart` |
| `housemaster/mb/<dispozitiv>/state` | placă → | valorile registrelor, de ex. `{"onoff":1,"sp":24.8,"temp":22.4,"demand":1,"_action":"heating"}` |
| `housemaster/mb/<dispozitiv>/avail` | placă → | `online` / `offline` (răspunde sau nu pe bus) |
| `housemaster/mb/<dispozitiv>/<registru>/set` | → placă | valoarea nouă (după scalare, de ex. `22.5`), sau `ON` / `OFF` pentru biți |
| `housemaster/mb/<dispozitiv>/mode/set` | → placă | `heat` / `off` |
| `housemaster/zone/<zona>/state` | placă → | `ON` când zona încălzește |
| `housemaster/heat/demand` | placă → | `ON` când există cerere către centrală |
| `housemaster/heat/pump` | placă → | `ON` când pompa merge |

Discovery-ul se publică la `homeassistant/<tip>/<id-placă>/<obiect>/config`.

## Exemple de comenzi

```bash
# aprinde dimmer-ul "living" la 50%
mosquitto_pub -t housemaster/living/set -m '{"state":"ON","brightness":128}'

# comută releul "hol"
mosquitto_pub -t housemaster/hol/set -m TOGGLE

# setpoint 22,5 °C pe termostatul t_living
mosquitto_pub -t housemaster/mb/t_living/sp/set -m 22.5

# oprește termostatul t_birou
mosquitto_pub -t housemaster/mb/t_birou/mode/set -m off
```

În Home Assistant aceleași comenzi se dau normal, din entități (`light.turn_on`, `climate.set_temperature` etc.).
