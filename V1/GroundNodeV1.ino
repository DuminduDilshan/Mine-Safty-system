// ============================================================
//  NODE 01 — Sensor Hub + LoRa Transmitter
//  Board  : ESP32-S3 DevKit-C
//  Sensors: MQ-4 (CH4), MQ-7 (CO), Water Level (Analog)
//  Output : Relay Siren (PIN 18) + LoRa SX1278 @ 433 MHz
// ============================================================

#include <SPI.h>
#include <LoRa.h>

// ── LoRa pins ─────────────────────────────────────────────────
#define LORA_NSS    10
#define LORA_RST    14
#define LORA_DIO0    9
#define LORA_MOSI   11
#define LORA_SCK    12
#define LORA_MISO   13
#define LORA_FREQ   433E6

// ── Sensor pins ───────────────────────────────────────────────
#define PIN_MQ4      4    // MQ-4  Methane / CH4  (Analog)
#define PIN_MQ7      5    // MQ-7  Carbon Monoxide (Analog)
#define PIN_WATER    6    // Water Level Sensor   (Analog)

// ── Actuator ──────────────────────────────────────────────────
#define PIN_SIREN   18    // Relay → Siren (Active HIGH = ON)

// ── Alert Thresholds (ADC 12-bit: 0–4095 on ESP32-S3) ────────
#define THRESHOLD_MQ4    2000   // ~Raw ADC; tune after calibration
#define THRESHOLD_MQ7    2200   // ~Raw ADC; tune after calibration
#define THRESHOLD_WATER  1500   // Above this = flood / high water

// ── Timing ────────────────────────────────────────────────────
#define SEND_INTERVAL_MS   3000   // Normal telemetry interval
#define ACK_TIMEOUT_MS     6000   // Wait for ACK from Node 02
#define SIREN_DURATION_MS 30000   // Auto-off after 30 s if no ACK

// ── LoRa Packet IDs ───────────────────────────────────────────
#define PKT_TELEMETRY  'T'
#define PKT_ALERT      'A'
#define PKT_ACK        'K'

// ── State ─────────────────────────────────────────────────────
bool   sirenActive       = false;
bool   waitingForAck     = false;
bool   ackReceived       = false;
unsigned long sirenStartMs   = 0;
unsigned long lastSendMs     = 0;
unsigned long alertSentMs    = 0;
uint8_t       packetSeq      = 0;

// ─────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println(F("\n[NODE-01] Booting..."));

  // Siren relay
  pinMode(PIN_SIREN, OUTPUT);
  digitalWrite(PIN_SIREN, LOW);

  // ADC resolution (ESP32-S3 supports 12-bit)
  analogReadResolution(12);

  // SPI for LoRa
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);
  LoRa.setPins(LORA_NSS, LORA_RST, LORA_DIO0);

  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println(F("[ERROR] LoRa init failed! Check wiring."));
    while (true) delay(1000);
  }

  LoRa.setSpreadingFactor(9);
  LoRa.setSignalBandwidth(125E3);
  LoRa.setCodingRate4(5);
  LoRa.setTxPower(17);
  Serial.println(F("[NODE-01] LoRa ready @ 433 MHz"));
  Serial.println(F("[NODE-01] System operational.\n"));
}

// ─────────────────────────────────────────────────────────────
void loop() {
  unsigned long now = millis();

  // 1. Read sensors
  int mq4   = analogRead(PIN_MQ4);
  int mq7   = analogRead(PIN_MQ7);
  int water = analogRead(PIN_WATER);

  // 2. Determine alert condition
  bool mq4Alert   = mq4   > THRESHOLD_MQ4;
  bool mq7Alert   = mq7   > THRESHOLD_MQ7;
  bool waterAlert = water > THRESHOLD_WATER;
  bool anyAlert   = mq4Alert || mq7Alert || waterAlert;

  // ── 3. Siren Logic ─────────────────────────────────────────
  if (anyAlert) {
    if (!sirenActive) {
      // Activate siren immediately (local response)
      activateSiren();
    }

    // Send ALERT packet if not already waiting for ACK
    if (!waitingForAck || (now - alertSentMs > ACK_TIMEOUT_MS)) {
      sendAlertPacket(mq4, mq7, water, mq4Alert, mq7Alert, waterAlert);
      waitingForAck = true;
      ackReceived   = false;
      alertSentMs   = now;
    }
  } else {
    // No alert — deactivate siren if it was running
    if (sirenActive) {
      deactivateSiren();
    }
    waitingForAck = false;
  }

  // Auto-off siren after SIREN_DURATION_MS if no ACK received
  if (sirenActive && !ackReceived && (now - sirenStartMs > SIREN_DURATION_MS)) {
    Serial.println(F("[WARN] Siren auto-off (ACK timeout)"));
    deactivateSiren();
  }

  // ── 4. Check for incoming ACK ──────────────────────────────
  checkIncomingLoRa();

  // ── 5. Periodic telemetry (normal mode) ───────────────────
  if (!anyAlert && (now - lastSendMs >= SEND_INTERVAL_MS)) {
    sendTelemetryPacket(mq4, mq7, water);
    lastSendMs = now;
  }

  // ── Debug print ───────────────────────────────────────────
  Serial.printf("[NODE-01] MQ4=%4d%s  MQ7=%4d%s  WATER=%4d%s\n",
    mq4,   mq4Alert   ? "!" : " ",
    mq7,   mq7Alert   ? "!" : " ",
    water, waterAlert ? "!" : " ");

  delay(500);
}

// ─────────────────────────────────────────────────────────────
//  Send normal telemetry packet
//  Format:  T,<seq>,<mq4>,<mq7>,<water>
// ─────────────────────────────────────────────────────────────
void sendTelemetryPacket(int mq4, int mq7, int water) {
  String pkt = String(PKT_TELEMETRY) + "," +
               String(packetSeq++) + "," +
               String(mq4)  + "," +
               String(mq7)  + "," +
               String(water);

  LoRa.beginPacket();
  LoRa.print(pkt);
  LoRa.endPacket();
  Serial.println("[TX] Telemetry: " + pkt);
}

// ─────────────────────────────────────────────────────────────
//  Send ALERT packet
//  Format:  A,<seq>,<mq4>,<mq7>,<water>,<flags>
//  flags: bitmask  bit0=mq4  bit1=mq7  bit2=water
// ─────────────────────────────────────────────────────────────
void sendAlertPacket(int mq4, int mq7, int water,
                     bool f_mq4, bool f_mq7, bool f_water) {
  uint8_t flags = (f_mq4 ? 0x01 : 0) |
                  (f_mq7 ? 0x02 : 0) |
                  (f_water ? 0x04 : 0);

  String pkt = String(PKT_ALERT) + "," +
               String(packetSeq++) + "," +
               String(mq4)  + "," +
               String(mq7)  + "," +
               String(water) + "," +
               String(flags);

  LoRa.beginPacket();
  LoRa.print(pkt);
  LoRa.endPacket();
  Serial.println("[TX] ALERT: " + pkt);
}

// ─────────────────────────────────────────────────────────────
//  Check for incoming LoRa packet (ACK from Node 02)
// ─────────────────────────────────────────────────────────────
void checkIncomingLoRa() {
  int pktSize = LoRa.parsePacket();
  if (pktSize == 0) return;

  String incoming = "";
  while (LoRa.available()) {
    incoming += (char)LoRa.read();
  }
  Serial.println("[RX] Received: " + incoming);

  if (incoming.startsWith("K")) {      // ACK packet
    ackReceived   = true;
    waitingForAck = false;
    Serial.println(F("[NODE-01] ACK received from Node 02."));
    // Keep siren ON — it will auto-off after SIREN_DURATION_MS
    // or you can deactivate here if desired:
    // deactivateSiren();
  }
}

// ─────────────────────────────────────────────────────────────
void activateSiren() {
  digitalWrite(PIN_SIREN, HIGH);
  sirenActive  = true;
  sirenStartMs = millis();
  Serial.println(F("[SIREN] ON ─────────────────────────────"));
}

void deactivateSiren() {
  digitalWrite(PIN_SIREN, LOW);
  sirenActive = false;
  Serial.println(F("[SIREN] OFF ────────────────────────────"));
}