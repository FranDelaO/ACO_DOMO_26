# Tabla de pines — Subproceso C (seguridad y control de acceso)

Grupo 3 · ACO941 · Fase 4 · Integrante 4
Placa: ESP32 DevKit v1

## Pines que reclama el Subproceso C

| Componente | GPIO | Dirección | Notas |
|---|---|---|---|
| Sensor magnético MC-38 (puerta) | 35 | Entrada | Pull-up externo de 10 kΩ a 3V3. LOW = cerrada |
| Sensor de vibración SW-420 | 36 | Entrada | Pull-up externo de 10 kΩ a 3V3. Pulsa en cada golpe |
| PIR HC-SR501 | 39 | Entrada | **Compartido con el Subproceso A** |
| Teclado 4×4, filas | 32, 33, 25, 13 | Bidireccional | La librería Keypad necesita escribir y leer |
| Teclado 4×4, columnas | 23, 19, 18, 5 | Bidireccional | |
| Relé de la cerradura solenoide | 12 | Salida | Activo en alto. Ver advertencia abajo |
| Servo del pestillo de ventana | 16 | Salida PWM | 0° cerrado, 90° abierto |
| Sirena / buzzer | 17 | Salida | Patrón intermitente 500 ms / 200 ms |
| LED de estado | 2 | Salida | LED integrado de la placa |

Total: 15 pines, de los cuales 3 son de entrada exclusiva.

## Dos decisiones que conviene poder explicar

### Por qué los sensores van en GPIO 34–39

El ESP32 DevKit v1 tiene 19 pines bidireccionales y 4 de entrada exclusiva (34, 35, 36, 39). Sumando los tres subprocesos, la demanda de pines bidireccionales supera lo disponible: solo el teclado 4×4 consume ocho.

Al mover el MC-38, el SW-420 y el PIR a los pines de entrada exclusiva se liberan tres pines bidireccionales para los relés y el servo de los otros subprocesos. El costo es que **esos pines no tienen resistencia de pull-up interna**, así que el MC-38 y el SW-420 llevan una de 10 kΩ en el circuito. El PIR no la necesita porque su salida empuja activamente los dos niveles.

### Por qué el PIR es compartido

El Subproceso A lo usa para encender la luz y el C para detectar intrusos; es el mismo sensor físico. En lugar de cablearlo dos veces, el módulo de seguridad lo lee y lo expone:

```cpp
if (Seguridad::presencia()) { /* lógica de iluminación */ }
```

Así hay una sola lectura, un solo filtrado y ninguna posibilidad de que los dos subprocesos interpreten el sensor de forma distinta.

## Advertencias para hardware real

**GPIO 12 es un pin de arranque (MTDI).** Si está en alto cuando la placa arranca, el ESP32 configura mal el voltaje de la memoria flash. El relé de la cerradura va aquí porque en reposo queda en bajo, que es el estado seguro. Con un módulo de relé activo en bajo habría que moverlo a otro pin.

**El RC522 no cabe junto al teclado.** El lector necesita SPI (SCK 18, MISO 19, MOSI 23, SS 5, RST 4) y esos cuatro primeros son justamente las columnas del teclado. En la simulación no se presenta el conflicto porque Wokwi no tiene RC522, pero con hardware real hay que elegir una de tres salidas: pasar a un teclado 4×3 y reubicar, poner el teclado en un expansor I2C PCF8574, o usar una placa con más pines. Queda documentado como limitación conocida.

## Pines que el Subproceso C NO usa

Libres para los Subprocesos A y B: 4, 14, 15, 26, 27, 34, y el bus I2C en 21 y 22, que es compartido y no cuenta como ocupado.

El banco de pruebas usa además el GPIO 4 para un botón que simula la tarjeta RFID y el bus I2C para un LCD. Ambos son solo del banco: en el firmware integrado desaparecen y esos pines quedan para el Subproceso A.

## Verificado en Wokwi el 28 de noviembre

El banco de pruebas se compiló y ejecutó en Wokwi. Resultado del monitor serie:

```
=== Banco de pruebas - Subproceso C - Grupo 3 ===
[WIFI] IP: 10.10.0.2
[MQTT] Conectando a broker.hivemq.com ... conectado
[SEG] Subproceso C listo en zona "entrada"
[PRUEBA] Tarjeta acercada al lector
[SEG] ACCESO rfid A1B2C3D4 -> aceptado
```

Dos defectos encontrados y corregidos en esa prueba:

1. **Versiones de librería.** Wokwi rechaza los rangos de dos partes: `PubSubClient@^2.8` falla con `Invalid version: no major version found`. Se quitaron las versiones ancladas.
2. **Identificador de cliente MQTT duplicado.** Wokwi da la misma MAC a toda simulación, así que `esp32-c-<MAC>` era idéntico en cualquier pestaña y el broker expulsaba una contra otra en bucle. Ahora lleva un sufijo aleatorio por arranque.
