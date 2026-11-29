/* ===========================================================================
 *  SUBPROCESO A - Iluminacion  (implementacion)
 *  Grupo 3 - ACO941 - Fase 4 - Integrante 3
 *
 *  Sin delay(): todo por marcas de tiempo, igual que el modulo C.
 *  En Wokwi el LDR sustituye al BH1750 del diseno de produccion.
 * ======================================================================== */

#include "iluminacion.h"
#include <math.h>

/* ----------------------------------------------------------------------- */
/*  PINES                                                                   */
/* ----------------------------------------------------------------------- */
#define PIN_LDR        34   // AO del LDR (ADC1, sirve con Wi-Fi activo)
#define PIN_RELE_LUZ   26

/* ----------------------------------------------------------------------- */
/*  PARAMETROS                                                              */
/* ----------------------------------------------------------------------- */
static const uint32_t MS_MUESTREO = 250;     // lectura del LDR
static const uint32_t MS_ESTADO   = 5000;    // publicacion periodica

/* ----------------------------------------------------------------------- */
/*  ESTADO INTERNO                                                          */
/* ----------------------------------------------------------------------- */
namespace {

Iluminacion::PublicarFn publicarFn = nullptr;
char topicoEvento[64] = "casa/sala/evento";
char topicoEstado[64] = "casa/sala/iluminacion/estado";

float    luxMin     = 50.0f;     // lux_min del contrato
uint32_t ausenciaMs = 10000UL;   // 10 s para la demo (contrato: 5 min)

bool  luz       = false;
bool  manual    = false;   // [INTEGRACION] true = orden del dashboard, sin reglas
float luxActual = NAN;

uint32_t tMuestreo = 0, tEstado = 0, tUltimaPresencia = 0;

/* --- Utilidades --------------------------------------------------------- */

void publicarEvento(const char* origen, const char* detalle) {
  Serial.printf("[ILU] %s: %s\n", origen, detalle);
  if (!publicarFn) return;
  char carga[192];
  snprintf(carga, sizeof(carga),
           "{\"tipo\":\"ILUMINACION\",\"origen\":\"%s\",\"detalle\":\"%s\",\"ts\":%lu}",
           origen, detalle, (unsigned long)(millis() / 1000));
  publicarFn(topicoEvento, carga, false);
}

void publicarEstado() {
  if (!publicarFn) return;
  char carga[128];
  Iluminacion::estadoJson(carga, sizeof(carga));
  publicarFn(topicoEstado, carga, true);     // retenido: el dashboard lo ve al abrir
}

void aplicarSalida() { digitalWrite(PIN_RELE_LUZ, luz ? HIGH : LOW); }

// Conversion documentada por Wokwi para el wokwi-photoresistor-sensor:
// AO = VCC * R_LDR / (R_LDR + 10 k), GAMMA 0.7, RL10 50 k. Como el divisor es
// proporcional a VCC, la cuenta sirve igual a 3.3 V con el ADC de 12 bits.
// Mas luz -> menos resistencia -> menor lectura. Es estimacion, no luxometro.
float calcularLux(int raw) {
  if (raw >= 4095) return 0.0f;           // oscuridad total
  if (raw <= 0)    return 100000.0f;      // saturado
  const float GAMMA = 0.7f, RL10 = 50.0f;
  float rLdr = 10000.0f * raw / (4095.0f - raw);
  return powf(RL10 * 1e3f * powf(10.0f, GAMMA) / rLdr, 1.0f / GAMMA);
}

/* --- Logica ------------------------------------------------------------- */

void evaluar(bool presencia, bool alarmaArmada) {
  uint32_t ahora = millis();
  luxActual = calcularLux(analogRead(PIN_LDR));
  if (manual) return;                     // [INTEGRACION] manda el dashboard

  bool presenciaUtil = presencia && !alarmaArmada;
  bool antes = luz;

  if (presenciaUtil) {
    tUltimaPresencia = ahora;
    if (!luz && luxActual < luxMin) luz = true;     // anti-bucle: solo enciende
  } else if (luz && (ahora - tUltimaPresencia >= ausenciaMs)) {
    luz = false;
  }

  if (luz == antes) return;

  aplicarSalida();
  char detalle[80];
  if (luz) {
    snprintf(detalle, sizeof(detalle), "luz encendida, %.0f lux < %.0f",
             luxActual, luxMin);
    publicarEvento("PIR", detalle);
  } else {
    snprintf(detalle, sizeof(detalle), "luz apagada, %lu s sin presencia%s",
             (unsigned long)(ausenciaMs / 1000),
             alarmaArmada ? " (alarma armada)" : "");
    publicarEvento("temporizador", detalle);
  }
  publicarEstado();
}

}  // namespace anonimo

/* ======================================================================== */
/*  INTERFAZ PUBLICA                                                        */
/* ======================================================================== */

void Iluminacion::iniciar(PublicarFn publicar, const char* zona) {
  publicarFn = publicar;

  const char* z = (zona && *zona) ? zona : "sala";
  snprintf(topicoEvento, sizeof(topicoEvento), "casa/%s/evento", z);
  snprintf(topicoEstado, sizeof(topicoEstado), "casa/%s/iluminacion/estado", z);

  pinMode(PIN_LDR, INPUT);
  pinMode(PIN_RELE_LUZ, OUTPUT);
  luz = false;
  aplicarSalida();                       // estado seguro al arrancar

  tUltimaPresencia = millis();

  Serial.printf("[ILU] Subproceso A listo en zona \"%s\" | luz < %.0f lux | ausencia %lu s\n",
                z, luxMin, (unsigned long)(ausenciaMs / 1000));
  publicarEstado();
}

void Iluminacion::atender(bool presencia, bool alarmaArmada) {
  uint32_t ahora = millis();

  if (ahora - tMuestreo >= MS_MUESTREO) {
    tMuestreo = ahora;
    evaluar(presencia, alarmaArmada);
  }
  if (ahora - tEstado >= MS_ESTADO) {
    tEstado = ahora;
    publicarEstado();
  }
}

void Iluminacion::configurar(float nLuxMin, uint32_t nAusenciaMs) {
  luxMin     = nLuxMin;
  ausenciaMs = nAusenciaMs;
  Serial.printf("[ILU] Config: lux_min=%.0f ausencia=%lu s\n",
                luxMin, (unsigned long)(ausenciaMs / 1000));
}

// [INTEGRACION] Orden del dashboard. Se aplica al instante y se publica.
void Iluminacion::comando(int8_t modo) {
  if (modo < 0) {
    manual = false;
    tUltimaPresencia = millis();          // el temporizador de ausencia arranca ya
    publicarEvento("dashboard", "modo automatico");
  } else {
    manual = true;
    luz = (modo == 1);
    aplicarSalida();
    publicarEvento("dashboard", luz ? "luz encendida (manual)" : "luz apagada (manual)");
  }
  publicarEstado();
}

bool  Iluminacion::modoManual() { return manual; }
bool  Iluminacion::encendida() { return luz; }
float Iluminacion::lux()       { return luxActual; }

void Iluminacion::estadoJson(char* destino, size_t n) {
  snprintf(destino, n, "{\"luz\":\"%s\",\"modo\":\"%s\",\"lux\":%.0f,\"lux_min\":%.0f}",
           luz ? "ON" : "OFF", manual ? "MANUAL" : "AUTO",
           isfinite(luxActual) ? luxActual : 0.0f,
           luxMin);
}
