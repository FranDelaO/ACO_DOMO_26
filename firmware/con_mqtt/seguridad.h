/* ===========================================================================
 *  SUBPROCESO C - Seguridad y control de acceso
 *  Proyecto domotico ACO941 - Grupo 3 - Fase 4
 *  Responsable: Integrante 4
 *
 *  Este modulo es autocontenido: lee sus sensores, maneja sus actuadores y
 *  entrega los eventos ya formateados. NO abre la conexion Wi-Fi ni habla con
 *  el broker; eso es del firmware base (Integrante 6), que le pasa una funcion
 *  de publicacion al arrancar.
 *
 *  COMO SE INTEGRA (Integrante 6, tres lineas):
 *
 *      #include "seguridad.h"
 *
 *      void publicarMqtt(const char* t, const char* c, bool r) {
 *        mqtt.publish(t, c, r);
 *      }
 *
 *      void setup() {  ...  Seguridad::iniciar(publicarMqtt, "entrada"); }
 *      void loop()  {  ...  Seguridad::atender(); }
 *
 *      // y en el callback MQTT, para los comandos del dashboard:
 *      if (strstr(topico, "/seguridad/cmd")) Seguridad::aplicarComando(texto);
 *
 *  PARA EL SUBPROCESO A (Integrante 3):
 *      El PIR es compartido. En lugar de leer el pin otra vez, llamar a
 *      Seguridad::presencia(), que ya trae la lectura filtrada y respeta el
 *      modo alarma. Asi un solo sensor sirve a los dos subprocesos sin que
 *      ninguno pise al otro.
 * ======================================================================== */

#ifndef SEGURIDAD_H
#define SEGURIDAD_H

#include <Arduino.h>

namespace Seguridad {

  // Firma de la funcion que el firmware base presta para publicar en MQTT.
  typedef void (*PublicarFn)(const char* topico, const char* carga, bool retener);

  /* --- Ciclo de vida --------------------------------------------------- */

  // Configura pines, servo y teclado. "zona" se usa para armar los topicos:
  // casa/<zona>/evento y casa/<zona>/seguridad/estado
  void iniciar(PublicarFn publicar, const char* zona);

  // Llamar en cada vuelta del loop(). No bloquea en ningun caso.
  void atender();

  /* --- Entradas desde el servidor -------------------------------------- */

  // Comando JSON recibido en casa/<zona>/seguridad/cmd
  //   {"alarma":"armar"}      {"alarma":"desarmar"}
  //   {"cerradura":"abrir"}   {"cerradura":"cerrar"}
  //   {"pestillo":"abrir"}    {"pestillo":"cerrar"}
  //   {"sirena":"silenciar"}
  //   {"rfid":"A1B2C3D4"}     <- tarjeta simulada desde el dashboard
  void aplicarComando(const char* cargaJson);

  // Inyecta un UID de tarjeta como si lo hubiera leido el RC522.
  // Es el punto unico por donde entra el RFID, venga del lector real, del
  // dashboard o del boton de prueba en Wokwi.
  void inyectarTarjeta(const char* uid);

  // El PIN lo guarda el Integrante 6 en NVS y lo inyecta aqui al arrancar.
  // Sin esta llamada se usa el PIN por defecto.
  void configurarPin(const char* pin);

  /* --- Consultas para los otros subprocesos ---------------------------- */

  bool presencia();      // PIR filtrado, para el Subproceso A
  bool alarmaArmada();
  bool enAlarma();
  bool puertaAbierta();

  // Estado completo en JSON, por si el firmware base quiere publicarlo junto
  // con el de los otros subprocesos en un solo mensaje.
  void estadoJson(char* destino, size_t n);

  /* --- Para la pantalla LCD del firmware base -------------------------- */
  // [INTEGRACION] Teclado:  *  = armar (o borrar si hay digitos escritos)
  //                         <PIN> #  = desarmar y abrir cerradura
  //                         <PIN> D  = abrir pestillo de ventana
  //                         A B C    = ver estado de A, B o C en el LCD
  //                         D solo   = volver al clima (pantalla por defecto)
  // El teclado sigue siendo del modulo C; las teclas de menu se entregan
  // aqui para que el LCD no tenga que leer el teclado por su cuenta.

  char    teclaMenu();          // 'A' 'B' 'C' 'D' pendiente, o 0 (se borra al leer)
  uint8_t digitosTecleados();   // para mostrar **** mientras se escribe el PIN
  bool    tecladoBloqueado();   // bloqueado por intentos fallidos
  bool    cerraduraAbierta();
  bool    pestilloAbierto();    // con la alarma armada o sonando siempre es false
  uint8_t segundosSalida();     // margen que queda tras armar (0 = ya vigila)

  enum Aviso : uint8_t {
    AVISO_NINGUNO, AVISO_ACEPTADO, AVISO_DENEGADO, AVISO_BLOQUEADO, AVISO_ARMADA
  };
  Aviso tomarAviso();           // ultimo resultado, se entrega una sola vez

}  // namespace Seguridad

#endif  // SEGURIDAD_H
