# Guida Operativa per la Dimostrazione del Testbed muON-DTN

Questa guida illustra la procedura operativa passo-passo per eseguire le due dimostrazioni in-vivo del testbed.

---

## Panoramica dei Dispositivi e Parametri

- **Nodo A (Sensore & Attuatore):** Adafruit Feather M0 LoRa (SAMD21 + SX1276)
  - EID Primario: `ipn:268500002.1` | EID Attuatore LED (Pin 13): `ipn:268500002.2`
  - Canale RF di ascolto: `868.10 MHz`, SF8, BW 125 kHz
- **Nodo B (Gateway Relay con Display):** Adafruit Feather M0 LoRa (SAMD21 + SX1276 + SSD1306 OLED)
  - EID Primario: `ipn:268500003.1` | EID Display OLED: `ipn:268500003.10`
  - Canale RF di ascolto: `868.10 MHz`, SF8, BW 125 kHz
  - Connessione verso Linux IONe: UARTCL-COBS a 115200 baud
- **SuperGateway:** Waveshare ESP32-S3-LR1121-HF
  - EID Primario: `ipn:268500004.1`
  - Wi-Fi: Rete `GGG`, IP acquisito `10.1.73.57`
  - Canale RF di ascolto: `868.30 MHz`, SF9, BW 250 kHz
  - Inoltro verso IPNSIG Bundle Board: TCPCLv3 (`158.174.147.110:4557`)
  - Canale di comando reverse da Linux: UDPCL (porta 4556)
- **Macchina Linux IONe:** `zeraxa` (`ssh -p 64246 alberto@zeraxa`)
  - EID Primario: `ipn:268500001.1` | EID Sorgente Comandi: `ipn:268500001.2`

---

## Dimostrazione 1: Esperimento del Paper (Nodo A -> Nodo B -> Linux IONe & Testo su OLED)

### 1. Avvio di IONe su Linux
Collegarsi alla macchina `zeraxa`:
```bash
ssh -p 64246 alberto@zeraxa
```
Se il Nodo B è collegato via USB alla macchina Linux (es. su `/dev/ttyACM0`):
```bash
~/demo_testbed_ione/exp1_paper/start_exp1.sh /dev/ttyACM0
```
Se il Nodo B è collegato alla macchina Windows su COM7, IONe può essere eseguito via bridge di rete avviando:
```bash
~/demo_testbed_ione/exp1_paper/start_exp1.sh /tmp/ttyNodeB
```

### 2. Invio Telemetria dal Nodo A verso il Nodo B
Sul monitor seriale del Nodo A (115200 baud):
- Premere il tasto **`'L'`**:
  Il Nodo A campiona il sensore BME280 e invia il bundle verso `ipn:268500003.1` sul canale RF ortogonale a 868.10 MHz (SF8).
- Il Nodo B riceve il segmento LoRa, emette l'ACK e inoltra il bundle su UARTCL-COBS al demone `uartcobscli` su Linux.

### 3. Invio Messaggio di Testo per lo Schermo OLED del Nodo B
Dalla macchina Linux `zeraxa`, inviare una stringa verso l'endpoint display del Nodo B:
```bash
~/demo_testbed_ione/send_oled_msg_node_b.sh "Hello Node B OLED!"
```
Il bundle viene inoltrato da IONe attraverso `uartcobsclo` verso il Nodo B. Il Nodo B lo consegna al servizio 10 e il testo compare istantaneamente sul display OLED.

---

## Dimostrazione 2: Esperimento SuperGateway (Nodo A -> SuperGateway -> IPNSIG & Comando LED)

### 1. Avvio di IONe su Linux per SuperGateway
Dalla macchina Linux `zeraxa`:
```bash
~/demo_testbed_ione/exp2_supergateway/start_exp2.sh 10.1.73.57
```

### 2. Invio Telemetria Sensore verso la Bundle Board IPNSIG
Sul Nodo A:
- **Premere il pulsante fisico sul Pin 5** oppure inviare il carattere **`'T'`** da console seriale.
- Il Nodo A genera la telemetria formattata:
  ```json
  {"ts":<timestamp>,"temp":<temperatura>,"press":<pressione>,"humid":<umidità>,"loc":"muON-DTN Edge"}
  ```
- La tabella di modulazione del Nodo A rileva la destinazione `ipn:268484800.6` e commuta istantaneamente il modem SX1276 su **868.30 MHz, SF9, BW 250 kHz**.
- Il SuperGateway riceve il bundle sul modem LR1121, emette il Block-ACK con backoff (150-200 ms), armonizza il timestamp locale e inoltra il bundle via TCPCLv3 direttamente alla IPNSIG Bundle Board (`158.174.147.110:4557`).
- È possibile verificare in tempo reale l'arrivo del bundle sulla pagina pubblica della Bundle Board:
  `http://158.174.147.110:3000` (selezionando il nodo `268484800.6`).

### 3. Controllo Remoto del LED sul Nodo A (Downlink Actuation)
Dalla macchina Linux `zeraxa`:
```bash
~/demo_testbed_ione/exp2_supergateway/toggle_led_node_a.sh
```
- IONe impacchetta un bundle con comando di attuazione destinato a `ipn:268500002.2` e lo spedisce via UDPCL al SuperGateway (`10.1.73.57:4556`).
- Il SuperGateway consulta la propria tabella di modulazione per il Nodo A (`268500002`), riconfigura il modem LR1121 a **868.10 MHz, SF8, BW 125 kHz** e trasmette il pacchetto via LoRaCL.
- Il Nodo A riceve il pacchetto, riassembla il bundle e lo consegna all'endpoint locale `Service 2` (`LedActuatorPlugin`).
- Il LED su **Pin 13** commuta di stato e sulla console seriale appare:
  ```
  [LedActuator] LED toggled: state=HIGH (toggle count: 1)
  ```
  Un successivo invio commuta nuovamente:
  ```
  [LedActuator] LED toggled: state=LOW (toggle count: 2)
  ```

---

## 4. Comandi di Diagnostica Rapida

- **Stato dei processi IONe:**
  ```bash
  ssh -p 64246 alberto@zeraxa "tail -n 20 ~/demo_testbed_ione/exp2_supergateway/ion.log"
  ```
- **Stato Outducts IONe:**
  ```bash
  ssh -p 64246 alberto@zeraxa "echo 'l outduct' | bpadmin"
  ```
- **Arresto di tutte le istanze IONe:**
  ```bash
  ssh -p 64246 alberto@zeraxa "~/demo_testbed_ione/stop_ione.sh"
  ```
