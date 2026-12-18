# 🐠 Mini Acquario AMOLED — LilyGO T-Display S3 (536×240)

Un mini-acquario interattivo ad alte prestazioni scritto in C++ per **ESP32-S3** e ottimizzato per lo schermo **AMOLED QSPI `RM67162` da 1.91" (`536×240`)** del **LilyGO T-Display S3 AMOLED (versione senza touch)**.

Il progetto utilizza un framebuffer a 16-bit allocato in **PSRAM** inviato tramite **Quad-SPI DMA** nativo (senza librerie grafiche esterne) e integra un'interfaccia web **Live View** che simula il touchscreen direttamente dal browser dello smartphone.

![Anteprima Mini Acquario AMOLED](images/preview.jpg)

---

## ✨ Funzionalità principali

* **Ecosistema vivo e autonomo:**
  * **2 Pesci principali** con intelligenza di ricerca del cibo (prenotazione delle briciole per evitare affollamenti), crescita progressiva e gestione della fame.
  * **Riproduzione ed ereditarietà:** Quando entrambi i pesci adulti raggiungono la taglia matura e sono ben nutriti, nasce un **piccolo avannotto** che eredita i colori da entrambi i genitori.
  * **Polpo verde smeraldo** con 6 tentacoli articolati che nuota a impulsi.
  * **Medusa neon** con cupola pulsante e filamenti fluttuanti.
  * **Granchietto** che pattuglia il fondale sabbioso agitando le chele.
  * **Alghe che crescono sul vetro** nel tempo e bollicine d'aria.
* **Touch Virtuale & Live Mirroring via Web (`HTML5 Canvas`):**
  * Riproduzione sincronizzata in tempo reale dell'acquario direttamente sul browser del telefono/PC.
  * **Tocco singolo** sul Canvas web per far cadere il mangime alle coordinate esatte.
  * **Strisciata col dito** sul Canvas web per pulire le macchie di alga dal vetro.
  * Controlli rapidi per **Bollicine**, **Luce Giorno/Notte** (regola la luminosità dell'AMOLED e rallenta l'attività dei pesci), **Autofeed ON/OFF**, **Live View ON/OFF** e **Reset Vasca** con generazione di nuovi colori casuali.
* **Persistenza & Manutenzione:**
  * Salvataggio automatico dei progressi (taglia, bocconi, colori, nascita del piccolo) nella memoria Flash interna (`Preferences` / NVS).
  * Indicatore batteria LiPo integrato (lettura tensione su `GPIO 4`) e mini-barra della fame discreta a scomparsa (anti burn-in).
  * Aggiornamenti firmware **OTA (Over-The-Air)** tramite Arduino IDE.

---

## 🛠️ Hardware e Pinout (`RM67162` QSPI senza Touch)

Questa configurazione è specifica per la variante **LilyGO T-Display S3 AMOLED 1.91" senza touch**, in cui l'abilitazione dell'alimentazione del pannello passa dal pin `GPIO 38`.

| Funzione | Pin ESP32-S3 | Note |
| :--- | :---: | :--- |
| **TFT_QSPI_CS** | `GPIO 6` | Chip Select QSPI |
| **TFT_QSPI_SCK** | `GPIO 47` | Clock QSPI (40 MHz) |
| **TFT_QSPI_D0** | `GPIO 18` | Linea dati 0 / Comandi |
| **TFT_QSPI_D1** | `GPIO 7` | Linea dati 1 |
| **TFT_QSPI_D2** | `GPIO 48` | Linea dati 2 |
| **TFT_QSPI_D3** | `GPIO 5` | Linea dati 3 |
| **TFT_QSPI_RST** | `GPIO 17` | Reset hardware display |
| **PIN_LED (Power)** | `GPIO 38` | Abilitazione alimentazione AMOLED (`HIGH`) |
| **Tasto 1 (BOOT)** | `GPIO 0` | Lancia mangime |
| **Tasto 2 (User)** | `GPIO 21` | Lancia bollicine e fa giocare i pesci |
| **Batteria LiPo** | `GPIO 4` | Lettura analogica partitore tensione |

---

## ⚙️ Configurazione Arduino IDE

Il progetto **non richiede librerie grafiche esterne**: utilizza esclusivamente il core ufficiale **ESP32 for Arduino (v3.x)** e i driver hardware `spi_master.h`.

### Impostazioni nel menu `Strumenti`
* **Board:** `ESP32S3 Dev Module`
* **USB CDC On Boot:** `Enabled`
* **Flash Size:** `16MB (128Mb)`
* **Partition Scheme:** `16M Flash (3MB APP/9.9MB FATFS)`
* **PSRAM:** `OPI PSRAM` *(obbligatorio per l'allocazione del framebuffer `536×240`)*

### Profilo automatico (`sketch.yaml`)
Se utilizzi **Arduino IDE 2.x**, includi il file `sketch.yaml` nella cartella dello sketch per configurare automaticamente la scheda all'apertura:

```yaml
default_profile: tdisplay_amoled
profiles:
  tdisplay_amoled:
    fqbn: esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,PSRAM=opi,UploadSpeed=921600
    platforms:
      - platform: esp32:esp32 (3.3.12)
```

---

## 🚀 Avvio rapido

1. Clona o scarica il repository.
2. Apri il file `.ino` e imposta le tue credenziali di rete e l'indirizzo IP statico desiderato nella sezione `CONFIGURAZIONE RETE & IP STATICO`:
   ```cpp
   const char* ssid     = "IL_TUO_WIFI";
   const char* password = "LA_TUA_PASSWORD";
   ArduinoOTA.setHostname("VCORP-MINI-TANK");
   ArduinoOTA.setPassword("LA_TUA_OTA_PASSWORD");
   IPAddress local_IP(192, 168, 1, 20);
   ```
3. Carica lo sketch sulla scheda via USB-C (i successivi aggiornamenti potranno essere caricati direttamente via **OTA** selezionando l'IP di rete).
4. Apri il browser sullo smartphone all'indirizzo (dipende dalla tua rete)**`http://192.168.1.20`** per interagire con l'acquario.

---

## 📄 Licenza

Progetto rilasciato a scopo hobbistico e didattico. Sentiti libero di modificarlo, condividerlo e adattarlo ai tuoi progetti!!!
