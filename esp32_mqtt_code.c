/*****************
 * ESP32 DevKitV1 + BME680 + MQTT + VS1838 (IR) + LDR + Relés + RFID
 * - Envía datos de sensores vía MQTT cada 5s
 * - Control de luces y aire acondicionado
 * - Autenticación RFID para activar sistema
 *****************/

#include <Wire.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <Adafruit_Sensor.h>
#include "Adafruit_BME680.h"
#include <IRremote.h>
#include <SPI.h>
#include <MFRC522.h>

// Configuración WiFi
const char* ssid = "LABORATORIO-C";
const char* password = "";

// Configuración MQTT
const char* mqtt_server = "192.168.194.224"; // Cambia por tu broker local si usas Mosquitto
const int mqtt_port = 1883;
const char* mqtt_client_id = "ESP32_Domotica";

// Topics MQTT
const char* TOPIC_TEMP = "casa/sensores/temperatura";
const char* TOPIC_HUM = "casa/sensores/humedad";
const char* TOPIC_PRES = "casa/sensores/presion";
const char* TOPIC_GAS = "casa/sensores/gas";
const char* TOPIC_LDR = "casa/sensores/ldr";
const char* TOPIC_IR = "casa/sensores/ir_code";

const char* TOPIC_LUCES_CMD = "casa/control/luces";
const char* TOPIC_AIRE_CMD = "casa/control/aire";
const char* TOPIC_SISTEMA_CMD = "casa/control/sistema";

const char* TOPIC_LUCES_STATE = "casa/estado/luces";
const char* TOPIC_AIRE_STATE = "casa/estado/aire";
const char* TOPIC_SISTEMA_STATE = "casa/estado/sistema";

// Pines
#define BME680_SDA 21
#define BME680_SCL 22
#define IR_PIN 34
#define LDR_PIN 35
#define RELE_LUCES 18
#define RELE_AIRE 19
#define LED_SISTEMA 2
#define RFID_SS_PIN 5
#define RFID_RST_PIN 17

// Umbrales
#define TEMP_UMBRAL_ALTO 25.0  // °C - Temperatura para activar aire
#define LDR_UMBRAL_BAJO 500    // Valor LDR para activar luces (luz ambiente baja)
#define GAS_UMBRAL_MALO 50.0   // kΩ - Umbral calidad aire

// Objetos
WiFiClient espClient;
PubSubClient client(espClient);
Adafruit_BME680 bme;
IRrecv irrecv(IR_PIN);
decode_results ir_results;
MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);

// Variables de estado
bool sistemaActivo = false;
bool lucesEncendidas = false;
bool aireEncendido = false;
bool modoManual = false;

// Variables para control de tiempo
unsigned long lastSensorRead = 0;
unsigned long lastMqttReconnect = 0;
const unsigned long sensorInterval = 5000; // 5 segundos
const unsigned long mqttReconnectInterval = 5000;

// RFID autorizado (cambia por tu tarjeta)
byte rfidAutorizado[] = {0xFF, 0xFF, 0xFF, 0xFF}; // Pon aquí el UID de tu tarjeta

// Función para conectar WiFi
void setupWiFi() {
  delay(10);
  Serial.println();
  Serial.print("Conectando a WiFi: ");
  Serial.println(ssid);
  
  WiFi.begin(ssid, password);
  
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  
  Serial.println("");
  Serial.println("WiFi conectado!");
  Serial.print("Dirección IP: ");
  Serial.println(WiFi.localIP());
}

// Callback para mensajes MQTT recibidos
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String message;
  for (int i = 0; i < length; i++) {
    message += (char)payload[i];
  }
  
  Serial.print("Mensaje MQTT recibido [");
  Serial.print(topic);
  Serial.print("]: ");
  Serial.println(message);
  
  // Procesar comandos solo si el sistema está activo
  if (!sistemaActivo && strcmp(topic, TOPIC_SISTEMA_CMD) != 0) {
    Serial.println("Sistema inactivo - Comando ignorado");
    return;
  }
  
  // Control de luces
  if (strcmp(topic, TOPIC_LUCES_CMD) == 0) {
    modoManual = true;
    if (message == "1") {
      controlarLuces(true);
    } else {
      controlarLuces(false);
    }
  }
  
  // Control de aire acondicionado
  else if (strcmp(topic, TOPIC_AIRE_CMD) == 0) {
    modoManual = true;
    if (message == "1") {
      controlarAire(true);
    } else {
      controlarAire(false);
    }
  }
  
  // Control del sistema
  else if (strcmp(topic, TOPIC_SISTEMA_CMD) == 0) {
    if (message == "1") {
      activarSistema();
    } else {
      desactivarSistema();
    }
  }
}

// Función para reconectar MQTT
void reconnectMQTT() {
  if (millis() - lastMqttReconnect < mqttReconnectInterval) {
    return;
  }
  
  lastMqttReconnect = millis();
  
  if (client.connected()) return;
  
  Serial.print("Intentando conexión MQTT...");
  
  if (client.connect(mqtt_client_id)) {
    Serial.println(" conectado!");
    
    // Suscribirse a topics de control
    client.subscribe(TOPIC_LUCES_CMD);
    client.subscribe(TOPIC_AIRE_CMD);
    client.subscribe(TOPIC_SISTEMA_CMD);
    
    Serial.println("Suscrito a topics de control");
    
    // Publicar estado inicial
    publicarEstados();
    
  } else {
    Serial.print(" falló, rc=");
    Serial.print(client.state());
    Serial.println(" reintentando...");
  }
}

// Funciones de control de dispositivos
void controlarLuces(bool estado) {
  lucesEncendidas = estado;
  digitalWrite(RELE_LUCES, estado ? HIGH : LOW);
  client.publish(TOPIC_LUCES_STATE, estado ? "1" : "0");
  
  Serial.print("💡 Luces: ");
  Serial.println(estado ? "ENCENDIDAS" : "APAGADAS");
}

void controlarAire(bool estado) {
  aireEncendido = estado;
  digitalWrite(RELE_AIRE, estado ? HIGH : LOW);
  client.publish(TOPIC_AIRE_STATE, estado ? "1" : "0");
  
  Serial.print("❄️ Aire: ");
  Serial.println(estado ? "ENCENDIDO" : "APAGADO");
}

void activarSistema() {
  sistemaActivo = true;
  digitalWrite(LED_SISTEMA, HIGH);
  client.publish(TOPIC_SISTEMA_STATE, "1");
  Serial.println("🏠 Sistema ACTIVADO");
  modoManual = false; // Volver a modo automático
}

void desactivarSistema() {
  sistemaActivo = false;
  digitalWrite(LED_SISTEMA, LOW);
  
  // Apagar todos los dispositivos
  controlarLuces(false);
  controlarAire(false);
  
  client.publish(TOPIC_SISTEMA_STATE, "0");
  Serial.println("🏠 Sistema DESACTIVADO");
}

void publicarEstados() {
  client.publish(TOPIC_LUCES_STATE, lucesEncendidas ? "1" : "0");
  client.publish(TOPIC_AIRE_STATE, aireEncendido ? "1" : "0");
  client.publish(TOPIC_SISTEMA_STATE, sistemaActivo ? "1" : "0");
}

// Leer sensores y aplicar lógica automática
void leerSensores() {
  if (millis() - lastSensorRead < sensorInterval) {
    return;
  }
  
  lastSensorRead = millis();
  
  // Leer BME680
  if (!bme.performReading()) {
    Serial.println("Error leyendo BME680");
    return;
  }
  
  float temp = bme.temperature;
  float hum = bme.humidity;
  float pres = bme.pressure / 100.0; // hPa
  float gas = bme.gas_resistance / 1000.0; // kΩ
  
  // Leer LDR (sensor de luz)
  int ldr = analogRead(LDR_PIN);
  
  // Publicar datos vía MQTT
  client.publish(TOPIC_TEMP, String(temp, 1).c_str());
  client.publish(TOPIC_HUM, String(hum, 1).c_str());
  client.publish(TOPIC_PRES, String(pres, 1).c_str());
  client.publish(TOPIC_GAS, String(gas, 1).c_str());
  client.publish(TOPIC_LDR, String(ldr).c_str());
  
  // Debug en Serial
  Serial.println("📊 === LECTURAS ===");
  Serial.printf("🌡️ Temp: %.1f°C\n", temp);
  Serial.printf("💧 Hum: %.1f%%\n", hum);
  Serial.printf("📊 Pres: %.1fhPa\n", pres);
  Serial.printf("💨 Gas: %.1fkΩ\n", gas);
  Serial.printf("☀️ LDR: %d\n", ldr);
  Serial.println("==================");
  
  // Lógica automática solo si el sistema está activo y no en modo manual
  if (sistemaActivo && !modoManual) {
    // Control automático de luces basado en LDR
    if (ldr < LDR_UMBRAL_BAJO && !lucesEncendidas) {
      controlarLuces(true);
      Serial.println("🔆 Luces encendidas automáticamente (poca luz)");
    } else if (ldr >= LDR_UMBRAL_BAJO && lucesEncendidas) {
      controlarLuces(false);
      Serial.println("🔅 Luces apagadas automáticamente (suficiente luz)");
    }
    
    // Control automático del aire basado en temperatura
    if (temp > TEMP_UMBRAL_ALTO && !aireEncendido) {
      controlarAire(true);
      Serial.printf("🌡️ Aire encendido automáticamente (temp: %.1f°C)\n", temp);
    } else if (temp <= (TEMP_UMBRAL_ALTO - 2) && aireEncendido) {
      controlarAire(false);
      Serial.printf("🌡️ Aire apagado automáticamente (temp: %.1f°C)\n", temp);
    }
  }
}

// Leer RFID
void leerRFID() {
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) {
    return;
  }
  
  Serial.print("🎫 RFID detectado: ");
  for (int i = 0; i < 4; i++) {
    Serial.print(rfid.uid.uidByte[i], HEX);
    Serial.print(" ");
  }
  Serial.println();
  
  // Verificar si es la tarjeta autorizada
  bool autorizado = true;
  for (int i = 0; i < 4; i++) {
    if (rfid.uid.uidByte[i] != rfidAutorizado[i]) {
      autorizado = false;
      break;
    }
  }
  
  if (autorizado) {
    if (sistemaActivo) {
      desactivarSistema();
    } else {
      activarSistema();
    }
  } else {
    Serial.println("❌ Tarjeta no autorizada");
  }
  
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

// Leer códigos IR
void leerIR() {
  if (irrecv.decode(&ir_results)) {
    String codigo = "0x" + String(ir_results.value, HEX);
    Serial.print("🎮 Código IR: ");
    Serial.println(codigo);
    
    // Enviar código IR vía MQTT
    client.publish(TOPIC_IR, codigo.c_str());
    
    irrecv.resume();
  }
}

void setup() {
  Serial.begin(115200);
  
  // Configurar pines
  pinMode(RELE_LUCES, OUTPUT);
  pinMode(RELE_AIRE, OUTPUT);
  pinMode(LED_SISTEMA, OUTPUT);
  
  // Estado inicial
  digitalWrite(RELE_LUCES, LOW);
  digitalWrite(RELE_AIRE, LOW);
  digitalWrite(LED_SISTEMA, LOW);
  
  // Inicializar I2C para BME680
  Wire.begin(BME680_SDA, BME680_SCL);
  
  // Inicializar BME680
  if (!bme.begin(0x76)) {
    Serial.println("❌ No se encontró BME680");
    while (1);
  }
  
  bme.setTemperatureOversampling(BME680_OS_8X);
  bme.setHumidityOversampling(BME680_OS_2X);
  bme.setPressureOversampling(BME680_OS_4X);
  bme.setIIRFilterSize(BME680_FILTER_SIZE_3);
  bme.setGasHeater(320, 150);
  
  // Inicializar IR
  irrecv.enableIRIn();
  Serial.println("📡 Receptor IR listo");
  
  // Inicializar RFID
  SPI.begin();
  rfid.PCD_Init();
  Serial.println("🎫 Lector RFID listo");
  
  // Conectar WiFi
  setupWiFi();
  
  // Configurar MQTT
  client.setServer(mqtt_server, mqtt_port);
  client.setCallback(mqttCallback);
  
  Serial.println("✅ Sistema inicializado");
  Serial.println("🎫 Acerca una tarjeta RFID para activar el sistema");
}

void loop() {
  // Mantener conexión MQTT
  if (!client.connected()) {
    reconnectMQTT();
  }
  client.loop();
  
  // Leer sensores y aplicar lógica
  leerSensores();
  
  // Leer RFID
  leerRFID();
  
  // Leer IR
  leerIR();
  
  // Pequeña pausa
  delay(100);
}
