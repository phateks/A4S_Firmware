# 07 – Hardware

Harta canalelor e fixă, definită în firmware (`src/hw_map.h`, `src/hal.cpp`). Interfața arată doar aceste canale și nu permite altele.

## Canale

| Canal | Ce e | Detalii |
|---|---|---|
| DI1–DI8 | intrări A4S | PCF8574 `0x22`, P0–P7, active pe 0 |
| DI9–DI12 | intrări A4S | PCF8574 `0x24`, P4–P7, active pe 0 |
| R1–R4 | relee A4S | PCF8574 `0x24`, P0–P3, active pe 0 |
| AO1–AO8 | ieșiri 0-10V | PCA9685 `0x40`, canalele 0–7 |
| PW1–PW8 | ieșiri PWM | PCA9685 `0x40`, canalele 8–15 ⚠️ |
| X1–X70 | intrări IOExtender | 5× MCP23017 (`0x20`, `0x21`, `0x23`, `0x25`, `0x26`), câte 14 pe cip |
| AI1–AI4 | intrări analogice | GPIO36, 39, 34, 35 (deocamdată doar afișate) |

⚠️ Că AO1–8 sunt canalele 0–7 confirmă forumul Kincony. Că PW1–8 sunt canalele 8–15 e dedus. Se verifică din tabul **Stare**: click pe PW1 și măsori ieșirea.

### Ordinea intrărilor pe IOExtender

Pe fiecare MCP23017, intrările urmează ordinea: GPB6, GPB5 … GPB0, apoi GPA0 … GPA6 (pinii 14…8, apoi 0…6). GPA7 și GPB7 nu sunt folosite, pentru că la reviziile noi de MCP23017 nu pot fi intrări.

| Cip | Intrări |
|---|---|
| `0x20` | X1–X14 |
| `0x21` | X15–X28 |
| `0x23` | X29–X42 |
| `0x25` | X43–X56 |
| `0x26` | X57–X70 |

## Magistrale și pini

| Funcție | Pini |
|---|---|
| I²C | SDA GPIO4, SCL GPIO16, 400 kHz |
| RS485 (Modbus) | TX GPIO32, RX GPIO33, direcție automată |
| Ethernet LAN8720 | MDC GPIO23, MDIO GPIO18, ceas GPIO17 (ieșire), PHY 0; RMII fix: TXD0 GPIO19, TX_EN GPIO21, TXD1 GPIO22, RXD0 GPIO25, RXD1 GPIO26, CRS_DV GPIO27 |
| Buton BOOT | GPIO0: ținut 10 s → modul de configurare |

## Temporizări

| Ce | Valoare |
|---|---|
| Citire intrări + logică | la fiecare 10 ms |
| Filtrare intrări | 30 ms (3 citiri identice) |
| Reîncercarea unui cip I²C lipsă | la fiecare 5 s |
| Citire Modbus | după șablon, implicit 1 s pe dispozitiv |
| Logica zonelor de încălzire | la fiecare 1 s |
| Salvarea stărilor (revenire după pană) | la 3 s după ultima schimbare |
| Frecvența PWM (PCA9685) | 1000 Hz implicit, reglabilă din Sistem (24–1500 Hz) |
