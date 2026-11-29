/* ===========================================================================
 *  SUBPROCESO A - Iluminacion
 *  Proyecto domotico ACO941 - Grupo 3 - Fase 4
 *  Responsable: Integrante 3
 *
 *  Este modulo es autocontenido: lee el LDR, maneja el rele de la luz y
 *  entrega los eventos ya formateados. NO abre Wi-Fi ni habla con el broker;
 *  eso es del firmware base (Integrante 6), que le pasa una funcion de
 *  publicacion al arrancar (misma idea que seguridad.h del Integrante 4).
 *
 *  El PIR NO se lee aqui: es compartido con el Subproceso C. El sketch
 *  principal entrega Seguridad::presencia() y Seguridad::alarmaArmada().
 *
 *  COMO SE INTEGRA:
 *
 *      #include "iluminacion.h"
 *
 *      void setup() { ... Iluminacion::iniciar(publicarMqtt, "sala"); }
 *      void loop()  { ... Iluminacion::atender(Seguridad::presencia(),
 *                                              Seguridad::alarmaArmada()); }
 *
 *  REGLAS:
 *   - Presencia + lux < lux_min -> enciende.
 *   - Con la luz ya encendida no se vuelve a evaluar el lux (anti-bucle:
 *     con un sensor real el propio foco subiria la lectura y lo apagaria).
 *   - Sin presencia durante "ausencia" -> apaga.
 *   - Con la alarma armada el PIR es de seguridad: la luz no lo sigue.
 * ======================================================================== */

#ifndef ILUMINACION_H
#define ILUMINACION_H

#include <Arduino.h>

namespace Iluminacion {

  // Misma firma que Seguridad::PublicarFn, para usar una sola funcion.
  typedef void (*PublicarFn)(const char* topico, const char* carga, bool retener);

  /* --- Ciclo de vida --------------------------------------------------- */

  // Configura pines y apaga el rele. "zona" arma los topicos:
  // casa/<zona>/evento y casa/<zona>/iluminacion/estado
  void iniciar(PublicarFn publicar, const char* zona);

  // Llamar en cada vuelta del loop(). No bloquea en ningun caso.
  void atender(bool presencia, bool alarmaArmada);

  /* --- Parametros (los fijara casa/config: lux_min, ausencia_min) ------- */

  void configurar(float luxMin, uint32_t ausenciaMs);

  /* --- [INTEGRACION] Ordenes del dashboard (casa/<zona>/cmd) ------------ */
  // modo: 1 = ON manual, 0 = OFF manual, -1 = volver a AUTO (reglas de arriba)
  void comando(int8_t modo);
  bool modoManual();

  /* --- Consultas para los otros subprocesos ---------------------------- */

  bool  encendida();
  float lux();              // estimacion a partir del LDR

  void estadoJson(char* destino, size_t n);

}  // namespace Iluminacion

#endif  // ILUMINACION_H
