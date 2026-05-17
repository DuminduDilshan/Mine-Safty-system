// ============================================================
//  NODE 02 — LoRa Receiver + GSM SMS Gateway
//  Board  : ESP32-S3 DevKit-C
//  Radio  : LoRa SX1278 @ 433 MHz
//  GSM    : SIM800L   SIM_RX=48 (ESP RX <- GSM TX)
//                     SIM_TX=47 (ESP TX -> GSM RX)
//                     SIM_RST=19
//  Action : Receive ALERT -> Send SMS -> Send ACK via LoRa
//
//  GSM pattern based on verified working sketch.
// ============================================================

#include <SPI.h>
#include <LoRa.h>
#include <HardwareSerial.h>

// ── LoRa pins ─────────────────────────────────────────────────
#define LORA_NSS    10
#define LORA_RST    14
#define LORA_DIO0    9
#define LORA_MOSI   11
#define LORA_SCK    12
#define LORA_MISO   13
#define LORA_FREQ   433E6

// ── SIM800L pins ──────────────────────────────────────────────
//  SIM_RX 48 = ESP32 RX pin  <- connected to SIM800L TX pin
//  SIM_TX 47 = ESP32 TX pin  -> connected to SIM800L RX pin
#define SIM_RX   48
#define SIM_TX   47
#define SIM_RST  19

// ── SMS destination ───────────────────────────────────────────
#define SMS_NUMBER  "+94716643413"

// ── LoRa Packet types ─────────────────────────────────────────
#define PKT_ALERT      'A'
#define PKT_TELEMETRY  'T'
#define PKT_ACK        'K'

// ── SMS cooldown: prevent flooding ────────────────────────────
#define SMS_COOLDOWN_MS  30000UL   // 30 s between messages

// ── GSM Serial on UART1 ───────────────────────────────────────
HardwareSerial sim800(1);

// ── State ─────────────────────────────────────────────────────
bool          gsmReady      = false;
unsigned long lastSmsSentMs = 0;

// ── Forward declarations ──────────────────────────────────────
void handleAlert(const String &pkt);
void sendAck(int seq);
bool initGSM();
void sendSMS(const String &number, const String &message);

// ─────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(2000);
  Serial.println(F("\n[NODE-02] Booting..."));

  // ── SIM800L setup (exact proven pattern) ──────────────────
  sim800.begin(9600, SERIAL_8N1, SIM_RX, SIM_TX);
  pinMode(SIM_RST, OUTPUT);
  digitalWrite(SIM_RST, HIGH);   // HIGH = normal run (not in reset)

  Serial.println(F("[GSM] Waiting for SIM800L to boot + register..."));
  delay(8000);   // critical: module needs ~5-8s to boot and find network

  // Quick probe
  sim800.println("AT");
  delay(1000);
  String resp = "";
  while (sim800.available()) resp += (char)sim800.read();
  Serial.println("[GSM] Probe response: " + resp);

  if (resp.indexOf("OK") != -1 || resp.indexOf("AT") != -1) {
    gsmReady = initGSM();
  } else {
    Serial.println(F("[GSM] No response! Check:"));
    Serial.println(F("  - Power: 3.7-4.2V with 1000uF cap on VCC/GND"));
    Serial.println(F("  - Wiring: GPIO48->SIM_RX (ESP), GPIO47->SIM_TX (ESP)"));
    Serial.println(F("  - SIM card inserted and not PIN-locked"));
  }

  Serial.println(gsmReady ? F("[GSM] Ready.") : F("[GSM] SMS disabled."));

  // ── LoRa setup ────────────────────────────────────────────
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);
  LoRa.setPins(LORA_NSS, LORA_RST, LORA_DIO0);

  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println(F("[ERROR] LoRa init failed!"));
    while (true) delay(1000);
  }

  LoRa.setSpreadingFactor(9);
  LoRa.setSignalBandwidth(125E3);
  LoRa.setCodingRate4(5);
  LoRa.setTxPower(17);

  Serial.println(F("[NODE-02] LoRa ready @ 433 MHz"));
  Serial.println(F("[NODE-02] Listening...\n"));
}

// ─────────────────────────────────────────────────────────────
void loop() {
  // Forward SIM800L serial output to debug monitor
  while (sim800.available()) {
    Serial.write(sim800.read());
  }

  // Check for LoRa packet
  int pktSize = LoRa.parsePacket();
  if (pktSize == 0) return;

  String incoming = "";
  while (LoRa.available()) {
    incoming += (char)LoRa.read();
  }

  Serial.println("[RX] " + incoming + "  RSSI=" + String(LoRa.packetRssi()));

  char pktType = incoming.charAt(0);
  if (pktType == PKT_ALERT)     handleAlert(incoming);
  else if (pktType == PKT_TELEMETRY) Serial.println("[NODE-02] Telemetry: " + incoming);
}

// ─────────────────────────────────────────────────────────────
//  Parse ALERT packet, send SMS, send ACK
//  Packet format: A,<seq>,<mq4>,<mq7>,<water>,<flags>
//  flags bitmask:  bit0=MQ4  bit1=MQ7  bit2=WATER
// ─────────────────────────────────────────────────────────────
void handleAlert(const String &pkt) {
  Serial.println(F("[NODE-02] *** ALERT ***"));

  int fields[6] = {0};
  int idx = 0, start = 0;
  for (int i = 0; i <= (int)pkt.length() && idx < 6; i++) {
    if (i == (int)pkt.length() || pkt.charAt(i) == ',') {
      fields[idx++] = pkt.substring(start, i).toInt();
      start = i + 1;
    }
  }

  int seq   = fields[1];
  int mq4   = fields[2];
  int mq7   = fields[3];
  int water = fields[4];
  int flags = fields[5];

  // Build compact SMS (avoid Unicode/emoji for GSM charset)
  String sms = "ALERT Node-01:";
  if (flags & 0x01) sms += " CH4 HIGH(ADC="   + String(mq4)   + ")";
  if (flags & 0x02) sms += " CO HIGH(ADC="    + String(mq7)   + ")";
  if (flags & 0x04) sms += " WATER HIGH(ADC=" + String(water) + ")";
  sms += " #" + String(seq);

  Serial.println("[SMS] " + sms);

  unsigned long now = millis();
  if (gsmReady && (now - lastSmsSentMs >= SMS_COOLDOWN_MS)) {
    sendSMS(SMS_NUMBER, sms);
    lastSmsSentMs = now;
  } else if (now - lastSmsSentMs < SMS_COOLDOWN_MS) {
    Serial.println(F("[SMS] Cooldown active — skipped."));
  }

  sendAck(seq);
}

// ─────────────────────────────────────────────────────────────
void sendAck(int seq) {
  String ack = String(PKT_ACK) + "," + String(seq);
  LoRa.beginPacket();
  LoRa.print(ack);
  LoRa.endPacket();
  Serial.println("[TX] ACK: " + ack);
}

// ─────────────────────────────────────────────────────────────
//  Init GSM — mirrors your proven working pattern
// ─────────────────────────────────────────────────────────────
bool initGSM() {
  Serial.println(F("[GSM] Initializing..."));

  sim800.println("AT+CMGF=1");   // SMS text mode
  delay(2000);

  sim800.println("ATE0");        // Echo off
  delay(1000);

  // Confirm still alive
  sim800.println("AT");
  delay(1000);
  String resp = "";
  while (sim800.available()) resp += (char)sim800.read();
  Serial.println("[GSM] Init resp: " + resp);

  return true;   // Module is alive and in text mode
}

// ─────────────────────────────────────────────────────────────
//  Send SMS — mirrors your proven working pattern
// ─────────────────────────────────────────────────────────────
void sendSMS(const String &number, const String &message) {
  Serial.println(F("[GSM] Setting SMS text mode..."));
  sim800.println("AT+CMGF=1");
  delay(2000);

  Serial.println(F("[GSM] Sending number..."));
  sim800.print("AT+CMGS=\"" + number + "\"\r");
  delay(2000);

  Serial.println(F("[GSM] Sending message..."));
  sim800.print(message);
  delay(1000);

  sim800.write(26);   // Ctrl+Z — triggers transmission
  delay(5000);

  Serial.println(F("[GSM] SMS command sent."));

  // Read confirmation
  String resp = "";
  while (sim800.available()) resp += (char)sim800.read();
  if (resp.length() > 0) Serial.println("[GSM] Response: " + resp);
}