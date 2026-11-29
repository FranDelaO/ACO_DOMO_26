/* ===========================================================================
 *  BANCO DE PRUEBAS DEL SUBPROCESO C
 *  Grupo 3 - ACO941 - Fase 4 - Integrante 4
 *
 *  Este sketch NO es el entregable final: el firmware que se entrega lo arma
 *  el Integrante 6 uniendo los modulos A, B y C. Esto existe para poder
 *  probar y demostrar el Subproceso C por separado, sin depender de que el
 *  resto este listo.
 *
 *  Archivos que deben estar en la misma carpeta de Wokwi:
 *    prueba_c.ino   (este archivo)
 *    seguridad.h
 *    seguridad.cpp
 * ======================================================================== */

#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include "seguridad.h"

/* --- Elementos que son SOLO del banco de pruebas ------------------------ */
// El RC522 no existe en Wokwi. Aqui se representa con un boton: al pulsarlo
// se inyecta un UID por la misma puerta de entrada que usaria el lector real
// (Seguridad::inyectarTarjeta), de modo que la logica validada es la misma.
#define PIN_BOTON_RFID   4
const char* UID_SIMULADO = "A1B2C3D4";

// El LCD lee el estado por la interfaz publica del modulo, nunca sus
// variables internas. Va en el bus I2C, que comparte con el BH1750 del
// Subproceso A, asi que no consume pines extra en el firmware integrado.
LiquidCrystal_I2C lcd(0x27, 16, 2);
uint32_t tLcd = 0, tBoton = 0;
bool botonPrevio = true;

/* --- Red ---------------------------------------------------------------- */
const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASS = "";

// Wokwi corre en la nube y no alcanza la IP privada del servidor, por eso la
// prueba usa un broker publico. El servidor de la Fase 3 recibe estos mismos
// topicos a traves del bridge de Mosquitto que monto el Integrante 2.
const char* MQTT_HOST = "broker.hivemq.com";
const uint16_t MQTT_PORT = 1883;

const char* ZONA        = "entrada";
const char* T_CMD       = "casa/entrada/cmd";
const char* T_ESTADO_IO = "casa/entrada/seguridad/online";

WiFiClient   wifi;
PubSubClient mqtt(wifi);
char clientId[32];
uint32_t tReintento = 0;

/* --- Puente entre el modulo y el broker --------------------------------- */
// Esta es la unica dependencia del modulo con el mundo exterior: una funcion
// que sabe publicar. El Integrante 6 pasara la suya.
void publicarMqtt(const char* topico, const char* carga, bool retener) {
  if (mqtt.connected()) mqtt.publish(topico, carga, retener);
}

void alRecibir(char* topico, byte* carga, unsigned int largo) {
  char texto[256];
  unsigned int n = (largo < sizeof(texto) - 1) ? largo : sizeof(texto) - 1;
  memcpy(texto, carga, n);
  texto[n] = '\0';

  Serial.printf("[MQTT] %s -> %s\n", topico, texto);

  if (strcmp(topico, T_CMD) == 0) {
    Seguridad::aplicarComando(texto);
  }
}

/* --- Conexiones ---------------------------------------------------------- */
void conectarWiFi() {
  Serial.printf("[WIFI] Conectando a %s", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  uint8_t intentos = 0;
  while (WiFi.status() != WL_CONNECTED && intentos < 40) {
    delay(250);
    Serial.print(".");
    intentos++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\n[WIFI] IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n[WIFI] Sin conexion. El Subproceso C sigue operando local.");
  }
}

bool conectarMQTT() {
  if (WiFi.status() != WL_CONNECTED) return false;
  Serial.printf("[MQTT] Conectando a %s ... ", MQTT_HOST);

  bool ok = mqtt.connect(clientId, NULL, NULL, T_ESTADO_IO, 1, true, "offline");
  if (ok) {
    Serial.println("conectado");
    mqtt.publish(T_ESTADO_IO, "online", true);
    mqtt.subscribe(T_CMD, 1);
  } else {
    Serial.printf("fallo rc=%d\n", mqtt.state());
  }
  return ok;
}

/* --- Elementos del banco ------------------------------------------------ */
void atenderBotonRfid() {
  bool ahora = (digitalRead(PIN_BOTON_RFID) == LOW);
  if (ahora && !botonPrevio && (millis() - tBoton > 400)) {
    tBoton = millis();
    Serial.println("[PRUEBA] Tarjeta acercada al lector");
    Seguridad::inyectarTarjeta(UID_SIMULADO);
  }
  botonPrevio = ahora;
}

void actualizarLcd() {
  if (millis() - tLcd < 500) return;
  tLcd = millis();

  char l1[17], l2[17];
  if (Seguridad::enAlarma()) {
    snprintf(l1, sizeof(l1), "** ALARMA **");
    snprintf(l2, sizeof(l2), "%s", Seguridad::puertaAbierta() ? "Puerta abierta"
                                                              : "Intrusion");
  } else {
    snprintf(l1, sizeof(l1), "Alarma: %s",
             Seguridad::alarmaArmada() ? "ARMADA" : "libre");
    snprintf(l2, sizeof(l2), "Puerta %s %s",
             Seguridad::puertaAbierta() ? "ABIER" : "cerr.",
             Seguridad::presencia() ? "PIR" : "   ");
  }
  lcd.clear();
  lcd.setCursor(0, 0); lcd.print(l1);
  lcd.setCursor(0, 1); lcd.print(l2);
}

/* --- Ciclo --------------------------------------------------------------- */
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== Banco de pruebas - Subproceso C - Grupo 3 ===");

  pinMode(PIN_BOTON_RFID, INPUT_PULLUP);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0); lcd.print("Subproceso C");
  lcd.setCursor(0, 1); lcd.print("Iniciando...");

  // Wokwi asigna la misma MAC a toda simulacion, asi que dos pestañas
  // abiertas usarian el mismo identificador y el broker las expulsaria en
  // bucle. Se agrega un sufijo aleatorio por arranque.
  randomSeed(esp_random());
  snprintf(clientId, sizeof(clientId), "esp32-c-g3-%04X-%04X",
           (uint16_t)(ESP.getEfuseMac() & 0xFFFF),
           (uint16_t)random(0xFFFF));

  conectarWiFi();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(alRecibir);
  mqtt.setBufferSize(512);
  conectarMQTT();

  // Aqui el Integrante 6 inyectara el PIN leido de NVS:
  //   Seguridad::configurarPin(pinGuardado);
  Seguridad::iniciar(publicarMqtt, ZONA);

  Serial.println("\nTeclado:  A = armar   <PIN># = desarmar y abrir");
  Serial.println("          <PIN>B = pestillo de ventana   * = borrar");
  Serial.println("PIN de prueba: 2468    Tarjeta valida: A1B2C3D4\n");
}

void loop() {
  if (!mqtt.connected() && (millis() - tReintento >= 5000)) {
    tReintento = millis();
    if (WiFi.status() != WL_CONNECTED) conectarWiFi();
    conectarMQTT();
  }
  mqtt.loop();

  Seguridad::atender();     // todo el Subproceso C vive aqui

  atenderBotonRfid();       // solo del banco de pruebas
  actualizarLcd();
}
