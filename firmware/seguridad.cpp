/* ===========================================================================
 *  SUBPROCESO C - Seguridad y control de acceso  (implementacion)
 *  Grupo 3 - ACO941 - Fase 4 - Integrante 4
 *
 *  Nada en este archivo bloquea el programa: no hay delay() en el camino
 *  normal. Todo se resuelve con marcas de tiempo, porque el firmware base
 *  tiene que seguir atendiendo Wi-Fi y MQTT mientras suena la sirena.
 * ======================================================================== */

#include "seguridad.h"
#include <ArduinoJson.h>
#include <ESP32Servo.h>
#include <Keypad.h>

/* ----------------------------------------------------------------------- */
/*  PINES  (ver docs/pines-subproceso-c.md para la justificacion)           */
/* ----------------------------------------------------------------------- */
#define PIN_REED        35   // MC-38   - solo entrada, pull-up externo 10k
#define PIN_VIBRA       36   // SW-420  - solo entrada, pull-up externo 10k
#define PIN_PIR         39   // HC-SR501- solo entrada, el PIR empuja los dos niveles

#define PIN_CERRADURA   12   // Rele de la cerradura solenoide
#define PIN_SERVO       16   // Servo del pestillo de ventana
#define PIN_SIRENA      17   // Buzzer
#define PIN_LED_ESTADO   2   // LED de estado (es el LED de la placa)
// [INTEGRACION] En la placa wokwi-esp32-devkit-v1 estos GPIO se rotulan
// distinto: 36 = VP, 39 = VN, 16 = RX2, 17 = TX2 (no existen D36/D39/D16/D17).

static const byte FILAS = 4, COLS = 4;
static char TECLAS[FILAS][COLS] = {
  { '1', '2', '3', 'A' },
  { '4', '5', '6', 'B' },
  { '7', '8', '9', 'C' },
  { '*', '0', '#', 'D' }
};
// [INTEGRACION] Filas en orden inverso al original (antes 32,33,25,13) para
// que en el diagrama los cuatro cables no se crucen. R1 = GPIO13 ... R4 = GPIO32.
static byte PIN_FILAS[FILAS] = { 13, 25, 33, 32 };
static byte PIN_COLS[COLS]   = { 23, 19, 18,  5 };

/* ----------------------------------------------------------------------- */
/*  PARAMETROS                                                              */
/* ----------------------------------------------------------------------- */
static const uint32_t MS_MUESTREO      = 50;      // lectura de sensores
static const uint32_t MS_ESTADO        = 5000;    // publicacion periodica
static const uint32_t MS_VIBRA_VENTANA = 800;     // el SW-420 pulsa, no se queda fijo
static const uint32_t MS_SALIDA        = 20000;   // margen para salir tras armar
static const uint32_t MS_PESTILLO_AUTO = 8000;    // el pestillo se recierra solo
static const uint32_t MS_CERRADURA     = 5000;    // la cerradura se recierra sola
static const uint32_t MS_BLOQUEO       = 30000;   // tras 3 PIN fallidos
static const uint32_t MS_PIR_FALLA     = 600000;  // 10 min fijo en alto = sensor pegado
static const uint32_t MS_VIBRA_FALLA   = 60000;   // 1 min fijo = sensor pegado
static const uint8_t  MAX_INTENTOS     = 3;
static const uint8_t  SERVO_CERRADO    = 0;
static const uint8_t  SERVO_ABIERTO    = 90;

static const char* PIN_POR_DEFECTO = "1223";   // [INTEGRACION] antes 2468
static const char* UID_AUTORIZADO  = "A1B2C3D4";

/* ----------------------------------------------------------------------- */
/*  ESTADO INTERNO                                                          */
/* ----------------------------------------------------------------------- */
namespace {

Servo servoPestillo;
Keypad teclado = Keypad(makeKeymap(TECLAS), PIN_FILAS, PIN_COLS, FILAS, COLS);

Seguridad::PublicarFn publicarFn = nullptr;
char topicoEvento[64] = "casa/entrada/evento";
char topicoEstado[64] = "casa/entrada/seguridad/estado";

char pinValido[16] = "1223";

// [INTEGRACION] Para el LCD del firmware base
char teclaMenuPendiente = 0;
Seguridad::Aviso aviso  = Seguridad::AVISO_NINGUNO;

// lecturas
bool puerta     = false;   // true = abierta
bool vibracion  = false;
bool pir        = false;

// salidas
bool cerradura  = false;   // true = abierta
bool pestillo   = false;   // true = abierto
bool sirena     = false;

// maquina de estados
bool armada     = false;
bool alarma     = false;
bool bloqueado  = false;

// marcas de tiempo
uint32_t tMuestreo = 0, tEstado = 0, tParpadeo = 0, tSirena = 0;
uint32_t tVibraUltima = 0, tArmado = 0, tPestillo = 0, tCerradura = 0;
uint32_t tBloqueo = 0, tPirAlto = 0, tVibraAlto = 0;

bool ledEncendido = false;
bool sirenaPulso  = false;

uint8_t intentos = 0;
char tecleado[17] = "";
uint8_t nTecleado = 0;

bool fallaPir = false, fallaVibra = false;

/* --- Utilidades --------------------------------------------------------- */

void publicarEvento(const char* tipo, const char* origen, const char* detalle) {
  if (!publicarFn) return;
  char carga[192];
  snprintf(carga, sizeof(carga),
           "{\"tipo\":\"%s\",\"origen\":\"%s\",\"detalle\":\"%s\",\"ts\":%lu}",
           tipo, origen, detalle, millis() / 1000);
  publicarFn(topicoEvento, carga, false);
  Serial.printf("[SEG] %s/%s: %s\n", tipo, origen, detalle);
}

void publicarAcceso(const char* metodo, const char* credencial,
                    const char* resultado) {
  if (!publicarFn) return;
  char carga[192];
  snprintf(carga, sizeof(carga),
           "{\"tipo\":\"ACCESO\",\"metodo\":\"%s\",\"credencial\":\"%s\","
           "\"resultado\":\"%s\",\"ts\":%lu}",
           metodo, credencial, resultado, millis() / 1000);
  publicarFn(topicoEvento, carga, false);
  Serial.printf("[SEG] ACCESO %s %s -> %s\n", metodo, credencial, resultado);
}

void publicarEstado() {
  if (!publicarFn) return;
  char carga[256];
  Seguridad::estadoJson(carga, sizeof(carga));
  publicarFn(topicoEstado, carga, true);     // retenido: el dashboard lo ve al abrir
}

// [INTEGRACION] El wokwi-buzzer es pasivo: con HIGH fijo no suena, necesita
// una frecuencia (tone). La sirena real del prototipo es activa y basta
// HIGH/LOW. Poner SIRENA_PASIVA en 0 para el hardware real.
// Solo actua en los cambios, para no llamar tone()/noTone() en cada vuelta.
#define SIRENA_PASIVA  1
static const uint16_t HZ_SIRENA = 2000;
bool sirenaSonando = false;

void sirenaSalida(bool on) {
  if (on == sirenaSonando) return;
  sirenaSonando = on;
#if SIRENA_PASIVA
  if (on) tone(PIN_SIRENA, HZ_SIRENA);
  else    noTone(PIN_SIRENA);
#else
  digitalWrite(PIN_SIRENA, on ? HIGH : LOW);
#endif
}

void aplicarSalidas() {
  digitalWrite(PIN_CERRADURA, cerradura ? HIGH : LOW);
  servoPestillo.write(pestillo ? SERVO_ABIERTO : SERVO_CERRADO);
}

void dispararAlarma(const char* origen, const char* detalle) {
  if (alarma) return;                        // ya esta sonando
  alarma = true;
  sirena = true;
  tSirena = millis();
  // [INTEGRACION] Ante intrusion se cierran pestillo y cerradura de inmediato
  // y quedan bloqueados hasta desarmar (ver asegurarAccesos()).
  pestillo  = false;
  cerradura = false;
  aplicarSalidas();
  publicarEvento("INTRUSION", origen, detalle);
  publicarEvento("ACCESO", "sistema", "pestillo y cerradura bloqueados por intrusion");
  publicarEstado();
}

// [INTEGRACION] Con la alarma armada o sonando, el pestillo y la cerradura
// no pueden quedar abiertos, venga la orden de donde venga.
void asegurarAccesos() {
  if ((armada || alarma) && (pestillo || cerradura)) {
    pestillo  = false;
    cerradura = false;
    aplicarSalidas();
  }
}

void silenciar() {
  alarma = false;
  sirena = false;
  sirenaSalida(false);
}

void abrirCerradura() {
  cerradura  = true;
  tCerradura = millis();
  aplicarSalidas();
}

void moverPestillo(bool abrir) {
  pestillo  = abrir;
  tPestillo = millis();
  aplicarSalidas();
}

void armar(const char* origen) {
  armada  = true;
  tArmado = millis();
  aviso   = Seguridad::AVISO_ARMADA;
  asegurarAccesos();                         // [INTEGRACION] armar = cerrar todo
  publicarEvento("ACCESO", origen, "sistema armado");
  publicarEstado();
}

void desarmar(const char* origen) {
  armada = false;
  silenciar();
  publicarEvento("ACCESO", origen, "sistema desarmado");
  publicarEstado();
}

/* --- Lectura de sensores ------------------------------------------------ */

void leerSensores() {
  uint32_t ahora = millis();

  // MC-38: pull-up externo. Iman cerca (puerta cerrada) = contacto a GND = LOW
  puerta = (digitalRead(PIN_REED) == HIGH);

  // SW-420: pulsa en cada golpe, no se queda fijo. Se engancha la deteccion
  // durante una ventana corta para no perder pulsos entre muestreos.
  bool golpe = (digitalRead(PIN_VIBRA) == LOW);
  if (golpe) {
    tVibraUltima = ahora;
    if (tVibraAlto == 0) tVibraAlto = ahora;
  } else {
    tVibraAlto = 0;
  }
  vibracion = (ahora - tVibraUltima) < MS_VIBRA_VENTANA;

  // PIR
  bool pirAhora = (digitalRead(PIN_PIR) == HIGH);
  if (pirAhora) {
    if (tPirAlto == 0) tPirAlto = ahora;
  } else {
    tPirAlto = 0;
  }
  pir = pirAhora;
}

/* --- Deteccion de fallas de sensor -------------------------------------- */

void revisarFallas() {
  uint32_t ahora = millis();

  // Un PIR sano no se queda en alto diez minutos seguidos.
  bool pirPegado = (tPirAlto != 0) && ((ahora - tPirAlto) > MS_PIR_FALLA);
  if (pirPegado && !fallaPir) {
    fallaPir = true;
    publicarEvento("FALLA", "PIR", "salida fija en alto, posible sensor pegado");
  } else if (!pirPegado && fallaPir) {
    fallaPir = false;
    publicarEvento("FALLA", "PIR", "sensor recuperado");
  }

  // El SW-420 pulsa; si se queda activo un minuto, esta pegado o desconectado.
  bool vibraPegado = (tVibraAlto != 0) && ((ahora - tVibraAlto) > MS_VIBRA_FALLA);
  if (vibraPegado && !fallaVibra) {
    fallaVibra = true;
    publicarEvento("FALLA", "SW-420", "salida fija, posible sensor pegado");
  } else if (!vibraPegado && fallaVibra) {
    fallaVibra = false;
    publicarEvento("FALLA", "SW-420", "sensor recuperado");
  }
}

/* --- Logica de alarma ---------------------------------------------------- */

void evaluarAlarma() {
  if (!armada) return;

  // Margen para que quien arma alcance a salir.
  if ((millis() - tArmado) < MS_SALIDA) return;

  if (puerta)    dispararAlarma("MC-38",  "apertura de puerta con alarma armada");
  if (vibracion) dispararAlarma("SW-420", "golpe detectado en el acceso");
  if (pir)       dispararAlarma("PIR",    "movimiento interior con alarma armada");
}

/* --- Credenciales -------------------------------------------------------- */

void registrarFallo(const char* metodo, const char* credencial) {
  intentos++;
  aviso = Seguridad::AVISO_DENEGADO;
  publicarAcceso(metodo, credencial, "denegado");

  if (intentos >= MAX_INTENTOS) {
    bloqueado = true;
    aviso     = Seguridad::AVISO_BLOQUEADO;
    tBloqueo  = millis();
    intentos  = 0;
    publicarAcceso(metodo, "---", "bloqueado por intentos fallidos");
    publicarEvento("INTRUSION", "teclado", "tres credenciales fallidas seguidas");
  }
}

void validar(const char* metodo, const char* credencial, bool abrirPestillo) {
  if (bloqueado) {
    aviso = Seguridad::AVISO_BLOQUEADO;
    publicarAcceso(metodo, "---", "rechazado, sistema bloqueado");
    return;
  }

  bool ok = false;
  if (strcmp(metodo, "pin") == 0)  ok = (strcmp(credencial, pinValido) == 0);
  if (strcmp(metodo, "rfid") == 0) ok = (strcmp(credencial, UID_AUTORIZADO) == 0);

  if (!ok) {
    registrarFallo(metodo, strcmp(metodo, "pin") == 0 ? "****" : credencial);
    return;
  }

  intentos = 0;
  armada   = false;
  aviso    = Seguridad::AVISO_ACEPTADO;
  silenciar();

  if (abrirPestillo) moverPestillo(true);
  else               abrirCerradura();

  // El PIN nunca viaja en claro al servidor; el UID de la tarjeta si, porque
  // es el identificador con el que el dashboard lo cruza contra PostgreSQL.
  publicarAcceso(metodo, strcmp(metodo, "pin") == 0 ? "****" : credencial,
                 "aceptado");
  publicarEstado();
}

/* --- Teclado ------------------------------------------------------------- */

void atenderTeclado() {
  char t = teclado.getKey();
  if (!t) return;

  // [INTEGRACION] Mapa de teclas acordado para la entrega:
  //   *  armar (con digitos escritos: borrar)   <PIN>#  desarmar y abrir
  //   <PIN>D  pestillo de ventana               A B C  menu del LCD   D  inicio
  switch (t) {
    case '*':
      if (nTecleado > 0) {                     // habia digitos: solo borra
        nTecleado = 0; tecleado[0] = '\0';
      } else if (!armada) {
        armar("teclado");
      }
      break;

    case '#':                                  // confirmar PIN: desarma y abre
      tecleado[nTecleado] = '\0';
      if (nTecleado > 0) validar("pin", tecleado, false);
      nTecleado = 0; tecleado[0] = '\0';
      break;

    case 'D':                                  // PIN + D: pestillo de ventana
      tecleado[nTecleado] = '\0';
      if (nTecleado > 0) validar("pin", tecleado, true);
      else               teclaMenuPendiente = 'D';   // D sola: bienvenida
      nTecleado = 0; tecleado[0] = '\0';
      break;

    case 'A':
    case 'B':
    case 'C':                                  // pantallas de estado del LCD
      teclaMenuPendiente = t;
      break;

    default:
      if (nTecleado < sizeof(tecleado) - 1) {
        tecleado[nTecleado++] = t;
        tecleado[nTecleado]   = '\0';
      }
      break;
  }
}

/* --- Salidas de aviso ---------------------------------------------------- */

void atenderSirena() {
  if (!sirena) { sirenaSalida(false); return; }

  // Patron intermitente: 500 ms encendida, 200 ms apagada.
  uint32_t ciclo = sirenaPulso ? 500 : 200;
  if (millis() - tSirena >= ciclo) {
    tSirena     = millis();
    sirenaPulso = !sirenaPulso;
    sirenaSalida(sirenaPulso);
  }
}

void atenderLed() {
  uint32_t periodo;
  if (alarma)                       periodo = 150;   // rapido: alarma sonando
  else if (bloqueado)               periodo = 250;   // teclado bloqueado
  else if (fallaPir || fallaVibra)  periodo = 1500;  // falla de sensor
  else if (armada)                  periodo = 1000;  // lento: armada
  else                              periodo = 0;     // apagado: desarmada

  if (periodo == 0) {
    digitalWrite(PIN_LED_ESTADO, LOW);
    ledEncendido = false;
    return;
  }
  if (millis() - tParpadeo >= periodo) {
    tParpadeo    = millis();
    ledEncendido = !ledEncendido;
    digitalWrite(PIN_LED_ESTADO, ledEncendido ? HIGH : LOW);
  }
}

void atenderTemporizadores() {
  uint32_t ahora = millis();

  asegurarAccesos();                         // [INTEGRACION]

  if (cerradura && (ahora - tCerradura) >= MS_CERRADURA) {
    cerradura = false;
    aplicarSalidas();
  }
  if (pestillo && (ahora - tPestillo) >= MS_PESTILLO_AUTO) {
    pestillo = false;
    aplicarSalidas();
  }
  if (bloqueado && (ahora - tBloqueo) >= MS_BLOQUEO) {
    bloqueado = false;
    publicarEvento("ACCESO", "teclado", "bloqueo liberado");
  }
}

}  // namespace anonimo

/* ======================================================================== */
/*  INTERFAZ PUBLICA                                                        */
/* ======================================================================== */

void Seguridad::iniciar(PublicarFn publicar, const char* zona) {
  publicarFn = publicar;

  const char* z = (zona && *zona) ? zona : "entrada";
  snprintf(topicoEvento, sizeof(topicoEvento), "casa/%s/evento", z);
  snprintf(topicoEstado, sizeof(topicoEstado), "casa/%s/seguridad/estado", z);

  // GPIO 34-39 no tienen pull-up interno: el MC-38 y el SW-420 llevan una
  // resistencia de 10k a 3V3 en el circuito. Por eso van como INPUT pelado.
  pinMode(PIN_REED,  INPUT);
  pinMode(PIN_VIBRA, INPUT);
  pinMode(PIN_PIR,   INPUT);

  pinMode(PIN_CERRADURA,  OUTPUT);
  pinMode(PIN_SIRENA,     OUTPUT);
  pinMode(PIN_LED_ESTADO, OUTPUT);
  digitalWrite(PIN_CERRADURA,  LOW);
  digitalWrite(PIN_SIRENA,     LOW);
  digitalWrite(PIN_LED_ESTADO, LOW);

  servoPestillo.setPeriodHertz(50);
  servoPestillo.attach(PIN_SERVO, 500, 2400);
  servoPestillo.write(SERVO_CERRADO);

  strncpy(pinValido, PIN_POR_DEFECTO, sizeof(pinValido) - 1);
  pinValido[sizeof(pinValido) - 1] = '\0';

  tVibraUltima = millis() - MS_VIBRA_VENTANA;   // arranca sin vibracion

  Serial.printf("[SEG] Subproceso C listo en zona \"%s\"\n", z);
  publicarEstado();
}

void Seguridad::atender() {
  uint32_t ahora = millis();

  atenderTeclado();          // en cada vuelta: el teclado no espera

  if (ahora - tMuestreo >= MS_MUESTREO) {
    tMuestreo = ahora;
    leerSensores();
    revisarFallas();
    evaluarAlarma();
  }

  atenderTemporizadores();
  atenderSirena();
  atenderLed();

  if (ahora - tEstado >= MS_ESTADO) {
    tEstado = ahora;
    publicarEstado();
  }
}

void Seguridad::aplicarComando(const char* cargaJson) {
  JsonDocument doc;
  if (deserializeJson(doc, cargaJson)) {
    Serial.println("[SEG] JSON invalido, comando descartado");
    return;
  }

  if (doc["alarma"].is<const char*>()) {
    const char* v = doc["alarma"].as<const char*>();
    if      (strcmp(v, "armar")    == 0) armar("dashboard");
    else if (strcmp(v, "desarmar") == 0) desarmar("dashboard");
  }

  if (doc["cerradura"].is<const char*>()) {
    bool abrir = (strcmp(doc["cerradura"].as<const char*>(), "abrir") == 0);
    if (abrir && (armada || alarma)) {           // [INTEGRACION] desarmar primero
      publicarAcceso("dashboard", "remoto", "cerradura rechazada, alarma armada");
    } else {
      if (abrir) abrirCerradura();
      else { cerradura = false; aplicarSalidas(); }
      publicarAcceso("dashboard", "remoto",
                     abrir ? "cerradura abierta" : "cerradura cerrada");
    }
  }

  if (doc["pestillo"].is<const char*>()) {
    bool abrir = (strcmp(doc["pestillo"].as<const char*>(), "abrir") == 0);
    if (abrir && (armada || alarma)) {           // [INTEGRACION] desarmar primero
      publicarAcceso("dashboard", "remoto", "pestillo rechazado, alarma armada");
    } else {
      moverPestillo(abrir);
      publicarAcceso("dashboard", "remoto",
                     abrir ? "pestillo abierto" : "pestillo cerrado");
    }
  }

  if (doc["sirena"].is<const char*>()) {
    if (strcmp(doc["sirena"].as<const char*>(), "silenciar") == 0) silenciar();
  }

  if (doc["rfid"].is<const char*>()) {
    Seguridad::inyectarTarjeta(doc["rfid"].as<const char*>());
  }

  publicarEstado();
}

void Seguridad::inyectarTarjeta(const char* uid) {
  if (!uid || !*uid) return;
  validar("rfid", uid, false);
}

void Seguridad::configurarPin(const char* pin) {
  if (!pin || !*pin) return;
  strncpy(pinValido, pin, sizeof(pinValido) - 1);
  pinValido[sizeof(pinValido) - 1] = '\0';
}

bool Seguridad::presencia()     { return pir; }
bool Seguridad::alarmaArmada()  { return armada; }
bool Seguridad::enAlarma()      { return alarma; }
bool Seguridad::puertaAbierta() { return puerta; }

// [INTEGRACION] Consultas para el LCD del firmware base
char Seguridad::teclaMenu() {
  char t = teclaMenuPendiente;
  teclaMenuPendiente = 0;
  return t;
}
uint8_t Seguridad::digitosTecleados() { return nTecleado; }
bool    Seguridad::tecladoBloqueado() { return bloqueado; }
bool    Seguridad::cerraduraAbierta() { return cerradura; }
bool    Seguridad::pestilloAbierto()  { return pestillo; }
uint8_t Seguridad::segundosSalida() {
  if (!armada) return 0;
  uint32_t pasado = millis() - tArmado;
  return (pasado >= MS_SALIDA) ? 0 : (uint8_t)((MS_SALIDA - pasado + 999) / 1000);
}
Seguridad::Aviso Seguridad::tomarAviso() {
  Aviso a = aviso;
  aviso = AVISO_NINGUNO;
  return a;
}

void Seguridad::estadoJson(char* destino, size_t n) {
  snprintf(destino, n,
    "{\"alarma\":\"%s\",\"en_alarma\":%s,\"puerta\":\"%s\","
    "\"vibracion\":%s,\"presencia\":%s,\"cerradura\":\"%s\","
    "\"pestillo\":\"%s\",\"bloqueado\":%s,"
    "\"falla_pir\":%s,\"falla_vibracion\":%s}",
    armada ? "armada" : "desarmada",
    alarma    ? "true" : "false",
    puerta    ? "abierta" : "cerrada",
    vibracion ? "true" : "false",
    pir       ? "true" : "false",
    cerradura ? "abierta" : "cerrada",
    pestillo  ? "abierto" : "cerrado",
    bloqueado ? "true" : "false",
    fallaPir   ? "true" : "false",
    fallaVibra ? "true" : "false");
}
