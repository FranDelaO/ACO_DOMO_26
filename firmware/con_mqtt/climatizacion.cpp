/* ===========================================================================
 *  SUBPROCESO B - Climatizacion  (implementacion)
 *  Grupo 3 - ACO941 - Fase 4 - Integrante 3
 *
 *  Sin delay(): todo por marcas de tiempo, igual que el modulo C.
 *  El DHT22 va en el GPIO 15 (el 25 lo usa la fila 3 del teclado del C).
 * ======================================================================== */

#include "climatizacion.h"
#include <DHT.h>
#include <math.h>

/* ----------------------------------------------------------------------- */
/*  PINES                                                                   */
/* ----------------------------------------------------------------------- */
#define PIN_DHT         15
#define PIN_RELE_VENT   27
#define PIN_SSR_AIRE    14

/* ----------------------------------------------------------------------- */
/*  PARAMETROS                                                              */
/* ----------------------------------------------------------------------- */
static const uint32_t MS_MUESTREO = 2000;    // el DHT22 no admite menos
static const uint32_t MS_ESTADO   = 5000;    // publicacion periodica
static const float    HISTERESIS  = 2.0f;    // del aire: apaga en t_ac - 2

/* ----------------------------------------------------------------------- */
/*  ESTADO INTERNO                                                          */
/* ----------------------------------------------------------------------- */
namespace {

DHT dht(PIN_DHT, DHT22);

Climatizacion::PublicarFn publicarFn = nullptr;
char topicoEvento[64] = "casa/sala/evento";
char topicoEstado[64] = "casa/sala/climatizacion/estado";

float tEncendido = 26.0f;    // t_on : ventilador ON
float tApagado   = 24.0f;    // t_off: ventilador OFF
float tAire      = 28.0f;    // t_ac : aire ON (OFF en t_ac - 2)

bool  vent = false, aire = false, okDht = false, primeraLectura = true;

// [INTEGRACION] Lo que dicen las reglas (con su histeresis) y las ordenes
// del dashboard: -1 = AUTO, 0 = OFF manual, 1 = ON manual.
bool   ventAuto = false, aireAuto = false;
int8_t manVent  = -1,    manAire  = -1;
float temp = NAN, hum = NAN;

uint32_t tMuestreo = 0, tEstado = 0;

/* --- Utilidades --------------------------------------------------------- */

void publicarEvento(const char* tipo, const char* origen, const char* detalle) {
  Serial.printf("[CLI] %s/%s: %s\n", tipo, origen, detalle);
  if (!publicarFn) return;
  char carga[192];
  snprintf(carga, sizeof(carga),
           "{\"tipo\":\"%s\",\"origen\":\"%s\",\"detalle\":\"%s\",\"ts\":%lu}",
           tipo, origen, detalle, (unsigned long)(millis() / 1000));
  publicarFn(topicoEvento, carga, false);
}

void publicarEstado() {
  if (!publicarFn) return;
  char carga[256];
  Climatizacion::estadoJson(carga, sizeof(carga));
  publicarFn(topicoEstado, carga, true);     // retenido: el dashboard lo ve al abrir
}

void aplicarSalidas() {
  digitalWrite(PIN_RELE_VENT, vent ? HIGH : LOW);
  digitalWrite(PIN_SSR_AIRE,  aire ? HIGH : LOW);
}

// Avisa de un cambio en una salida, con la temperatura que lo provoco.
void avisarCambio(const char* salida, bool on, bool porOrden) {
  char detalle[80];
  if (porOrden)   snprintf(detalle, sizeof(detalle), "%s %s (manual)",
                           salida, on ? "encendido" : "apagado");
  else if (okDht) snprintf(detalle, sizeof(detalle), "%s %s, T=%.1f C",
                           salida, on ? "encendido" : "apagado", temp);
  else            snprintf(detalle, sizeof(detalle), "%s apagado por falla del sensor", salida);
  publicarEvento("CLIMATIZACION", porOrden ? "dashboard" : "DHT22", detalle);
}

// [INTEGRACION] Junta reglas y ordenes en las salidas reales.
void combinar() {
  bool antesVent = vent, antesAire = aire;
  aire = (manAire >= 0) ? (manAire == 1) : aireAuto;
  vent = (manVent >= 0) ? (manVent == 1) : (ventAuto || aire);  // aire con ventilador
  aplicarSalidas();
  if (vent != antesVent) avisarCambio("ventilador", vent, manVent >= 0);
  if (aire != antesAire) avisarCambio("aire", aire, manAire >= 0);
  if (vent != antesVent || aire != antesAire) publicarEstado();
}

/* --- Logica ------------------------------------------------------------- */

void evaluar() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  bool valido = isfinite(t) && isfinite(h) &&
                t >= -40 && t <= 80 && h >= 0 && h <= 100;

  if (!valido) {
    if (okDht || primeraLectura) {
      publicarEvento("FALLA", "DHT22", "lectura invalida, clima en modo seguro");
    }
    okDht = false;
    temp  = NAN;
    hum   = NAN;
    ventAuto = false;                 // politica del Int. 3: seguro ante fallo
    aireAuto = false;                 // (una orden manual del dashboard se respeta)
  } else {
    if (!okDht && !primeraLectura) {
      publicarEvento("FALLA", "DHT22", "sensor recuperado");
    }
    okDht = true;
    temp  = t;
    hum   = h;

    // Etapa 1: ventilador
    if (temp >= tEncendido)    ventAuto = true;
    else if (temp <= tApagado) ventAuto = false;

    // Etapa 2: aire, solo si el ventilador no alcanza
    if (temp >= tAire)                    aireAuto = true;
    else if (temp <= tAire - HISTERESIS)  aireAuto = false;

    if (aireAuto) ventAuto = true;    // el aire siempre trabaja con ventilador
  }
  primeraLectura = false;

  combinar();
}

}  // namespace anonimo

/* ======================================================================== */
/*  INTERFAZ PUBLICA                                                        */
/* ======================================================================== */

void Climatizacion::iniciar(PublicarFn publicar, const char* zona) {
  publicarFn = publicar;

  const char* z = (zona && *zona) ? zona : "sala";
  snprintf(topicoEvento, sizeof(topicoEvento), "casa/%s/evento", z);
  snprintf(topicoEstado, sizeof(topicoEstado), "casa/%s/climatizacion/estado", z);

  pinMode(PIN_RELE_VENT, OUTPUT);
  pinMode(PIN_SSR_AIRE,  OUTPUT);
  vent = aire = false;
  aplicarSalidas();                     // estado seguro al arrancar

  dht.begin();
  tMuestreo = millis() - MS_MUESTREO + 1000;   // primera lectura al segundo

  Serial.printf("[CLI] Subproceso B listo en zona \"%s\" | ventilador %.0f/%.0f C | aire %.0f/%.0f C\n",
                z, tEncendido, tApagado, tAire, tAire - HISTERESIS);
  publicarEstado();
}

void Climatizacion::atender() {
  uint32_t ahora = millis();

  if (ahora - tMuestreo >= MS_MUESTREO) {
    tMuestreo = ahora;
    evaluar();
  }
  if (ahora - tEstado >= MS_ESTADO) {
    tEstado = ahora;
    publicarEstado();
  }
}

void Climatizacion::configurar(float nTOn, float nTOff, float nTAire) {
  if (!(nTOff < nTOn && nTOn < nTAire)) {
    Serial.println("[CLI] Config rechazada: debe cumplirse t_off < t_on < t_ac");
    return;
  }
  tEncendido = nTOn;
  tApagado   = nTOff;
  tAire      = nTAire;
  Serial.printf("[CLI] Config: t_on=%.1f t_off=%.1f t_ac=%.1f\n",
                tEncendido, tApagado, tAire);
}

// [INTEGRACION] Ordenes del dashboard: se aplican al instante.
void Climatizacion::comandoVentilador(int8_t modo) {
  manVent = (modo < 0) ? -1 : (modo ? 1 : 0);
  if (modo < 0) publicarEvento("CLIMATIZACION", "dashboard", "ventilador en automatico");
  combinar();
  publicarEstado();
}

void Climatizacion::comandoAire(int8_t modo) {
  manAire = (modo < 0) ? -1 : (modo ? 1 : 0);
  if (modo < 0) publicarEvento("CLIMATIZACION", "dashboard", "aire en automatico");
  combinar();
  publicarEstado();
}

int8_t Climatizacion::modoVentilador() { return manVent; }
int8_t Climatizacion::modoAire()       { return manAire; }

bool  Climatizacion::ventiladorEncendido() { return vent; }
bool  Climatizacion::aireEncendido()       { return aire; }
bool  Climatizacion::sensorOk()            { return okDht; }
float Climatizacion::temperatura()         { return temp; }
float Climatizacion::humedad()             { return hum; }

void Climatizacion::estadoJson(char* destino, size_t n) {
  // Sin lectura valida se manda null: "nan" no es JSON valido.
  char sTemp[12] = "null", sHum[12] = "null";
  if (okDht) {
    snprintf(sTemp, sizeof(sTemp), "%.1f", temp);
    snprintf(sHum,  sizeof(sHum),  "%.0f", hum);
  }
  snprintf(destino, n,
    "{\"ventilador\":\"%s\",\"ac\":\"%s\",\"temp\":%s,\"hum\":%s,"
    "\"dht_ok\":%s,\"t_on\":%.1f,\"t_off\":%.1f,\"t_ac\":%.1f,"
    "\"modo_ventilador\":\"%s\",\"modo_ac\":\"%s\"}",
    vent ? "ON" : "OFF", aire ? "ON" : "OFF",
    sTemp, sHum, okDht ? "true" : "false", tEncendido, tApagado, tAire,
    manVent >= 0 ? "MANUAL" : "AUTO", manAire >= 0 ? "MANUAL" : "AUTO");
}
