/* ===========================================================================
 *  SUBPROCESO B - Climatizacion
 *  Proyecto domotico ACO941 - Grupo 3 - Fase 4
 *  Responsable: Integrante 3
 *
 *  Este modulo es autocontenido: lee el DHT22, maneja el rele del
 *  ventilador y el SSR del aire, y entrega los eventos ya formateados. NO
 *  abre Wi-Fi ni habla con el broker; recibe una funcion de publicacion al
 *  arrancar (misma idea que seguridad.h del Integrante 4).
 *
 *  COMO SE INTEGRA:
 *
 *      #include "climatizacion.h"
 *
 *      void setup() { ... Climatizacion::iniciar(publicarMqtt, "sala"); }
 *      void loop()  { ... Climatizacion::atender(); }
 *
 *  REGLAS (escalonadas: primero ventilador, si no alcanza, aire):
 *   - Ventilador: enciende con T >= t_on (26 C), apaga con T <= t_off (24 C).
 *   - Aire (SSR): enciende con T >= t_ac (28 C), apaga con T <= t_ac - 2
 *     (26 C). El ventilador sigue encendido mientras el aire trabaja.
 *   - Entre los dos umbrales de cada salida se conserva el estado
 *     (histeresis de 2 C: evita que el rele oscile).
 *   - Lectura invalida del DHT22 -> ambos apagados (modo seguro) y evento
 *     FALLA; al recuperarse se publica "sensor recuperado".
 * ======================================================================== */

#ifndef CLIMATIZACION_H
#define CLIMATIZACION_H

#include <Arduino.h>

namespace Climatizacion {

  // Misma firma que Seguridad::PublicarFn, para usar una sola funcion.
  typedef void (*PublicarFn)(const char* topico, const char* carga, bool retener);

  /* --- Ciclo de vida --------------------------------------------------- */

  // Configura pines, apaga las salidas e inicia el DHT22. "zona" arma:
  // casa/<zona>/evento y casa/<zona>/climatizacion/estado
  void iniciar(PublicarFn publicar, const char* zona);

  // Llamar en cada vuelta del loop(). No bloquea en ningun caso.
  void atender();

  /* --- Parametros (los fijara casa/config: t_on, t_off, t_ac) ----------- */

  // Se rechaza si no se cumple t_off < t_on < t_ac.
  void configurar(float tEncendido, float tApagado, float tAire);

  /* --- [INTEGRACION] Ordenes del dashboard (casa/<zona>/cmd) ------------ */
  // modo: 1 = ON manual, 0 = OFF manual, -1 = volver a AUTO (reglas de arriba).
  // Una salida en manual ignora las reglas (tambien la del aire con ventilador).
  void    comandoVentilador(int8_t modo);
  void    comandoAire(int8_t modo);
  int8_t  modoVentilador();   // -1 = AUTO, 0/1 = manual OFF/ON
  int8_t  modoAire();

  /* --- Consultas para los otros subprocesos ---------------------------- */

  bool  ventiladorEncendido();
  bool  aireEncendido();
  bool  sensorOk();
  float temperatura();      // NAN si el DHT22 falla
  float humedad();          // NAN si el DHT22 falla

  void estadoJson(char* destino, size_t n);

}  // namespace Climatizacion

#endif  // CLIMATIZACION_H
