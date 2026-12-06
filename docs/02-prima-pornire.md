# 02 – Prima pornire

## 1. Conectarea la AP-ul de configurare

La prima pornire (fără rețea configurată), placa pornește propriul punct de acces:

| | |
|---|---|
| Rețea | `HouseMaster-XXXX` (XXXX = ultimele caractere din MAC) |
| Parolă | `housemaster` |
| Adresă | `http://192.168.4.1` |

După conectare, telefonul sau laptopul deschide de obicei singur pagina (captive portal). Dacă nu, deschide manual `http://192.168.4.1`. Interfața pornește direct pe tabul **Rețea**, cu banner-ul „Mod configurare”.

![Modul de configurare – tabul Rețea](img/01-setup-retea.png)

## 2. Rețeaua

1. **Conexiune:** **WiFi** sau **LAN (Ethernet)**. LAN-ul folosește portul de rețea al A4S (LAN8720) și e varianta recomandată pentru placa din tablou: răspuns mai rapid, fără probleme de semnal. Cu LAN ales, WiFi-ul rămâne oprit și pornește doar pentru AP-ul de configurare, când e nevoie.
2. **Pentru WiFi:** apasă **Caută rețele**, alege rețeaua din listă și scrie parola.
3. **Adresare:** **DHCP** (automat) sau **IP fix** (IP, gateway, mască, DNS opțional). Poți lăsa DHCP și face o rezervare de IP în router.
4. **Nume în rețea:** implicit `housemaster`. Interfața va fi și la `http://housemaster.local`.
5. **Salvează rețeaua** → confirmă repornirea.

Placa repornește și intră în rețeaua ta. Laptopul sau telefonul trebuie să revină și el la rețeaua de acasă. Abia apoi deschizi `http://housemaster.local` sau IP-ul plăcii, pe care îl găsești în lista de clienți a routerului.

> Dacă pagina nu se deschide imediat după repornire, browserul încă e legat de vechea conexiune la AP. Închide tabul și deschide-l din nou, după ce dispozitivul e înapoi pe rețeaua de acasă.

## 3. MQTT (Home Assistant)

![Tabul MQTT](img/13-mqtt.png)

| Câmp | Ce pui |
|---|---|
| MQTT | Activat |
| Broker | IP-ul broker-ului MQTT (de ex. Mosquitto din HA) |
| Port | 1883 |
| Utilizator / Parolă | contul MQTT |
| Prefix topicuri | `housemaster` (lasă așa dacă ai o singură placă) |
| Prefix discovery HA | `homeassistant` (implicit în HA) |

După **Salvează MQTT**, pastila din colțul de sus devine „MQTT conectat”. În Home Assistant apare device-ul **House Master** cu entitățile de diagnostic (IP, uptime, semnal WiFi, cipuri I²C, buton Restart). Fiecare dispozitiv configurat ulterior apare automat.

Câmpurile de parolă rămân goale după salvare. „(setată)” lângă etichetă arată că parola există. Dacă lași câmpul gol la salvare, parola rămâne neschimbată.

## 4. Parola interfeței (opțional)

Tabul **Sistem → General → Parolă interfață**. Utilizatorul e `admin`. Se aplică după repornire. În modul AP de configurare interfața e mereu fără parolă: e protejată de parola rețelei WiFi a AP-ului.

## 5. Revenirea în modul AP

Placa redeschide AP-ul de configurare în trei situații:

| Situație | Ce se întâmplă |
|---|---|
| Nu are rețea 60 de secunde | Pornește AP-ul în paralel. La WiFi reîncearcă rețeaua la fiecare 2 minute, cât timp nimeni nu e conectat la AP. Când rețeaua revine și AP-ul nu mai are clienți, îl oprește singură. |
| Butonul **BOOT (IO0)** ținut apăsat 10 secunde | Repornește direct în modul de configurare. |
| **Sistem → Mod configurare (AP)** | La fel, din interfață. |

Configurația nu se pierde în niciun caz. Doar **Resetare din fabrică** o șterge.
