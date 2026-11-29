/* ===========================================================================
 *  FIRMWARE INTEGRADO - Subprocesos A, B y C
 *  Proyecto domotico ACO941 - Grupo 3 - Fase 4
 *
 *    A Iluminacion         -> iluminacion.h   / iluminacion.cpp    (Int. 3)
 *    B Climatizacion       -> climatizacion.h / climatizacion.cpp  (Int. 3)
 *    C Seguridad y acceso  -> seguridad.h     / seguridad.cpp      (Int. 4)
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
 *  Pendiente (Parte 3): Subproceso D, Wi-Fi + MQTT con el prefijo del grupo.
 *  Mientras tanto, publicarLocal() ocupa el lugar de mqtt.publish().
 *
 *  Archivos en el mismo proyecto de Wokwi:
 *    sketch.ino  iluminacion.h  iluminacion.cpp  climatizacion.h
 *    climatizacion.cpp  seguridad.h  seguridad.cpp  diagram.json  libraries.txt
 * ======================================================================== */

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include "seguridad.h"
#include "iluminacion.h"
#include "climatizacion.h"

/* --- Zonas (forman los topicos casa/<zona>/...) ------------------------- */
const char* ZONA_AMBIENTE  = "sala";      // A y B
const char* ZONA_SEGURIDAD = "entrada";   // C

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

/* --- Publicacion (provisional hasta la Parte 3) ------------------------- */
// Los tres modulos reciben esta misma funcion. Sin MQTT no envia nada: los
// eventos ya salen por Serial con [ILU], [CLI] y [SEG].
void publicarLocal(const char* topico, const char* carga, bool retener) {
  (void)topico; (void)carga; (void)retener;
  // Parte 3: if (mqtt.connected()) mqtt.publish(topico, carga, retener);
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
  snprintf(l2, 17, "Vent:%-3s AA:%s",
           Climatizacion::ventiladorEncendido() ? "ON" : "OFF",
           Climatizacion::aireEncendido()       ? "ON" : "OFF");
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
  Seguridad::iniciar(publicarLocal, ZONA_SEGURIDAD);
  Iluminacion::iniciar(publicarLocal, ZONA_AMBIENTE);
  Climatizacion::iniciar(publicarLocal, ZONA_AMBIENTE);
  tSaludo = millis();

  Serial.println("\nTeclado:  * = armar        1223 # = desarmar y abrir");
  Serial.println("          1223 D = pestillo  A/B/C = ver estado  D = clima");
  Serial.println("Tarjeta valida (boton azul): A1B2C3D4\n");
}

void loop() {
  Seguridad::atender();                                   // C
  Iluminacion::atender(Seguridad::presencia(),            // A
                       Seguridad::alarmaArmada());
  Climatizacion::atender();                               // B

  atenderBotonRfid();                                     // solo simulacion
  atenderMenu();
  actualizarLcd();
}
