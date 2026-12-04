# 04 – Lumini și relee

Un **dispozitiv** leagă una sau mai multe intrări (întrerupătoare de perete) de **o singură ieșire** a plăcii. Logica rulează pe placă la fiecare 10 ms. Intrările sunt filtrate 30 ms împotriva zgomotului, deci reacția e practic instantanee, cu sau fără rețea.

Ieșirile disponibile sunt fixe:

| Ieșire | Ce e | Poate fi |
|---|---|---|
| R1–R4 | relee A4S | comutator |
| AO1–AO8 | 0-10V | comutator sau dimmer |
| PW1–PW8 | PWM | comutator sau dimmer |

Fiecare ieșire poate aparține unui singur dispozitiv. Ieșirile alese pentru încălzire (zone, centrală, pompă) nu mai pot fi folosite aici.

## Adăugarea unui dispozitiv

**Dispozitive → + Adaugă dispozitiv**, apoi:

1. **Nume:** cum apare în HA. **ID**-ul se completează singur din nume (a-z, 0-9, _). Din el se formează topicul MQTT, deci nu-l schimba după ce l-ai folosit în automatizări.
2. **Tip:** Comutator sau Dimmer.
3. **Ieșire:** lista arată doar ieșirile compatibile. Cele ocupate apar dezactivate, cu numele celui care le folosește.
4. **Intrări:** din lista „+ intrare” sau cu **Învață** (mai jos).
5. **OK**, apoi **Salvează pe placă**.

### Butonul „Învață”

![Învățarea unei intrări](img/06-invata.png)

Apeși **Învață**, butonul începe să clipească („apasă butonul…”), apoi apeși întrerupătorul de pe perete. Prima intrare care devine activă e adăugată în listă. Așa nu trebuie să știi pe ce borne ai legat fiecare fir.

## Comutator

![Editor comutator](img/05-editor-comutator.png)

| Tip întrerupător | Când îl alegi | Cum reacționează |
|---|---|---|
| **Buton cu revenire** | butoane (push) de perete | fiecare **apăsare** comută ieșirea; eliberarea nu face nimic |
| **Întrerupător clasic** | întrerupătoare normale, inclusiv „de scară” din mai multe locuri | fiecare **schimbare de poziție** comută ieșirea |
| **Urmărește intrarea** | senzori, contacte, termostate cu contact | ieșirea e ON cât timp **oricare** dintre intrări e activă |

- **Mai multe intrări:** același dispozitiv poate fi comandat din până la 8 locuri. La „buton” și „întrerupător clasic”, oricare dintre ele comută lumina.
- **La pornirea plăcii:** un întrerupător clasic rămas în poziția ON nu aprinde lumina. Placa citește poziția inițială și reacționează doar la schimbări.
- **În HA apare ca:** Lumină (`light`) sau Switch (`switch`). Diferența e doar în HA.

## Dimmer

![Editor dimmer](img/04-editor-dimmer.png)

### Cu două butoane (sus / jos)

Pui butoanele „sus” la **Butoane „sus”** și cele „jos” la **Butoane „jos”** (câte maximum 8, deci se poate comanda din mai multe locuri).

| Acțiune | Rezultat |
|---|---|
| Apăsare scurtă pe oricare buton | aprinde (la ultima luminozitate) / stinge |
| Apăsare lungă pe „sus” | crește luminozitatea cât timp ții apăsat; dacă lumina era stinsă, o aprinde de la minim și urcă |
| Apăsare lungă pe „jos” | scade luminozitatea cât timp ții apăsat; nu stinge niciodată, se oprește la nivelul minim; cu lumina stinsă nu face nimic |

### Cu un singur buton

Lași lista **Butoane „jos”** goală.

| Acțiune | Rezultat |
|---|---|
| Apăsare scurtă | aprinde / stinge |
| Apăsare lungă | lumina stinsă → se aprinde și urcă; la 100% → coboară; la minim → urcă; altfel merge în sens opus față de data trecută |

### Parametri

| Parametru | Implicit | Ce face |
|---|---|---|
| Pas dim | 5% | cât se schimbă luminozitatea la fiecare pas |
| Interval pas | 100 ms | cât durează între pași (5% la 100 ms ≈ 2 s de la 0 la 100%) |
| Apăsare lungă după | 400 ms | sub acest timp apăsarea e scurtă (aprinde/stinge), peste el începe dim-ul |
| Ieșire minimă | 0% | ce scoate ieșirea la luminozitate minimă (vezi mai jos) |
| Ieșire maximă | 100% | ce scoate ieșirea la 100% |
| Curbă (gamma) | 1 | 1 = liniar; peste 1 = mai multă finețe la luminozitate mică |

Ieșirea 0-10V a A4S **nu e liniară**: 50% PWM dă aproximativ 2,4–2,5 V. Multe drivere LED aprind abia de la un anumit prag. Reglajul practic:

1. Pornește dimmer-ul și coboară la minim.
2. Dacă LED-ul nu se aprinde sau pâlpâie, crește **Ieșire minimă** până se aprinde stabil.
3. Dacă la 100% driverul e deja la maxim mult mai devreme, scade **Ieșire maximă**.
4. Dacă la luminozitate mică pașii par prea mari, crește **gamma** la 1,5–2.

## Revenirea după pană de curent

Bifa **Revine la ultima stare după o pană de curent** e activă implicit. Starea (ON/OFF și luminozitatea) se salvează în memoria plăcii la 3 secunde după ultima schimbare. La pornire, dispozitivul revine exact unde era. Debifat, pornește stins.

## Senzori

![Tabul Senzori](img/07-senzori.png)

**Senzori → + Adaugă senzor**: nume, ID, intrare (sau **Învață**) și, opțional, **clasa HA** (door, window, garage_door, motion, occupancy…). În HA apare un `binary_sensor` care urmărește intrarea.

O intrare poate fi în același timp folosită de un dispozitiv și trimisă ca senzor. De exemplu, butonul unei lumini, ca să faci în HA și alte automatizări pe el.

## Reguli verificate la salvare

Placa refuză configurația și afișează motivul dacă:

- o ieșire e folosită de două dispozitive sau și de încălzire;
- un dimmer e pus pe releu;
- un ID se repetă sau conține alte caractere decât a-z, 0-9, _;
- aceeași intrare e și „sus” și „jos” la un dimmer;
- „Ieșire maximă” nu e mai mare decât „Ieșire minimă”.
