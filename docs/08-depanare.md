# 08 – Depanare

Cele mai multe probleme se văd în **log-ul serial** (`pio device monitor`, 115200) sau în tabul **Sistem → Hardware**.

## Rețea

| Problemă | Ce verifici |
|---|---|
| După salvarea rețelei nu se deschide pagina | Laptopul sau telefonul trebuie să revină la rețeaua de acasă. Închide tabul vechi (încă legat de AP) și deschide adresa nouă. |
| `housemaster.local` nu merge | Pe Android, browserele nu rezolvă `.local`. mDNS nu trece nici de la un VLAN la altul. Folosește IP-ul, din lista de clienți a routerului sau din log (`[net] online, IP …`). |
| Placa redeschide AP-ul | Nu are rețea de 60 s: parolă WiFi greșită, semnal slab sau cablu LAN deconectat. Se reconectează singură când rețeaua revine. |
| Comenzi din HA cu întârziere | Pe WiFi, firmware-ul dezactivează economisirea de energie. Dacă tot se simte întârzierea, LAN-ul e cea mai bună variantă. |

## MQTT

| Pastila arată | Cauză |
|---|---|
| dezactivat | MQTT nu e bifat „Activat” în tabul MQTT |
| fără rețea | placa nu are încă IP |
| deconectat | broker-ul refuză sau nu răspunde. În log: `rc=5` înseamnă utilizator/parolă greșite, `rc=-2` că broker-ul nu răspunde (IP/port greșit). |

Placa nu apare în HA, deși MQTT e conectat: verifică în HA că integrarea MQTT folosește același broker și că prefixul de discovery e `homeassistant`.

## Hardware

| Problemă | Ce verifici |
|---|---|
| „N cipuri lipsă” | Sistem → Hardware arată care cip. MCP23017 lipsă = IOExtender neconectat sau nealimentat. Intrările lui sunt considerate inactive, iar placa reîncearcă cipul la fiecare 5 s. |
| O intrare nu reacționează | Tabul Stare: apasă întrerupătorul și vezi dacă vreo celulă se aprinde. Dacă se aprinde alta decât credeai, folosește „Învață”. |
| Dimmer-ul nu aprinde la nivel mic | Crește „Ieșire minimă” (vezi [04 – Lumini și relee](04-lumini-si-relee.md#parametri)). |
| Lumina pornește singură după pană de curent | E bifat „Revine la ultima stare” și lumina era aprinsă. Debifează dacă nu vrei asta. |

## Modbus

| Mesaj / simptom | Cauză |
|---|---|
| Scanarea nu găsește nimic | viteză/format greșite, A/B inversate, dispozitive nealimentate |
| „fără răspuns” la Testează în șablon | **Adresa pentru test** nu e cea a dispozitivului (de ex. a rămas 1) |
| „CRC greșit” | zgomot pe linie sau viteză greșită. Verifică ecranarea și rezistența de terminare de 120 Ω la capetele bus-ului. |
| „adresă de registru inexistentă” | dispozitivul răspunde, dar registrul nu există. Verifică adresa în manual (fără offset-ul 40001) și funcția (03 vs 04). |
| „funcție nesuportată” | dispozitivul nu acceptă funcția aleasă. Încearcă 04 în loc de 03, sau bifează „scrie cu funcția 16”. |
| Dispozitivul apare „fără răspuns” intermitent | crește timeout-ul bus-ului la 300 ms sau intervalul de citire din șablon |
| Termostatul arată mereu Idle | șablonul nu are rolul „cere căldură” (vezi [cum îl găsești](05-modbus-si-incalzire.md#cum-găsești-un-registru-necunoscut)) |

În log, fiecare scriere Modbus apare ca `[mb] write <dispozitiv>.<registru> = <valoare> -> ok / <eroare>`.

## Actualizare din GitHub

| Mesaj | Cauză |
|---|---|
| „Niciun release găsit. Dacă repo-ul e privat…” | repo privat fără token, sau încă niciun tag `fw-v*` publicat |
| „GitHub refuză accesul (HTTP 401/403)” | token expirat, greșit, sau fără acces *Contents: Read-only* la repo |
| „GitHub nu răspunde” | placa nu are acces la internet (DNS, gateway, VLAN fără ieșire) |
| „Release-ul nu are fișierul de actualizare” | workflow-ul a eșuat la release. Vezi tabul Actions pe GitHub. |
| „SHA-256 diferit…” / „conexiune închisă” | descărcare coruptă sau întreruptă. Firmware-ul vechi rămâne, încearcă din nou. |

## Configurație

- **Salvarea e refuzată:** mesajul spune exact ce regulă nu e respectată (ieșire folosită de două ori, ID duplicat, dimmer pe releu…).
- **Backup înainte de modificări mari:** Sistem → Descarcă backup. Restaurarea păstrează parolele existente.
- **Resetare din fabrică:** șterge toată configurația și pornește din nou în modul AP.
