# 05 – Modbus și încălzire

Placa este **master Modbus RTU** pe portul RS485 al A4S (bornele A/B; intern UART2: TX GPIO32, RX GPIO33). Direcția pe RS485 se comută automat din circuitul plăcii. Pe același bus pot sta termostate, plăci de relee, contoare: orice dispozitiv Modbus RTU cu adresă unică.

Fluxul de lucru:

1. **Scanezi** bus-ul ca să vezi ce adrese răspund.
2. **Citești** registrele cu manualul dispozitivului în față, ca să le identifici.
3. Descrii modelul într-un **șablon**: ce registru e temperatura, ce registru e setpoint-ul…
4. **Adaugi** fiecare dispozitiv de pe bus: adresă + șablon.
5. Opțional, legi termostatele în **zone de încălzire**.

---

## 1. Setările bus-ului

**Modbus → Dispozitive pe bus & zone → Bus RS485**

| Setare | Implicit | Note |
|---|---|---|
| Viteză | 9600 | trebuie să fie aceeași pe toate dispozitivele |
| Format | 8N1 | 8E1, 8O1, 8N2 după manual |
| Timeout răspuns | 200 ms | cât așteaptă placa un răspuns; 100–300 ms e potrivit la 9600 |

## 2. Scanare și citire manuală

![Scanare și citire manuală](img/09-modbus-scanare.png)

### Cine e pe bus?

Alegi viteza, formatul și intervalul de adrese, apoi **Scanează**. Placa întreabă pe rând fiecare adresă. Orice răspuns, inclusiv o eroare de tip „registru inexistent”, înseamnă că acolo e un dispozitiv. Coloana „Configurat ca” arată dacă adresa e deja adăugată. Pentru adresele noi ai butonul **Adaugă pe bus**.

Dacă nu răspunde nimic: verifică viteza și formatul (încearcă și 4800 / 19200, 8E1), firele A/B (inversează-le) și alimentarea dispozitivelor.

### Citire manuală

Adresă + funcție + registrul de start + câte registre (maximum 64), apoi **Citește**. Fiecare registru apare în mai multe forme, ca să-l recunoști în manual:

| Coloană | Ce arată |
|---|---|
| Hex | valoarea brută |
| U16 / S16 | fără semn / cu semn |
| ×0.1 | utilă pentru temperaturi trimise ×10 (225 = 22,5 °C) |
| Biți | fiecare bit, pentru registrele de stare |

- **Repetă la 1 s** recitește continuu și aprinde valorile care s-au schimbat față de citirea anterioară.
- Linia **TX / RX** de jos arată cadrele trimise și primite, în hex, ca să le compari cu exemplele din manual.
- **+ în șablon** adaugă registrul direct în șablonul selectat.

### Scriere manuală

Funcția 06 (un registru), 16 (două registre) sau 05 (coil), registrul și valoarea **brută**. Placa cere confirmare înainte de fiecare scriere.

### Cum găsești un registru necunoscut

Exemplu real: registrul care arată că termostatul încălzește.

1. Citire manuală la adresa termostatului, funcția 03, de la `0x0000`, 16–32 de registre.
2. Pune setpoint-ul **sub** temperatura camerei (pictograma de încălzire dispare de pe afișaj) → **Citește** → captură.
3. Pune setpoint-ul **peste** temperatura camerei (pictograma apare) → **Citește** → captură.
4. Compară. Ignoră setpoint-ul și temperatura. Registrul care trece din 0 în 1 odată cu pictograma e cel căutat. La termostatele din casă e `0x0008`.
5. Repetă de 2–3 ori ca să fii sigur, apoi **+ în șablon**.

Dacă la funcția 03 nu se schimbă nimic, încearcă și funcția 04.

## 3. Șabloane

![Editorul de șabloane](img/08-modbus-sabloane.png)

Un **șablon** descrie un **model** de dispozitiv. Îl creezi o dată și îl folosești pentru oricâte dispozitive de același model.

- **+ Șablon nou**, sau **Importă JSON** pentru un șablon gata făcut. Pentru termostatele din casă: `templates/termostat-pardoseala.json`.
- **e termostat:** din registrele cu rol se construiește o entitate `climate` în HA.
- **Citire la:** cât de des se citesc registrele (implicit 1 s).
- **Adresă pentru test:** adresa la care merg butoanele **Testează** / **Scrie…** / **Citește tot**.
- **citește registrele vecine într-o singură cerere:** registrele cu adrese consecutive se citesc împreună, ceea ce e mai rapid. Debifează dacă dispozitivul nu acceptă citiri de mai multe registre.
- **valori 32 biți în ordinea CDAB:** pentru dispozitivele care trimit întâi cuvântul de jos.
- **scrie cu funcția 16:** pentru dispozitivele care nu acceptă funcția 06.

### Câmpurile unui registru

| Câmp | Ce pui |
|---|---|
| Nume / ID | numele afișat; ID-ul intră în topicurile MQTT |
| Funcție | 01 coil, 02 discrete input, 03 holding register, 04 input register (din manual) |
| Adresă | în hex (`0x0004`) sau zecimal; adresa din protocol, de obicei **fără** offset-ul 40001 |
| Tip | U16, S16, U32, S32, float32, sau **bit** (un singur bit dintr-un registru: alegi bitul 0–15) |
| Scală | valoare = brut × scală; 0.1 pentru temperaturi trimise ×10 |
| Unitate | °C, %, kWh… |
| Acces | doar citire / citire + scriere (funcțiile 02 și 04 sunt mereu doar citire) |
| Minim / Maxim | limitele pentru scriere (de ex. setpoint 15–35) |
| Rol | ce înseamnă registrul (tabelul de mai jos) |

### Roluri

| Rol | Folosit pentru |
|---|---|
| entitate separată în HA | apare singur în HA: `sensor`, `number`, `switch` sau `binary_sensor`, după tip și acces |
| doar afișat | citit și afișat în interfață, nu se trimite în HA |
| termostat: pornit/oprit | modul heat/off al entității climate |
| termostat: setpoint | temperatura dorită (trebuie să fie citire + scriere) |
| termostat: temp. cameră | temperatura curentă |
| termostat: umiditate | umiditatea afișată la climate |
| cere căldură / releu intern | dacă termostatul încălzește acum; dă starea Heating / Idle în HA și comandă centrala în zonele „termostatul decide” |

Fiecare rol de termostat poate apărea o singură dată în șablon. Un termostat are nevoie de cel puțin **temp. cameră** și **setpoint**. Jos, secțiunea **Ce apare în Home Assistant** arată exact entitățile care vor fi create.

### Termostatele din casă

| Registru | Tip | Rol |
|---|---|---|
| `0x0000` | bit 0, RW | pornit/oprit |
| `0x0004` | U16 ×0.1 °C, RW, 15–35 | setpoint |
| `0x0006` | U16 ×0.1 °C | temp. cameră |
| `0x0008` | bit 0 | cere căldură / releu intern |

Bus: 9600 8N1. Șablonul complet: `templates/termostat-pardoseala.json`.

## 4. Dispozitive pe bus

**+ Adaugă dispozitiv** (sau **Adaugă pe bus** din rezultatele scanării): nume, ID, adresa Modbus (1–247) și șablonul.

Fiecare card arată valorile citite live. Valorile care se pot scrie sunt subliniate: click pe ele ca să trimiți o valoare nouă. Pastila **#adresă** devine roșie, cu „fără răspuns”, după 3 cicluri de citire fără răspuns.

În Home Assistant, fiecare dispozitiv Modbus apare ca **device separat**, legat de „House Master”, cu entitățile din șablon. Când dispozitivul nu răspunde, entitățile lui devin „indisponibile”.

## 5. Zone de încălzire

![Editorul unei zone](img/11-modbus-zona.png)

O zonă leagă un termostat de circuitul lui de încălzire. Sunt două moduri, alese pe fiecare zonă:

| | Termostatul decide | Placa decide |
|---|---|---|
| Cine comandă capul termic | releul intern al termostatului | placa, printr-un releu A4S sau un releu Modbus |
| Ce citește placa | registrul „cere căldură” | temperatura camerei și setpoint-ul |
| Ce face placa | comandă centrala și pompa | pornește circuitul la temperatură ≤ setpoint − histerezis și îl oprește când ajunge la setpoint; comandă și centrala și pompa |
| Cablaj | capul termic legat la termostat | capul termic legat la releul plăcii |
| Necesită | rolul „cere căldură” în șablon | o ieșire liberă (A4S sau Modbus) |

- **Histerezis** (doar la „placa decide”, implicit 0,3 °C): cât trebuie să scadă temperatura sub setpoint ca să pornească încălzirea.
- **Dacă termostatul nu răspunde:** zona se oprește, sau încălzește un procent fix din fiecare interval de 10 minute (20 / 30 / 50%), ca protecție la îngheț.
- **Termostat oprit (off):** zona nu încălzește, în ambele moduri.
- Logica rulează **local, la fiecare secundă**. Ieșirea Modbus a unei zone e retrimisă la fiecare minut, ca să se refacă singură dacă placa de relee a fost repornită.

### Centrală și pompă

| Setare | Ce face |
|---|---|
| Cerere centrală | releu A4S închis cât timp **cel puțin o zonă** încălzește. Se leagă la contactul de termostat de ambient (TA) al centralei. |
| Pompă circulație | releu A4S pornit cât timp o zonă încălzește… |
| Pompa mai merge după ultima zonă | …și încă atâtea secunde după ce s-a oprit ultima zonă (implicit 60 s) |

Ieșirile alese aici și la zone sunt rezervate pentru încălzire și nu mai pot fi folosite pentru lumini. În tabul **Stare** apar cu numele lor („Zonă Birou”, „Cerere centrală”).

### Starea Heating / Idle în Home Assistant

Entitatea `climate` a unui termostat arată acțiunea după această ordine:

1. **Off**, dacă termostatul e oprit.
2. Starea **zonei** din care face parte.
3. Registrul **„cere căldură”** din șablon.
4. O **estimare**: heating când camera e cu 0,2 °C sub setpoint, idle când o depășește cu 0,1 °C. E aceeași regulă ca în vechea configurație ESPHome.
