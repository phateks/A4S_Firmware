# 03 – Interfața web

Interfața e servită direct de placă, la `http://housemaster.local` sau la IP-ul ei, și se actualizează live prin WebSocket. Sus sunt mereu vizibile:

- **pastila de rețea:** WiFi + semnal + IP / LAN / mod configurare;
- **pastila MQTT:** conectat / deconectat / dezactivat;
- **pastila hardware:** „hardware OK” sau câte cipuri I²C lipsesc;
- **live:** conexiunea interfeței cu placa.

Modificările la dispozitive, senzori și Modbus se adună local, iar jos apare bara **„Ai modificări nesalvate”**. Nimic nu se aplică pe placă până nu apeși **Salvează pe placă**. **Renunță** revine la ce e pe placă. Rețeaua, MQTT-ul și setările generale au butoane de salvare proprii.

---

## Stare

![Tabul Stare](img/02-stare.png)

- **Dispozitive:** câte un card pentru fiecare lumină sau releu configurat, cu comutator și, la dimmere, cu slider de luminozitate. Comenzile de aici merg exact ca din Home Assistant.
- **Intrări:** toate cele 82 de intrări, grupate pe cip:
  - **galben:** intrarea e activă acum;
  - **chenar albastru:** intrarea e folosită de un dispozitiv;
  - sub fiecare intrare scrie ce o folosește (dispozitiv, ▲/▼ pentru butoanele de dimmer, „HA:” pentru senzori).

  Apeși un întrerupător pe perete și vezi imediat care intrare e.
- **Ieșiri:** releele R1–R4, ieșirile 0-10V AO1–AO8, ieșirile PWM PW1–PW8. Bara galbenă de jos arată nivelul. Ieșirile **libere** se pot testa cu click: releul comută, la AO/PW scrii un procent. Ieșirile ocupate de încălzire apar cu numele zonei, „Cerere centrală” sau „Pompă”.
- **Intrări analogice:** AI1–AI4, valoarea brută a ADC-ului (0–4095) și tensiunea la pin. Deocamdată sunt doar afișate.

## Dispozitive

![Tabul Dispozitive](img/03-dispozitive.png)

Lista legăturilor intrare → ieșire. **Editează** deschide editorul, **✕** șterge. Cum se configurează fiecare tip e explicat în [04 – Lumini și relee](04-lumini-si-relee.md).

## Senzori

![Tabul Senzori](img/07-senzori.png)

Intrări trimise în Home Assistant ca `binary_sensor`, independent de lumini. Detalii în [04 – Lumini și relee](04-lumini-si-relee.md#senzori).

## Modbus

Trei sub-taburi: **Șabloane**, **Scanare & citire**, **Dispozitive pe bus & zone**. Explicate pe larg în [05 – Modbus și încălzire](05-modbus-si-incalzire.md).

![Modbus – dispozitive pe bus și zone](img/10-modbus-bus-zone.png)

## Rețea

![Tabul Rețea](img/12-retea.png)

WiFi sau LAN, DHCP sau IP fix, numele mDNS. Modificările se aplică după repornire, pe care interfața ți-o propune la salvare. Vezi [02 – Prima pornire](02-prima-pornire.md).

## MQTT

Broker, cont, prefixe. Se aplică imediat, fără repornire. Vezi [02 – Prima pornire](02-prima-pornire.md#3-mqtt-home-assistant) și [06 – Home Assistant și MQTT](06-home-assistant-mqtt.md).

## Sistem

![Tabul Sistem](img/14-sistem.png)

| Secțiune | Ce face |
|---|---|
| General | Numele plăcii (așa apare în HA), parola interfeței (utilizator `admin`), frecvența PWM a PCA9685 (implicit 1000 Hz), tokenul GitHub (doar pentru repo privat). |
| Hardware | Fiecare cip I²C cu adresa lui și starea OK / lipsă. Versiunea de firmware, ID-ul, MAC-ul, uptime-ul, memoria liberă. |
| Backup / restaurare | **Descarcă backup** salvează toată configurația ca JSON, fără parole. **Restaurează** încarcă un astfel de fișier; parolele existente se păstrează. |
| Actualizare firmware | Versiunea instalată și ultima de pe GitHub. **Caută actualizare** → **Actualizează la x.y.z** descarcă și instalează release-ul, cu verificare SHA-256 și lista de modificări. **Încarcă manual un fișier .bin** pentru un fișier de pe PC. Detalii în [01 – Instalare](01-instalare.md#actualizări-ulterioare-prin-rețea). |
| Repornire | Repornire simplă; **Mod configurare (AP)**; **Resetare din fabrică**, care șterge toată configurația. |
