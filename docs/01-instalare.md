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

Ai trei variante:

1. **Direct de pe GitHub (cel mai simplu):** interfața plăcii → **Sistem → Actualizare firmware** → **Caută actualizare**. Dacă există un release mai nou, apare cu lista de modificări și butonul **Actualizează la x.y.z**.

   ![Actualizare din GitHub](img/15-actualizare-github.png)

   - Placa descarcă singură `house_master-x.y.z.bin` din release, prin HTTPS.
   - Verifică amprenta SHA-256 publicată de GitHub, scrie fișierul și repornește.
   - Dacă descărcarea se întrerupe sau amprenta nu se potrivește, rămâne firmware-ul vechi.
   - Luminile, intrările și încălzirea merg normal pe durata descărcării.
   - **Reinstalează** pune din nou ultimul release (de exemplu peste o versiune compilată local).

   Placa are nevoie de acces la internet. **Dacă repo-ul e privat**, vezi [mai jos](#repo-privat-token-github).
2. **Din PlatformIO:**
   ```bash
   pio run -e kc868_a4s_ota -t upload
   ```
   Trimite firmware-ul la `http://housemaster.local/update`. Dacă numele `.local` nu se rezolvă pe PC sau ai pus parolă pe interfață, modifică `upload_command` în `platformio.ini`: pune IP-ul plăcii și adaugă `-u admin:PAROLA`. Nu da commit cu parola în fișier.
3. **Din browser, manual:** **Sistem → Actualizare firmware → Încarcă manual un fișier .bin** → `house_master-x.y.z.bin` din release (nu cel `-factory`) sau `.pio/build/kc868_a4s/firmware.bin`. Placa repornește singură după încărcare.

Configurația (rețea, dispozitive, Modbus) se păstrează la actualizare. E salvată separat, în memoria plăcii.

## Release-uri (GitHub Actions)

`.github/workflows/firmware-release.yml` construiește firmware-ul pe GitHub la fiecare tag `fw-v*`:

```bash
git tag fw-v1.2.0
git push origin fw-v1.2.0
```

Workflow-ul:

1. Pune versiunea din tag în firmware (`FW_VERSION`). O vezi apoi în interfață și în Home Assistant.
2. Rulează testele pe PC, apoi compilează.
3. Creează release-ul **Firmware 1.2.0**, cu:
   - `house_master-1.2.0.bin`: fișierul de actualizare, pe care îl descarcă placa singură;
   - `house_master-1.2.0-factory.bin`: imaginea completă pentru o placă nouă, de scris la adresa `0x0`:
     `esptool --chip esp32 write-flash 0x0 house_master-1.2.0-factory.bin`;
   - `SHA256SUMS.txt`.
4. Textul release-ului conține mesajele commit-urilor de la tag-ul anterior (titlu + descriere), apoi instrucțiunile de instalare. Lista de modificări apare și în interfața plăcii, la „Ce e nou”.

Pentru un build de test fără release: **Actions → Firmware release → Run workflow**. Fișierele apar ca artifact.

### Repo privat: token GitHub

Repo-ul [`phateks/A4S_Firmware`](https://github.com/phateks/A4S_Firmware) e public, deci placa citește release-urile fără token, iar câmpul **Token GitHub** rămâne gol. Tokenul e necesar doar dacă repo-ul redevine privat: pentru un repo privat, GitHub răspunde la cererile fără autentificare ca și cum repo-ul nu ar exista. În cazul ăsta:

1. GitHub → **Settings → Developer settings → Personal access tokens → Fine-grained tokens → Generate new token**.
2. **Repository access:** *Only select repositories* → `A4S_Firmware`.
3. **Permissions → Repository permissions → Contents: Read-only**. Restul rămâne „No access”.
4. Copiază tokenul în interfața plăcii, la **Sistem → General → Token GitHub**, apoi **Salvează**.

Tokenul se păstrează doar pe placă. Nu apare în backup și nici în răspunsurile interfeței. Placa îl trimite doar către `api.github.com`, nu și către serverul de stocare spre care redirecționează GitHub. La un repo public, câmpul rămâne gol.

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
