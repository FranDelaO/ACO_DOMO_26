/* ===========================================================================
 *  FIRMWARE INTEGRADO - Subprocesos A, B, C y D
 *  Proyecto domotico ACO941 - Grupo 3 - Fase 4
 *
 *    A Iluminacion         -> iluminacion.h   / iluminacion.cpp    (Int. 3)
 *    B Climatizacion       -> climatizacion.h / climatizacion.cpp  (Int. 3)
 *    C Seguridad y acceso  -> seguridad.h     / seguridad.cpp      (Int. 4)
 *    D Comunicacion MQTT   -> este archivo + config_red.h          (Int. 6)
 *
 *  Este archivo solo une los modulos: no repite su logica. Los tres tienen la
 *  misma forma: iniciar(publicar, zona), atender(), consultas y estadoJson().
 *  El PIR lo lee el modulo C; A lo consulta con Seguridad::presencia().
 *
 *  TECLADO
 *      *          armar la alarma (si hay digitos escritos, los borra)
 *      1223 #     desarmar y abrir la cerradura
 *      1223 D     abrir el pestillo de la ventana
 *      A  B  C    ver en el LCD el estado de iluminacion, clima o seguridad
 *      D          volver al clima (pantalla por defecto)
 *
 *  LCD: saluda 2.5 s al arrancar y luego muestra el clima (B). La pantalla
 *  que se elija con A, B o C queda fija hasta que se pulse otra.
 *
 *  SUBPROCESO D (MQTT, ver "Contrato MQTT real" en el proyecto):
 *    Envia   casa/sala/telemetria   cada 5 s  {temp,hum,lux,presencia,puerta,...}
 *            casa/sala/estado       retenido, al cambiar y tras cada orden
 *            casa/sala/evento       al ocurrir (se guardan si no hay red)
 *            casa/esp32/status      online / offline (Last Will, retenido)
 *    Recibe  casa/+/cmd     {"actuador":"luz","accion":"ON"}        QoS 1
 *            casa/config    {"lux_min":50,"t_on":26,"t_off":24,"t_ac":28,
 *                            "ausencia_min":5}  -> se valida y va a NVS
 *    En Wokwi todo lleva delante el prefijo de config_red.h; el puente de
 *    Mosquitto en la VM lo quita, asi Node-RED ve casa/... limpio.
 *    Wi-Fi y MQTT se reconectan con espera creciente 5 -> 60 s sin
 *    bloquear: A, B y C siguen funcionando sin red.
 *
 *  MONITOR SERIAL (escribir y Enter):
 *      CORTAR        corta el Wi-Fi 2 min (prueba P-20)
 *      RED           muestra el estado de Wi-Fi, MQTT y buffer
 *      UID:A1B2C3D4  simula una tarjeta RFID
 *
 *  Archivos en el mismo proyecto de Wokwi:
 *    sketch.ino  config_red.h  iluminacion.h  iluminacion.cpp
 *    climatizacion.h  climatizacion.cpp  seguridad.h  seguridad.cpp
 *    diagram.json  libraries.txt
 * ======================================================================== */

#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include "config_red.h"
#include "seguridad.h"
#include "iluminacion.h"
#include "climatizacion.h"

/* --- Zona (forma los topicos casa/<zona>/...) --------------------------- */
// Una sola zona para los tres subprocesos: es lo que ya se probo con el
// puente y lo que espera Node-RED (ver "Contrato MQTT real").
const char* ZONA_AMBIENTE  = "sala";      // A y B
const char* ZONA_SEGURIDAD = "sala";      // C

/* --- Elementos solo de simulacion --------------------------------------- */
// El RC522 no existe en Wokwi: el boton azul inyecta un UID por la misma
// entrada que usaria el lector real (Seguridad::inyectarTarjeta).
#define PIN_BOTON_RFID   4
const char* UID_SIMULADO = "A1B2C3D4";

uint32_t tBoton = 0;
bool     botonPrevio = true;

/* --- Pantalla LCD -------------------------------------------------------- */
LiquidCrystal_I2C lcd(0x27, 16, 2);

enum Pantalla { PANT_A, PANT_B, PANT_C };
Pantalla pantalla = PANT_B;                       // por defecto: clima

static const uint32_t MS_REFRESCO = 250;          // repintado del LCD
static const uint32_t MS_AVISO    = 2500;         // mensaje de acceso
static const uint32_t MS_SALUDO   = 2500;         // "Bienvenido" al arrancar

uint32_t tLcd = 0, tAviso = 0, tSaludo = 0;
Seguridad::Aviso avisoActual = Seguridad::AVISO_NINGUNO;

/* ======================================================================== */
/*  SUBPROCESO D - Comunicacion MQTT y perdida de conexion  (Integrante 6)  */
/* ======================================================================== */

WiFiClient   red;
PubSubClient mqtt(red);
Preferences  prefs;

/* --- Reconexion con espera creciente: 5, 10, 20, 40, 60, 60... s -------- */
static const uint32_t ESPERA_MIN = 5000;
static const uint32_t ESPERA_MAX = 60000;
uint32_t esperaWifi = ESPERA_MIN, proxWifi = 0;
uint32_t esperaMqtt = ESPERA_MIN, proxMqtt = 0;
bool     wifiAntes = false, mqttAntes = false;
uint32_t corteHasta = 0;                   // prueba P-20 (0 = sin corte)

static const uint32_t MS_TELEMETRIA = 5000;
static const uint32_t MS_ESTADO_MAX = 30000;   // estado aunque no cambie
static const uint32_t MS_REVISAR    = 250;     // cada cuanto se compara el estado

uint32_t tTelemetria = 0, tEstadoEnviado = 0, tRevisar = 0;
bool     forzarEstado = true;              // tras una orden o al reconectar
char     ultimoEstado[288] = "";
char     clienteId[40];

char T_TELEMETRIA[80], T_ESTADO[80], T_EVENTO[80], T_STATUS[80];
char T_CMD[80], T_CONFIG[80];

/* --- Umbrales (casa/config), guardados en NVS --------------------------- */
struct Config {
  float    luxMin   = 50.0f;
  float    tOn      = 26.0f;
  float    tOff     = 24.0f;
  float    tAc      = 28.0f;
  uint32_t ausenciaS = 10;                 // 10 s para la demo (contrato: 5 min)
};
Config cfg;

/* --- Topicos ------------------------------------------------------------- */
void conPrefijo(char* out, size_t n, const char* t) {
  if (strlen(MQTT_PREFIJO)) snprintf(out, n, "%s/%s", MQTT_PREFIJO, t);
  else                      snprintf(out, n, "%s", t);
}

// Quita el prefijo de un topico recibido para compararlo con casa/...
const char* sinPrefijo(const char* t) {
  size_t L = strlen(MQTT_PREFIJO);
  if (L && strncmp(t, MQTT_PREFIJO, L) == 0 && t[L] == '/') return t + L + 1;
  return t;
}

bool yaToca(uint32_t t) { return (int32_t)(millis() - t) >= 0; }

/* --- Buffer local de eventos (cola circular) ---------------------------- */
// Los eventos no se pierden en un corte: se guardan y se reenvian en orden.
// La telemetria y el estado no se guardan: al volver se manda el valor actual.
struct Pendiente { char topico[80]; char carga[224]; };
static const uint8_t BUF_N = 30;
Pendiente buf[BUF_N];
uint8_t  bufCola = 0, bufCuenta = 0;
uint32_t descartados = 0;

void encolar(const char* t, const char* c) {
  if (bufCuenta == BUF_N) {                // lleno: se pierde el mas viejo
    bufCola = (bufCola + 1) % BUF_N;
    bufCuenta--;
    descartados++;
  }
  uint8_t pos = (bufCola + bufCuenta) % BUF_N;
  strlcpy(buf[pos].topico, t, sizeof(buf[pos].topico));
  strlcpy(buf[pos].carga,  c, sizeof(buf[pos].carga));
  bufCuenta++;
}

void vaciarBuffer() {                      // maximo 5 por vuelta del loop
  uint8_t enviados = 0;
  while (bufCuenta > 0 && mqtt.connected() && enviados < 5) {
    if (!mqtt.publish(buf[bufCola].topico, buf[bufCola].carga)) break;
    bufCola = (bufCola + 1) % BUF_N;
    bufCuenta--;
    enviados++;
    if (bufCuenta == 0) {
      Serial.printf("[MQTT] Buffer vaciado (descartados en total: %lu)\n",
                    (unsigned long)descartados);
    }
  }
}

// Si quedan pendientes, el nuevo va a la cola para respetar el orden.
void enviarEvento(const char* t, const char* c) {
  if (bufCuenta == 0 && mqtt.connected() && mqtt.publish(t, c)) return;
  encolar(t, c);
}

/* --- Publicacion que reciben los modulos A, B y C ----------------------- */
// Antes era publicarLocal() (no enviaba nada). Los eventos salen tal cual
// por casa/sala/evento. Los estados de cada modulo (.../iluminacion/estado,
// .../climatizacion/estado, .../seguridad/estado) no se envian sueltos: se
// juntan en un solo casa/sala/estado, como en el contrato de la Fase 2.
void publicarModulo(const char* topico, const char* carga, bool retener) {
  (void)retener;
  size_t L = strlen(topico);
  if (L >= 7 && strcmp(topico + L - 7, "/estado") == 0) return;
  char t[80];
  conPrefijo(t, sizeof(t), topico);
  enviarEvento(t, carga);
}

void eventoSistema(const char* tipo, const char* detalle) {
  char carga[200];
  snprintf(carga, sizeof(carga),
           "{\"tipo\":\"%s\",\"origen\":\"esp32\",\"detalle\":\"%s\",\"ts\":%lu}",
           tipo, detalle, (unsigned long)(millis() / 1000));
  Serial.printf("[MQTT] %s: %s\n", tipo, detalle);
  enviarEvento(T_EVENTO, carga);
}

/* --- Estado combinado y telemetria -------------------------------------- */
const char* textoModo(int8_t m) { return (m < 0) ? "AUTO" : "MANUAL"; }

void armarEstado(char* out, size_t n) {
  JsonDocument d;
  d["luz"]             = Iluminacion::encendida() ? "ON" : "OFF";
  d["modo_luz"]        = Iluminacion::modoManual() ? "MANUAL" : "AUTO";
  d["ventilador"]      = Climatizacion::ventiladorEncendido() ? "ON" : "OFF";
  d["modo_ventilador"] = textoModo(Climatizacion::modoVentilador());
  d["ac"]              = Climatizacion::aireEncendido() ? "ON" : "OFF";
  d["modo_ac"]         = textoModo(Climatizacion::modoAire());
  d["alarma"]          = Seguridad::enAlarma()     ? "INTRUSION"
                       : Seguridad::alarmaArmada() ? "ARMADA" : "DESARMADA";
  d["cerradura"]       = Seguridad::cerraduraAbierta() ? "ABIERTA" : "CERRADA";
  d["pestillo"]        = Seguridad::pestilloAbierto()  ? "ABIERTO" : "CERRADO";
  d["bloqueado"]       = Seguridad::tecladoBloqueado();
  serializeJson(d, out, n);
}

// Publica el estado solo si cambio, si se pide (orden recibida) o cada 30 s.
// Asi el dashboard recibe la confirmacion de una orden en milisegundos.
void revisarEstado() {
  if (!mqtt.connected()) return;
  char est[288];
  armarEstado(est, sizeof(est));
  bool cambio = strcmp(est, ultimoEstado) != 0;
  if (!(forzarEstado || cambio || millis() - tEstadoEnviado >= MS_ESTADO_MAX)) return;
  if (mqtt.publish(T_ESTADO, est, true)) {          // retenido
    strlcpy(ultimoEstado, est, sizeof(ultimoEstado));
    tEstadoEnviado = millis();
    forzarEstado = false;
  }
}

void publicarTelemetria() {
  if (!mqtt.connected()) return;
  JsonDocument d;
  if (Climatizacion::sensorOk()) {
    d["temp"] = serialized(String(Climatizacion::temperatura(), 1));
    d["hum"]  = (int)lroundf(Climatizacion::humedad());
  } else {
    d["temp"] = nullptr;                   // null: el DHT22 fallo
    d["hum"]  = nullptr;
  }
  float lx = Iluminacion::lux();
  d["lux"]       = isfinite(lx) ? (long)lroundf(lx > 100000 ? 100000 : lx) : 0;
  d["presencia"] = Seguridad::presencia();
  d["puerta"]    = Seguridad::puertaAbierta() ? "ABIERTA" : "CERRADA";
  d["dht_ok"]    = Climatizacion::sensorOk();
  d["rssi"]      = WiFi.RSSI();
  d["uptime"]    = millis() / 1000;
  char carga[224];
  serializeJson(d, carga, sizeof(carga));
  mqtt.publish(T_TELEMETRIA, carga);
}

/* --- Configuracion remota + NVS ----------------------------------------- */
void guardarConfigNVS() {
  prefs.begin("domotica", false);
  prefs.putFloat("lux_min", cfg.luxMin);
  prefs.putFloat("t_on",    cfg.tOn);
  prefs.putFloat("t_off",   cfg.tOff);
  prefs.putFloat("t_ac",    cfg.tAc);
  prefs.putUInt("aus_s",    cfg.ausenciaS);
  prefs.end();
}

bool configValida(const Config& c) {
  return c.luxMin >= 0 && c.luxMin <= 100000 &&
         c.tOff < c.tOn && c.tOn < c.tAc &&           // misma regla que el B
         c.tOff >= 0 && c.tAc <= 50 &&
         c.ausenciaS >= 5 && c.ausenciaS <= 7200;
}

void aplicarConfig(const Config& c) {
  Iluminacion::configurar(c.luxMin, c.ausenciaS * 1000UL);
  Climatizacion::configurar(c.tOn, c.tOff, c.tAc);
}

void cargarConfigNVS() {
  prefs.begin("domotica", true);           // solo lectura
  Config c;
  c.luxMin    = prefs.getFloat("lux_min", cfg.luxMin);
  c.tOn       = prefs.getFloat("t_on",    cfg.tOn);
  c.tOff      = prefs.getFloat("t_off",   cfg.tOff);
  c.tAc       = prefs.getFloat("t_ac",    cfg.tAc);
  c.ausenciaS = prefs.getUInt("aus_s",    cfg.ausenciaS);
  prefs.end();
  if (configValida(c)) cfg = c;
  Serial.printf("[NVS] lux_min=%.0f t_on=%.1f t_off=%.1f t_ac=%.1f ausencia=%lu s\n",
                cfg.luxMin, cfg.tOn, cfg.tOff, cfg.tAc, (unsigned long)cfg.ausenciaS);
  aplicarConfig(cfg);
}

// casa/config: {"lux_min":50,"t_on":26,"t_off":24,"t_ac":28,"ausencia_min":5}
// (para la demo tambien se acepta "ausencia_s"). Campo que falte = se conserva.
void recibirConfig(const char* texto) {
  JsonDocument d;
  if (deserializeJson(d, texto)) {
    eventoSistema("CONFIG_INVALIDA", "JSON mal formado");
    return;
  }
  Config n = cfg;
  if (d["lux_min"].is<float>()) n.luxMin = d["lux_min"].as<float>();
  if (d["t_on"].is<float>())    n.tOn    = d["t_on"].as<float>();
  if (d["t_off"].is<float>())   n.tOff   = d["t_off"].as<float>();
  if (d["t_ac"].is<float>())    n.tAc    = d["t_ac"].as<float>();
  if (d["ausencia_s"].is<float>())
    n.ausenciaS = (uint32_t)lroundf(d["ausencia_s"].as<float>());
  else if (d["ausencia_min"].is<float>())
    n.ausenciaS = (uint32_t)lroundf(d["ausencia_min"].as<float>() * 60.0f);

  if (!configValida(n)) {
    eventoSistema("CONFIG_INVALIDA", "fuera de rango o t_off<t_on<t_ac no se cumple");
    return;
  }
  bool igual = n.luxMin == cfg.luxMin && n.tOn == cfg.tOn && n.tOff == cfg.tOff &&
               n.tAc == cfg.tAc && n.ausenciaS == cfg.ausenciaS;
  if (igual) return;                       // retenido repetido: no gastar la flash
  cfg = n;
  aplicarConfig(cfg);
  guardarConfigNVS();
  char det[96];
  snprintf(det, sizeof(det), "lux_min=%.0f t_on=%.1f t_off=%.1f t_ac=%.1f aus=%lus",
           cfg.luxMin, cfg.tOn, cfg.tOff, cfg.tAc, (unsigned long)cfg.ausenciaS);
  eventoSistema("CONFIG_APLICADA", det);
}

/* --- Ordenes del dashboard: casa/<zona>/cmd {"actuador","accion"} -------- */
// Se traducen a las funciones de cada modulo; las reglas de seguridad (por
// ejemplo, no abrir con la alarma armada) las sigue decidiendo el modulo C.
bool es(const char* a, const char* b) { return strcasecmp(a, b) == 0; }

void ejecutarOrden(const char* texto) {
  JsonDocument d;
  if (deserializeJson(d, texto)) {
    eventoSistema("CMD_INVALIDO", "JSON mal formado");
    return;
  }
  const char* act = d["actuador"] | "";
  const char* acc = d["accion"]   | "";
  Serial.printf("[CMD] %s -> %s\n", act, acc);

  int8_t modo = es(acc, "ON") ? 1 : es(acc, "OFF") ? 0 : es(acc, "AUTO") ? -1 : -2;
  bool ok = true;

  if (es(act, "luz") && modo != -2)                     Iluminacion::comando(modo);
  else if (es(act, "ventilador") && modo != -2)         Climatizacion::comandoVentilador(modo);
  else if ((es(act, "ac") || es(act, "aire")) && modo != -2)
                                                        Climatizacion::comandoAire(modo);
  else if (es(act, "alarma") && es(acc, "ARMAR"))       Seguridad::aplicarComando("{\"alarma\":\"armar\"}");
  else if (es(act, "alarma") && es(acc, "DESARMAR"))    Seguridad::aplicarComando("{\"alarma\":\"desarmar\"}");
  else if ((es(act, "cerradura") || es(act, "puerta")) && es(acc, "ABRIR"))
                                                        Seguridad::aplicarComando("{\"cerradura\":\"abrir\"}");
  else if ((es(act, "cerradura") || es(act, "puerta")) && es(acc, "CERRAR"))
                                                        Seguridad::aplicarComando("{\"cerradura\":\"cerrar\"}");
  else if (es(act, "pestillo") && es(acc, "ABRIR"))     Seguridad::aplicarComando("{\"pestillo\":\"abrir\"}");
  else if (es(act, "pestillo") && es(acc, "CERRAR"))    Seguridad::aplicarComando("{\"pestillo\":\"cerrar\"}");
  else if (es(act, "sirena") && (es(acc, "OFF") || es(acc, "SILENCIAR")))
                                                        Seguridad::aplicarComando("{\"sirena\":\"silenciar\"}");
  else if (es(act, "rfid") && *acc)                     Seguridad::inyectarTarjeta(acc);
  else ok = false;

  if (!ok) {
    char det[96];
    snprintf(det, sizeof(det), "%.30s/%.20s no reconocido", act, acc);
    eventoSistema("CMD_DESCONOCIDO", det);
  }
  forzarEstado = true;                     // confirmacion al dashboard (< 5 s)
  tRevisar = millis() - MS_REVISAR;        // en esta misma vuelta
}

void alRecibir(char* topico, byte* payload, unsigned int len) {
  char texto[256];
  if (len >= sizeof(texto)) {
    Serial.printf("[MQTT] Mensaje demasiado largo en %s, descartado\n", topico);
    return;
  }
  memcpy(texto, payload, len);             // copia: publicar reusa el buffer
  texto[len] = '\0';

  const char* t = sinPrefijo(topico);
  if (strcmp(t, "casa/config") == 0) { recibirConfig(texto); return; }

  size_t L = strlen(t);
  if (strncmp(t, "casa/", 5) == 0 && L > 9 && strcmp(t + L - 4, "/cmd") == 0) {
    ejecutarOrden(texto);
  }
}

/* --- Wi-Fi no bloqueante ------------------------------------------------- */
void gestionarWifi() {
  if (corteHasta != 0 && !yaToca(corteHasta)) return;     // corte de prueba
  if (corteHasta != 0) {
    corteHasta = 0;
    proxWifi   = millis();
    esperaWifi = ESPERA_MIN;
    Serial.println("[PRUEBA] Fin del corte de Wi-Fi, reconectando");
  }

  bool ahora = (WiFi.status() == WL_CONNECTED);
  if (ahora != wifiAntes) {
    wifiAntes = ahora;
    if (ahora) Serial.printf("[WIFI] Conectado, IP %s\n", WiFi.localIP().toString().c_str());
    else       Serial.println("[WIFI] Sin conexion: A, B y C siguen en modo local");
  }
  if (ahora) { esperaWifi = ESPERA_MIN; return; }
  if (!yaToca(proxWifi)) return;

  Serial.printf("[WIFI] Intento de conexion; el proximo en %lu s\n",
                (unsigned long)(esperaWifi / 1000));
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS, WIFI_CANAL);
  proxWifi   = millis() + esperaWifi;
  esperaWifi = min(esperaWifi * 2, ESPERA_MAX);
}

/* --- MQTT con Last Will -------------------------------------------------- */
void gestionarMqtt() {
  if (WiFi.status() != WL_CONNECTED) {
    if (mqttAntes) { mqttAntes = false; Serial.println("[MQTT] Desconectado"); }
    return;
  }
  if (mqtt.connected()) { mqtt.loop(); vaciarBuffer(); return; }
  if (mqttAntes) { mqttAntes = false; Serial.println("[MQTT] Desconectado"); }
  if (!yaToca(proxMqtt)) return;

  const char* u = strlen(MQTT_USER) ? MQTT_USER : nullptr;
  const char* p = strlen(MQTT_PASS) ? MQTT_PASS : nullptr;

  // Last Will: si el ESP32 desaparece, el broker publica "offline" retenido.
  if (mqtt.connect(clienteId, u, p, T_STATUS, 1, true, "offline")) {
    mqttAntes  = true;
    esperaMqtt = ESPERA_MIN;
    mqtt.publish(T_STATUS, "online", true);
    mqtt.subscribe(T_CMD, 1);
    mqtt.subscribe(T_CONFIG, 1);          // el retenido de Node-RED llega aqui
    forzarEstado = true;                  // estado completo al reconectar
    Serial.printf("[MQTT] Conectado a %s como %s | prefijo '%s' | pendientes: %u\n",
                  MQTT_HOST, clienteId, MQTT_PREFIJO, bufCuenta);
  } else {
    Serial.printf("[MQTT] Fallo rc=%d; el proximo intento en %lu s\n",
                  mqtt.state(), (unsigned long)(esperaMqtt / 1000));
    proxMqtt   = millis() + esperaMqtt;
    esperaMqtt = min(esperaMqtt * 2, ESPERA_MAX);
  }
}

/* --- Comandos por el monitor serial -------------------------------------- */
void atenderSerial() {
  static char linea[40];
  static uint8_t n = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') {
      if (n < sizeof(linea) - 1) linea[n++] = c;
      continue;
    }
    if (n == 0) continue;
    linea[n] = '\0';
    n = 0;

    if (strcasecmp(linea, "CORTAR") == 0) {
      corteHasta = millis() + 120000UL;
      if (corteHasta == 0) corteHasta = 1;
      red.stop();                           // sin DISCONNECT: el broker usa el Last Will
      WiFi.disconnect();
      Serial.println("[PRUEBA] Wi-Fi cortado 2 min (A, B y C siguen en modo local)");
    } else if (strcasecmp(linea, "RED") == 0) {
      Serial.printf("[RED] WiFi:%s MQTT:%s buffer:%u descartados:%lu corte:%s\n",
                    WiFi.status() == WL_CONNECTED ? "si" : "no",
                    mqtt.connected() ? "si" : "no", bufCuenta,
                    (unsigned long)descartados,
                    (corteHasta && !yaToca(corteHasta)) ? "si" : "no");
    } else if (strncasecmp(linea, "UID:", 4) == 0) {
      Seguridad::inyectarTarjeta(linea + 4);
    } else {
      Serial.println("[SERIAL] Comandos: CORTAR, RED, UID:xxxxxxxx");
    }
  }
}

/* --- Arranque y ciclo del Subproceso D ----------------------------------- */
void com_setup() {
  conPrefijo(T_TELEMETRIA, sizeof(T_TELEMETRIA), "casa/sala/telemetria");
  conPrefijo(T_ESTADO,     sizeof(T_ESTADO),     "casa/sala/estado");
  conPrefijo(T_EVENTO,     sizeof(T_EVENTO),     "casa/sala/evento");
  conPrefijo(T_STATUS,     sizeof(T_STATUS),     "casa/esp32/status");
  conPrefijo(T_CMD,        sizeof(T_CMD),        "casa/+/cmd");
  conPrefijo(T_CONFIG,     sizeof(T_CONFIG),     "casa/config");

  // En Wokwi todas las placas simuladas tienen la misma MAC: se agrega un
  // numero al azar para que dos compañeros conectados no se expulsen.
  snprintf(clienteId, sizeof(clienteId), "esp32-g3-%06llX-%04X",
           ESP.getEfuseMac() & 0xFFFFFF, (unsigned)(esp_random() & 0xFFFF));

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);           // la reconexion la lleva gestionarWifi()
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(alRecibir);
  mqtt.setBufferSize(512);                // el estado combinado pasa de 256
  mqtt.setKeepAlive(15);                  // el broker nota la caida en ~22 s
  mqtt.setSocketTimeout(3);               // un intento fallido no frena mucho el loop

  Serial.printf("[MQTT] Broker %s:%d | topicos %s\n", MQTT_HOST, MQTT_PORT, T_TELEMETRIA);
}

void com_loop() {
  atenderSerial();
  gestionarWifi();
  gestionarMqtt();

  uint32_t ahora = millis();
  if (ahora - tRevisar >= MS_REVISAR) { tRevisar = ahora; revisarEstado(); }
  if (ahora - tTelemetria >= MS_TELEMETRIA) { tTelemetria = ahora; publicarTelemetria(); }
}

/* --- Boton RFID ---------------------------------------------------------- */
void atenderBotonRfid() {
  bool pulsado = (digitalRead(PIN_BOTON_RFID) == LOW);
  if (pulsado && !botonPrevio && (millis() - tBoton > 400)) {
    tBoton = millis();
    Serial.println("[PRUEBA] Tarjeta acercada al lector");
    Seguridad::inyectarTarjeta(UID_SIMULADO);
  }
  botonPrevio = pulsado;
}

/* --- Menu: teclas A B C D y avisos del modulo C -------------------------- */
void atenderMenu() {
  char t = Seguridad::teclaMenu();
  if (t) {
    // Queda fija hasta que se pulse otra; D vuelve al clima
    pantalla = (t == 'A') ? PANT_A : (t == 'C') ? PANT_C : PANT_B;
    tLcd = millis() - MS_REFRESCO;           // repintar ya, sin esperar
  }

  Seguridad::Aviso a = Seguridad::tomarAviso();
  if (a != Seguridad::AVISO_NINGUNO) {
    avisoActual = a;
    tAviso = millis();
    tLcd   = millis() - MS_REFRESCO;
  }
}

/* --- Contenido de cada pantalla ------------------------------------------ */
void pantallaIluminacion(char* l1, char* l2) {
  float lx = Iluminacion::lux();
  if (!isfinite(lx)) lx = 0;
  if (lx > 9999) lx = 9999;
  snprintf(l1, 17, "A Luz: %s", Iluminacion::encendida() ? "ENCENDIDA" : "apagada");
  snprintf(l2, 17, "%4.0f lx  PIR:%s", lx,
           Seguridad::alarmaArmada() ? "alr" : (Seguridad::presencia() ? "si" : "no"));
}

void pantallaClimatizacion(char* l1, char* l2) {
  if (!Climatizacion::sensorOk()) {
    snprintf(l1, 17, "B Clima: FALLA");
    snprintf(l2, 17, "DHT22 sin datos");
    return;
  }
  snprintf(l1, 17, "B T:%.1fC H:%.0f%%",
           Climatizacion::temperatura(), Climatizacion::humedad());
  // Ultima columna: '*' = conectado al broker
  snprintf(l2, 17, "Vent:%-3s AA:%-3s%c",
           Climatizacion::ventiladorEncendido() ? "ON" : "OFF",
           Climatizacion::aireEncendido()       ? "ON" : "OFF",
           mqtt.connected() ? '*' : ' ');
}

void pantallaSeguridad(char* l1, char* l2) {
  snprintf(l1, 17, "C Alarma: %s", Seguridad::alarmaArmada() ? "ARMADA" : "libre");
  if (Seguridad::tecladoBloqueado()) {
    snprintf(l2, 17, "Teclado bloq.");
  } else if (Seguridad::segundosSalida() > 0) {
    snprintf(l2, 17, "Salida en %u s", Seguridad::segundosSalida());
  } else if (Seguridad::cerraduraAbierta()) {
    snprintf(l2, 17, "Cerrad. abierta");
  } else if (Seguridad::pestilloAbierto()) {
    snprintf(l2, 17, "Pestillo abierto");
  } else {
    snprintf(l2, 17, "Pta:%s PIR:%s",
             Seguridad::puertaAbierta() ? "ABIER" : "cerr",
             Seguridad::presencia() ? "si" : "no");
  }
}

void pantallaAviso(char* l1, char* l2) {
  switch (avisoActual) {
    case Seguridad::AVISO_ACEPTADO:
      snprintf(l1, 17, "Acceso correcto");
      snprintf(l2, 17, "Alarma desarmada");
      break;
    case Seguridad::AVISO_DENEGADO:
      snprintf(l1, 17, "PIN incorrecto");
      snprintf(l2, 17, "Intente de nuevo");
      break;
    case Seguridad::AVISO_BLOQUEADO:
      snprintf(l1, 17, "Teclado bloq.");
      snprintf(l2, 17, "Espere 30 s");
      break;
    case Seguridad::AVISO_ARMADA:
      snprintf(l1, 17, "Alarma ARMADA");
      snprintf(l2, 17, "Salida en %u s", Seguridad::segundosSalida());
      break;
    default:
      l1[0] = l2[0] = '\0';
      break;
  }
}

/* --- LCD ----------------------------------------------------------------- */
// Imprime la linea completa (16 columnas) para no usar lcd.clear(),
// que hace parpadear la pantalla.
void lineaLcd(uint8_t fila, const char* texto) {
  char buf[17];
  snprintf(buf, sizeof(buf), "%-16s", texto);
  lcd.setCursor(0, fila);
  lcd.print(buf);
}

void actualizarLcd() {
  if (millis() - tLcd < MS_REFRESCO) return;
  tLcd = millis();

  char l1[17] = "", l2[17] = "";
  uint8_t digitos = Seguridad::digitosTecleados();

  if (millis() - tSaludo < MS_SALUDO) {
    snprintf(l1, sizeof(l1), "   Bienvenido");
    snprintf(l2, sizeof(l2), "Domotica Grupo 3");
  } else if (Seguridad::enAlarma()) {
    // La alarma tapa todo; si se esta escribiendo el PIN se ven los ****
    snprintf(l1, sizeof(l1), "** ALARMA **");
    if (digitos > 0) {
      char e[9] = "********"; e[digitos < 8 ? digitos : 8] = '\0';
      snprintf(l2, sizeof(l2), "PIN: %s", e);
    } else {
      snprintf(l2, sizeof(l2), "%s", Seguridad::puertaAbierta() ? "Puerta abierta"
                                                               : "Intrusion");
    }
  } else if (avisoActual != Seguridad::AVISO_NINGUNO &&
             millis() - tAviso < MS_AVISO) {
    pantallaAviso(l1, l2);
  } else if (digitos > 0) {
    char e[9] = "********"; e[digitos < 8 ? digitos : 8] = '\0';
    snprintf(l1, sizeof(l1), "PIN: %s", e);
    snprintf(l2, sizeof(l2), "#=OK  *=Borrar");
  } else {
    switch (pantalla) {
      case PANT_A: pantallaIluminacion(l1, l2);   break;
      case PANT_C: pantallaSeguridad(l1, l2);     break;
      default:     pantallaClimatizacion(l1, l2); break;
    }
  }

  lineaLcd(0, l1);
  lineaLcd(1, l2);
}

/* --- Ciclo --------------------------------------------------------------- */
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== Firmware integrado A+B+C - ACO941 Grupo 3 ===");

  pinMode(PIN_BOTON_RFID, INPUT_PULLUP);

  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();
  lineaLcd(0, "   Bienvenido");
  lineaLcd(1, "Iniciando...");

  // C primero, porque es quien lee el PIR que usa A.
  Seguridad::iniciar(publicarModulo, ZONA_SEGURIDAD);
  Iluminacion::iniciar(publicarModulo, ZONA_AMBIENTE);
  Climatizacion::iniciar(publicarModulo, ZONA_AMBIENTE);
  tSaludo = millis();

  cargarConfigNVS();                     // umbrales guardados -> A y B
  com_setup();                           // Subproceso D

  Serial.println("\nTeclado:  * = armar        1223 # = desarmar y abrir");
  Serial.println("          1223 D = pestillo  A/B/C = ver estado  D = clima");
  Serial.println("Tarjeta valida (boton azul): A1B2C3D4");
  Serial.println("Serial:   CORTAR = sin Wi-Fi 2 min  RED = estado  UID:xxxx = tarjeta\n");
}

void loop() {
  Seguridad::atender();                                   // C
  Iluminacion::atender(Seguridad::presencia(),            // A
                       Seguridad::alarmaArmada());
  Climatizacion::atender();                               // B
  com_loop();                                             // D: nunca bloquea

  atenderBotonRfid();                                     // solo simulacion
  atenderMenu();
  actualizarLcd();
}
