# 01 – Instalare

## Ce îți trebuie

- **VS Code** cu extensia **PlatformIO**.
- Cablu USB pentru prima încărcare.
- Opțional: **Python** (îl folosește PlatformIO), **Git**.

Platforma e **pioarduino 55.03.35** (Arduino-ESP32 3.3.5). E fixată în `platformio.ini` pentru că versiunile mai noi cer o variantă de PlatformIO Core diferită de cea din extensia VS Code. Platforma, compilatorul și bibliotecile se descarcă singure la prima compilare (câteva sute de MB, 5–10 minute).

## Compilare

Din terminalul VS Code, în folderul proiectului:

```bash
pio run -e kc868_a4s
```

Dacă `pio` nu e recunoscut în PowerShell, folosește instalarea din extensie:

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e kc868_a4s
```

La fiecare compilare, `scripts/embed_web.py` comprimă `web/index.html` în `src/web_index.h`. Interfața ajunge astfel în firmware fără pași separați.

## Prima încărcare (USB)

```bash
pio run -e kc868_a4s -t upload
pio device monitor          # log serial, 115200
```

În log apar cipurile I²C găsite:

```
[sys] House Master 1.1.0
[hw] 0x22 PCF8574 intrări DI1-8         OK
[hw] 0x24 PCF8574 relee + DI9-12        OK
[hw] 0x40 PCA9685 AO/PWM                OK
[hw] 0x20 MCP23017 X1-14                OK
...
```

`LIPSĂ` la un MCP23017 înseamnă că IOExtender-ul nu e conectat sau alimentat. Placa merge și fără el: intrările lui sunt considerate inactive, iar placa reîncearcă cipul la fiecare 5 secunde.

## Actualizări ulterioare (prin rețea)

Ai două variante:

1. **Din PlatformIO:**
   ```bash
   pio run -e kc868_a4s_ota -t upload
   ```
   Trimite firmware-ul la `http://housemaster.local/update`. Dacă numele `.local` nu se rezolvă pe PC sau ai pus parolă pe interfață, modifică `upload_command` în `platformio.ini`: pune IP-ul plăcii și adaugă `-u admin:PAROLA`. Nu da commit cu parola în fișier.
2. **Din browser:** tabul **Sistem → Actualizare firmware**, alegi `.pio/build/kc868_a4s/firmware.bin`. Placa repornește singură după încărcare.

Configurația (rețea, dispozitive, Modbus) se păstrează la actualizare. E salvată separat, în memoria plăcii.

## Teste pe PC

Logica comutatoarelor și dimmerelor, validarea configurației și partea Modbus (cadre, CRC, decodare, zone) se pot testa fără placă. ArduinoJson e header-only: `git clone https://github.com/bblanchon/ArduinoJson`.

```bash
g++ -std=c++17 -I src -I <ArduinoJson>/src test/host/test_main.cpp \
    src/logic.cpp src/hw_map.cpp src/config_json.cpp src/mb_core.cpp -o hmtest
./hmtest
```

## Probleme la compilare

| Mesaj | Cauză și rezolvare |
|---|---|
| `IncompatiblePlatform … depends on PlatformIO Core >=6.2.0` | Linkul platformei nu e fixat. Folosește `platformio.ini` din repo (versiunea 55.03.35). |
| `MissingPackageManifestError` | Un pachet descărcat pe jumătate. Șterge din `%USERPROFILE%\.platformio\packages` folderele fără `package.json` (de obicei `framework-arduinoespressif32*`) și compilează din nou. |
| „Configuring project” blocat în VS Code | Dă Cancel pe notificare și compilează din terminal, ca să nu ruleze două procese PlatformIO în paralel. |
