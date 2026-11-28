# Subproceso C — Seguridad y control de acceso

Grupo 3 · ACO941 · Fase 4 · **Integrante 4**
Cubre los criterios C1 (integración de hardware y programación) y C4 (simulación).

## Las nueve tareas y dónde está cada una

| # | Tarea | Dónde |
|---|---|---|
| 1 | Sensor magnético MC-38 en puerta o ventana | `seguridad.cpp` → `leerSensores()`, GPIO 35 |
| 2 | Sensor de vibración SW-420 para intentos de forzar | `leerSensores()`, GPIO 36, con ventana antirrebote |
| 3 | PIR en modo alarma: armada detecta intrusos, desarmada controla luz | `evaluarAlarma()` y `Seguridad::presencia()` |
| 4 | Teclado matricial: PIN para armar, desarmar y abrir | `atenderTeclado()` |
| 5 | Lector RFID RC522 por SPI | `Seguridad::inyectarTarjeta()`, ver nota abajo |
| 6 | Cerradura solenoide (relé) y servo del pestillo | `abrirCerradura()` y `moverPestillo()` |
| 7 | Sirena o buzzer y LED de estado | `atenderSirena()` y `atenderLed()` |
| 8 | Publicar eventos en `casa/<zona>/evento` | `publicarEvento()`, contrato en `docs/` |
| 9 | Tabla de pines | `docs/pines-subproceso-c.md` |

## Qué hay en el repositorio

```
firmware/subproceso_c/     El modulo que entrego al Integrante 6
  seguridad.h              Interfaz publica
  seguridad.cpp            Implementacion
firmware/prueba_c/         Banco de pruebas, para demostrar C por separado
  prueba_c.ino
  diagram.json
  libraries.txt
docs/
  pines-subproceso-c.md    Tarea 9
  contrato-eventos-c.md    Para los Integrantes 5 y 6
```

## Cómo lo integra el Integrante 6

El módulo no abre Wi-Fi ni habla con el broker: recibe una función que sabe publicar y se encarga de todo lo demás.

```cpp
#include "seguridad.h"

void publicarMqtt(const char* t, const char* c, bool r) {
  mqtt.publish(t, c, r);
}

void setup() {
  // ... Wi-Fi y MQTT ...
  Seguridad::configurarPin(pinLeidoDeNvs);      // opcional
  Seguridad::iniciar(publicarMqtt, "entrada");
}

void loop() {
  mqtt.loop();
  Seguridad::atender();                          // todo el Subproceso C
}

// en el callback MQTT:
if (strstr(topico, "/seguridad/cmd")) Seguridad::aplicarComando(texto);
```

Nada en el módulo bloquea: no hay un solo `delay()` en el camino normal, así que el firmware base puede seguir atendiendo Wi-Fi mientras suena la sirena.

## Para el Integrante 3 (Subprocesos A y B)

El PIR es el mismo sensor físico para los dos. En lugar de leer el pin otra vez:

```cpp
if (Seguridad::presencia()) { /* lógica de iluminación */ }
```

Una sola lectura, un solo filtrado, y ninguna posibilidad de que los dos subprocesos interpreten el sensor distinto.

## El RFID en Wokwi

Wokwi no tiene el RC522. La salida fue aislar el lector detrás de un único punto de entrada, `Seguridad::inyectarTarjeta(uid)`, al que llegan tres caminos: un botón en el banco de pruebas, el comando `{"rfid":"..."}` desde el dashboard, y el lector real por SPI cuando haya hardware. **La lógica de validación es exactamente la misma en los tres casos**, así que lo que se demuestra en simulación es lo que correría con la placa.

Eso es lo que conviene decir en la defensa: no se omitió el RFID, se abstrajo.

## Probar el Subproceso C por separado

1. Crear un proyecto ESP32 en [wokwi.com](https://wokwi.com).
2. Pegar `prueba_c.ino` en `sketch.ino` y `diagram.json` en su pestaña.
3. Crear dos archivos más en el mismo proyecto: `seguridad.h` y `seguridad.cpp`.
4. Crear `libraries.txt` con su contenido.
5. Ejecutar.

### Teclado

| Tecla | Acción |
|---|---|
| `A` | Armar la alarma |
| `<PIN>#` | Desarmar y abrir la cerradura |
| `<PIN>B` | Abrir el pestillo de la ventana |
| `*` | Borrar lo tecleado |

PIN de prueba: `2468`. Tarjeta válida: `A1B2C3D4` (botón azul).

### Demostración de 90 segundos

1. Pulsar `A`. El LED verde parpadea lento: armada.
2. Esperar los 20 segundos de margen de salida.
3. Mover el interruptor del MC-38. Suena la sirena y el LED parpadea rápido.
4. Teclear `2468#`. Se silencia, el LED se apaga y el LED naranja de la cerradura enciende 5 segundos.
5. Pulsar el botón azul. Se repite el acceso, ahora por tarjeta.
6. Teclear `1111#` tres veces. Al tercer intento el teclado se bloquea 30 segundos y se publica un evento de intrusión.

En el monitor serie se ven todos los eventos; con `mosquitto_sub -t 'casa/#' -v` se ven llegando al servidor.

## Verificar que los eventos llegan

```bash
mosquitto_sub -h localhost -u esp32 -P CLAVE -t 'casa/+/evento' -v
mosquitto_sub -h localhost -u esp32 -P CLAVE -t 'casa/+/seguridad/estado' -v
```

Y para probar un comando desde el servidor:

```bash
mosquitto_pub -h localhost -u esp32 -P CLAVE \
  -t 'casa/entrada/seguridad/cmd' -m '{"alarma":"armar"}'
```
