# Firmware integrado A + B + C — Guía de funcionamiento y continuación

**Proyecto:** Sistema domótico ESP32 — ACO941, Grupo 3, Fase 4 (UDB)
**Estado al 28 nov 2026:** Subprocesos A, B y C integrados en un solo proyecto Wokwi. **Falta la Parte 3: Subproceso D (Wi‑Fi + MQTT).**
**Verificación hecha:** compilado y simulado en PC con sustitutos de las librerías Arduino (todas las pruebas pasan) y verificación automática de cada conexión de `diagram.json` contra los nombres de pines reales de Wokwi (0 errores).
**Pendiente de verificar:** correrlo en Wokwi y registrar los resultados observados. No se ha ejecutado en Wokwi ni en un ESP32 físico.

---

## 1. Archivos del proyecto Wokwi

| Archivo | Qué es | Autor de la lógica |
|---|---|---|
| `sketch.ino` | Une los módulos, maneja LCD y botón RFID simulado. No contiene lógica de subprocesos. | Integración |
| `iluminacion.h/.cpp` | Subproceso A: LDR + relé de luz | Integrante 3 |
| `climatizacion.h/.cpp` | Subproceso B: DHT22 + relé ventilador + SSR aire | Integrante 3 |
| `seguridad.h/.cpp` | Subproceso C: MC‑38, SW‑420, PIR, teclado, RFID, cerradura, servo, sirena | Integrante 4 (con cambios marcados `[INTEGRACION]`) |
| `diagram.json` | Circuito Wokwi (placa `wokwi-esp32-devkit-v1`) | Integración |
| `libraries.txt` | DHT sensor library, Adafruit Unified Sensor, PubSubClient, ArduinoJson, ESP32Servo, Keypad, LiquidCrystal I2C | — |

**Para cargarlo en Wokwi:** nuevo proyecto ESP32 → pegar `diagram.json` y `libraries.txt` → crear con *New file* los seis archivos de módulos → pegar `sketch.ino`. Los archivos `seguridad.*` usan finales de línea CRLF (como los entregó el Integrante 4); no afecta la compilación.

---

## 2. Arquitectura

Los tres módulos tienen **la misma forma** (idea del Integrante 4):

```cpp
namespace Modulo {
  typedef void (*PublicarFn)(const char* topico, const char* carga, bool retener);
  void iniciar(PublicarFn publicar, const char* zona);  // pines, estado seguro, tópicos
  void atender(...);                                     // en cada vuelta del loop(), nunca bloquea
  // consultas de solo lectura para otros módulos y el LCD
  void estadoJson(char* destino, size_t n);
}
```

- Ningún módulo abre Wi‑Fi ni habla con el broker: reciben una función `publicar` al arrancar. Hoy es `publicarLocal()` en `sketch.ino`, que **no envía nada** (stub). En la Parte 3 se reemplaza por `mqtt.publish(...)`.
- No hay `delay()` en el camino normal: todo con `millis()`.
- **El PIR es compartido:** lo lee solo el módulo C; A lo recibe con `Seguridad::presencia()`.

### Orden en `loop()`

```cpp
Seguridad::atender();                                              // C (lee el PIR)
Iluminacion::atender(Seguridad::presencia(), Seguridad::alarmaArmada()); // A
Climatizacion::atender();                                          // B
atenderBotonRfid();  atenderMenu();  actualizarLcd();              // sketch
```

---

## 3. Mapa de pines

> ⚠️ **Nombres en Wokwi:** la placa `wokwi-esp32-devkit-v1` **no tiene** pines `D16`, `D17`, `D36`, `D39` ni `GND.3`. Se llaman **RX2 (16), TX2 (17), VP (36), VN (39)** y solo existen `GND.1` y `GND.2`. Una conexión a un nombre inexistente **se ignora sin error** (ese fue el fallo del diagrama original del Subproceso C).

| GPIO | Nombre en Wokwi | Uso | Módulo | Notas |
|---|---|---|---|---|
| 34 | D34 | LDR AO (luz) | A | ADC1, sirve con Wi‑Fi. Sustituye al BH1750 del diseño. |
| 26 | D26 | Relé luz (LED amarillo) | A | |
| 15 | D15 | DHT22 datos | B | Movido desde el 25 (choque con el teclado). |
| 27 | D27 | Relé ventilador (LED azul) | B | |
| 14 | D14 | SSR aire (LED rojo) | B | |
| 35 | D35 | MC‑38 puerta (interruptor) | C | Solo entrada, pull‑up externo 10 k a 3V3. HIGH = abierta. |
| 36 | **VP** | SW‑420 vibración (botón rojo) | C | Solo entrada, pull‑up externo 10 k a 3V3. LOW = golpe. |
| 39 | **VN** | PIR | C (y A) | Compartido. |
| 12 | D12 | Relé cerradura (LED naranja) | C | Pin de arranque: en hardware real no debe estar en alto al encender. |
| 16 | **RX2** | Servo pestillo ventana | C | 0° = cerrado, 90° = abierto. |
| 17 | **TX2** | Sirena (buzzer) | C | |
| 2 | D2 | LED de estado (y LED de la placa) | C | |
| 4 | D4 | Botón azul = tarjeta RFID simulada | sketch | Inyecta UID `A1B2C3D4`. |
| 13, 25, 33, 32 | D13, D25, D33, D32 | Teclado filas R1, R2, R3, R4 | C | **Orden invertido** respecto al original para que los cables no se crucen. |
| 23, 19, 18, 5 | D23, D19, D18, D5 | Teclado columnas C1–C4 | C | |
| 21 / 22 | D21 / D22 | LCD I2C SDA / SCL (0x27) | sketch | |

**No quedan GPIO libres** en esta placa (solo EN y RX0/TX0, usados por el monitor serial). Por eso no se agregó un botón para la luminaria.

### Alimentación en el diagrama
- Símbolos **VCC (5 V, unido a VIN)** junto a cada componente: LCD, PIR, servo.
- Símbolos **GND** junto a cada componente.
- **Cable rojo al pin 3V3** (riel arriba de los sensores): LDR, DHT22 y las dos pull‑up. El LDR **debe** ir a 3V3: la fórmula de lux supone que AO se mide contra 3.3 V. No se encontró forma documentada de poner el símbolo VCC de Wokwi a 3.3 V.
- MC‑38: la palanca a la **izquierda = puerta cerrada** (arranca cerrada para no disparar la alarma al armar).

---

## 4. Subproceso A — Iluminación (`iluminacion.*`)

| Regla | Detalle |
|---|---|
| Enciende | presencia **y** lux < `lux_min` (50) |
| Anti‑bucle | con la luz ya encendida **no** se vuelve a evaluar el lux (con un sensor real el propio foco apagaría la luz) |
| Apaga | sin presencia durante `ausencia` (**10 s para la demo**; contrato: 5 min) |
| Alarma armada | el PIR queda reservado para seguridad: **la luz no lo sigue**. Si estaba encendida, se apaga al cumplirse la ausencia. |

- Lux: fórmula oficial de Wokwi para `wokwi-photoresistor-sensor` (divisor con 10 k, GAMMA 0.7, RL10 50 k): `R = 10000·raw/(4095−raw)`, `lux = (50e3·10^0.7 / R)^(1/0.7)`.
- API: `iniciar(publicar, zona)`, `atender(presencia, alarmaArmada)`, `configurar(luxMin, ausenciaMs)`, `encendida()`, `lux()`, `estadoJson()`.
- Estado JSON: `{"luz":"ON","lux":12,"lux_min":50}`

## 5. Subproceso B — Climatización (`climatizacion.*`)

Escalonado: primero ventilador; si no alcanza, aire.

| Salida | Enciende | Apaga |
|---|---|---|
| Ventilador (GPIO 27) | T ≥ `t_on` (26 °C) | T ≤ `t_off` (24 °C) |
| Aire / SSR (GPIO 14) | T ≥ `t_ac` (28 °C) | T ≤ `t_ac − 2` (26 °C) |

- Mientras el aire está encendido, el ventilador también.
- Entre umbrales se conserva el estado (histéresis de 2 °C).
- Lectura inválida del DHT22 (NaN o fuera de rango) → **ambos apagados** + evento `FALLA`; al volver, evento "sensor recuperado".
- `configurar(t_on, t_off, t_ac)` rechaza valores que no cumplan `t_off < t_on < t_ac`.
- Estado JSON: `{"ventilador":"ON","ac":"OFF","temp":26.5,"hum":50,"dht_ok":true,"t_on":26.0,"t_off":24.0,"t_ac":28.0}` (sin lectura: `"temp":null`).
- No hay protección de compresor (tiempo mínimo apagado del aire); el sketch del Integrante 6 tenía una de 3 min si se quiere añadir.

## 6. Subproceso C — Seguridad (`seguridad.*`)

### Teclado (4×4)

| Tecla | Acción |
|---|---|
| `*` | **Armar** la alarma. Si ya hay dígitos escritos, solo los **borra**. |
| `1223` `#` | **Desarmar** y abrir la cerradura 5 s |
| `1223` `D` | Desarmar y abrir el **pestillo** de la ventana 8 s |
| `A` / `B` / `C` | Ver en el LCD el estado de iluminación / clima / seguridad |
| `D` sola | Volver al clima (pantalla por defecto) |

- Botón azul (GPIO 4) = tarjeta RFID `A1B2C3D4` → mismo efecto que `1223 #`.
- 3 credenciales fallidas → teclado **bloqueado 30 s** + evento `INTRUSION`.

### Alarma
- Al armar: 20 s de margen de salida; luego cualquier sensor (puerta abierta, golpe SW‑420 o PIR) dispara la **intrusión**.
- Intrusión: sirena 2000 Hz intermitente (500 ms / 200 ms), LED de estado rápido, LCD `** ALARMA **`.
- **Pestillo y cerradura:** se cierran al armar y al detectar intrusión, y quedan **bloqueados** mientras la alarma esté armada o sonando, aunque la orden venga del dashboard. Solo se abren tras desarmar.
- Fallas de sensor: PIR en alto 10 min o SW‑420 activo 1 min → evento `FALLA`.
- Sirena: `#define SIRENA_PASIVA 1` usa `tone()` (el buzzer de Wokwi es pasivo). **Para el hardware real con sirena activa, poner 0** (vuelve a `digitalWrite`).

### API pública relevante
`presencia()`, `alarmaArmada()`, `enAlarma()`, `puertaAbierta()`, `estadoJson()`, `aplicarComando(json)`, `inyectarTarjeta(uid)`, `configurarPin(pin)` y, para el LCD: `teclaMenu()`, `digitosTecleados()`, `tecladoBloqueado()`, `cerraduraAbierta()`, `pestilloAbierto()`, `segundosSalida()`, `tomarAviso()`.

### Cambios hechos al módulo del Integrante 4 (buscar `[INTEGRACION]`)
1. Sirena con `tone()` (`sirenaSalida()`), solo en los cambios.
2. PIN por defecto `1223` (antes `2468`).
3. Mapa del teclado: `*` arma, `D` pestillo, `A B C D` menú (antes `A` armaba y `B` era pestillo).
4. Consultas y avisos para el LCD.
5. Pestillo y cerradura bloqueados con alarma armada o sonando (`asegurarAccesos()`), y rechazo de órdenes de apertura del dashboard en ese estado.
6. Filas del teclado `{13, 25, 33, 32}` (antes `{32, 33, 25, 13}`).
7. Comentario con los nombres Wokwi de los GPIO 16/17/36/39.

---

## 7. Pantalla LCD (16×2)

- Al encender: `Bienvenido / Domotica Grupo 3` durante 2.5 s.
- **Por defecto: clima (B).** La pantalla elegida con A, B o C **queda fija** hasta pulsar otra.

| Pantalla | Línea 1 | Línea 2 |
|---|---|---|
| A | `A Luz: ENCENDIDA` | `  12 lx  PIR:si` (`alr` si la alarma está armada) |
| B | `B T:27.4C H:61%` | `Vent:ON  AA:OFF` (si falla el DHT: `B Clima: FALLA`) |
| C | `C Alarma: ARMADA` | bloqueo / `Salida en 15 s` / cerradura o pestillo abiertos / `Pta:cerr PIR:no` |

Prioridad de lo que se muestra: saludo inicial → `** ALARMA **` → aviso de 2.5 s (Acceso correcto, PIN incorrecto, Teclado bloq., Alarma ARMADA) → PIN en curso (`PIN: ****`) → pantalla elegida. **Todo texto debe caber en 16 caracteres.**

---

## 8. Monitor serial (115200)

Solo se imprimen **eventos**, no el estado periódico:
- `[ILU]` iluminación, `[CLI]` climatización, `[SEG]` seguridad, `[PRUEBA]` botón RFID.
- Los PIN nunca se imprimen en claro (`****`).

---

## 9. Tópicos MQTT que los módulos ya generan (sin enviar todavía)

| Módulo | Zona | Eventos | Estado (retenido, cada 5 s y en cada cambio) |
|---|---|---|---|
| A | `sala` | `casa/sala/evento` | `casa/sala/iluminacion/estado` |
| B | `sala` | `casa/sala/evento` | `casa/sala/climatizacion/estado` |
| C | `entrada` | `casa/entrada/evento` | `casa/entrada/seguridad/estado` |

Formato de evento: `{"tipo":"...","origen":"...","detalle":"...","ts":<segundos>}`. Seguridad además publica `{"tipo":"ACCESO","metodo":"pin|rfid|dashboard","credencial":"****","resultado":"..."}`.

Comandos que **ya acepta** el módulo C (`Seguridad::aplicarComando`): `{"alarma":"armar|desarmar"}`, `{"cerradura":"abrir|cerrar"}`, `{"pestillo":"abrir|cerrar"}`, `{"sirena":"silenciar"}`, `{"rfid":"A1B2C3D4"}`.

---

## 10. Pendiente — Parte 3: Subproceso D (Integrante 6)

1. **Wi‑Fi + MQTT** en `sketch.ino`: `broker.hivemq.com:1883`, prefijo del grupo `udb-g3-9x4k` delante de cada tópico (no subir el valor real al repositorio público). El puente de Mosquitto en la VM copia `<prefijo>/casa/#` a `casa/#`.
2. Reemplazar el cuerpo de `publicarLocal()` por `if (mqtt.connected()) mqtt.publish(conPrefijo(topico), carga, retener);` y, para eventos, guardarlos en un buffer si no hay conexión.
3. Reutilizar del sketch monolítico del Integrante 6: reconexión no bloqueante 5→60 s, LWT `casa/esp32/status` (`online`/`offline`, retenido), buffer circular de eventos y `conPrefijo()`/`sinPrefijo()`.
4. **Recibir comandos:**
   - Contrato Fase 2: `casa/<zona>/cmd` con `{"actuador","accion"}` (QoS 1). **Iluminación y climatización todavía no tienen modo manual** (ON/OFF/AUTO). Hay que agregarles un `aplicarComando()` como el del módulo C.
   - El módulo C usa otro formato y otro tópico (`casa/entrada/seguridad/cmd`). Hay que acordar uno solo con el Integrante 5 (Node‑RED) o traducir en el sketch.
   - Confirmar al dashboard en menos de 5 s publicando el estado tras cada orden.
5. **`casa/config`** `{"lux_min","t_on","t_off","t_ac","ausencia_min"}` → `Iluminacion::configurar()` y `Climatizacion::configurar()`, guardado en NVS (`Preferences`). Nota: `t_ac` es nuevo respecto al contrato de la Fase 2; avisar al Integrante 5.
6. Inyectar el PIN guardado en NVS con `Seguridad::configurarPin()`.

## 11. Otros pendientes
- Correr en Wokwi y llenar `REGISTRO_SIMULACION.md`. **Actualizar los casos B1–B3** del Integrante 3: ahora el ventilador y el aire no encienden juntos (ver sección 5).
- Agregar casos de prueba nuevos: pestillo bloqueado con alarma, `*` arma / borra, menú A/B/C fijo, PIN 1223, bloqueo tras 3 fallos.
- El diagrama se generó con coordenadas del código fuente de Wokwi pero no se ha visto en Wokwi; si algún cable sale chueco es solo estético (la conexión es correcta).
- Hardware real: GPIO 12 es pin de arranque (cuidado con el módulo de relé), sirena activa → `SIRENA_PASIVA 0`, BH1750 por I2C en lugar del LDR.

## 12. Reglas para quien continúe (personas o agentes)
- **No reintroducir lógica en `sketch.ino`:** cada regla vive en su módulo; el sketch solo une.
- **No usar `delay()`** fuera de `setup()`.
- **Nombres de pines Wokwi:** usar VP, VN, RX2, TX2, GND.1, GND.2 (ver sección 3). Comprobar cada pin nuevo contra la lista real de la placa.
- Cualquier cambio a un módulo de otro integrante se marca con `[INTEGRACION]` y se avisa al autor.
- Si se cambia un pin, cambiarlo **en el módulo y en `diagram.json`** a la vez.
- LCD: máximo 16 caracteres por línea.
- No marcar pruebas como aprobadas sin haberlas observado en Wokwi.
