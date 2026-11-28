# Contrato de eventos — Subproceso C

Grupo 3 · ACO941 · Fase 4 · Integrante 4

Este documento es para los **Integrantes 5 y 6**: define exactamente qué publica y qué espera recibir el Subproceso C. Si algo de aquí cambia, hay que avisarles antes de tocar el código.

`<zona>` se fija al arrancar el módulo. Por defecto es `entrada`.

## Lo que publica el Subproceso C

### `casa/<zona>/evento` — eventos puntuales, QoS 1, sin retener

Tres tipos, según la tarea asignada: `INTRUSION`, `ACCESO` y `FALLA`.

**INTRUSION** — la alarma estaba armada y algo la disparó.

```json
{"tipo":"INTRUSION","origen":"MC-38","detalle":"apertura de puerta con alarma armada","ts":412}
```

El campo `origen` dice qué sensor lo detectó: `MC-38`, `SW-420`, `PIR` o `teclado`.

**ACCESO** — alguien se identificó, o el sistema se armó o desarmó.

```json
{"tipo":"ACCESO","metodo":"pin","credencial":"****","resultado":"aceptado","ts":428}
{"tipo":"ACCESO","metodo":"rfid","credencial":"A1B2C3D4","resultado":"denegado","ts":455}
{"tipo":"ACCESO","origen":"teclado","detalle":"sistema armado","ts":390}
```

`metodo` es `pin`, `rfid` o `dashboard`. **El PIN nunca viaja en claro**: siempre sale como `****`. El UID de la tarjeta sí se publica, porque es el identificador con el que el dashboard lo cruza contra la tabla `usuarios` de PostgreSQL.

Valores de `resultado`: `aceptado`, `denegado`, `bloqueado por intentos fallidos`, `rechazado, sistema bloqueado`, `cerradura abierta`, `cerradura cerrada`, `pestillo abierto`, `pestillo cerrado`.

**FALLA** — un sensor se comporta de forma imposible.

```json
{"tipo":"FALLA","origen":"PIR","detalle":"salida fija en alto, posible sensor pegado","ts":1203}
{"tipo":"FALLA","origen":"SW-420","detalle":"sensor recuperado","ts":1455}
```

Se detecta así: un PIR sano no se queda en alto diez minutos seguidos, y un SW-420 pulsa en cada golpe en lugar de quedarse fijo un minuto. Cuando el sensor vuelve a la normalidad se publica otro evento con `detalle` igual a `sensor recuperado`.

### `casa/<zona>/seguridad/estado` — estado completo, QoS 1, **retenido**

Cada 5 segundos y además inmediatamente después de cualquier cambio.

```json
{
  "alarma": "armada",
  "en_alarma": false,
  "puerta": "cerrada",
  "vibracion": false,
  "presencia": false,
  "cerradura": "cerrada",
  "pestillo": "cerrado",
  "bloqueado": false,
  "falla_pir": false,
  "falla_vibracion": false
}
```

Va retenido a propósito: así el dashboard muestra la situación real apenas se abre, sin esperar al siguiente ciclo.

## Lo que el Subproceso C espera recibir

### `casa/<zona>/seguridad/cmd` — comandos del dashboard, QoS 1

```json
{"alarma":"armar"}        {"alarma":"desarmar"}
{"cerradura":"abrir"}     {"cerradura":"cerrar"}
{"pestillo":"abrir"}      {"pestillo":"cerrar"}
{"sirena":"silenciar"}
{"rfid":"A1B2C3D4"}
```

Se pueden combinar varias claves en un mismo mensaje. Cualquier clave desconocida se ignora sin error.

El comando `rfid` existe para que el dashboard pueda simular el acercamiento de una tarjeta: entra por la misma puerta que usaría el lector físico, así que valida exactamente igual.

## Comportamientos que el dashboard debe conocer

**La cerradura y el pestillo se cierran solos.** La cerradura a los 5 segundos y el pestillo a los 8. No hace falta mandar el comando de cerrar; el estado lo reflejará por su cuenta.

**Hay 20 segundos de margen al armar.** Entre que se arma y que la alarma empieza a vigilar pasan 20 segundos, para que quien armó alcance a salir. Durante ese tiempo abrir la puerta no dispara nada.

**Tres PIN fallidos bloquean el teclado 30 segundos.** Durante el bloqueo se publica un evento `INTRUSION` con origen `teclado` y cualquier intento sale como `rechazado, sistema bloqueado`.

**El Subproceso C funciona sin servidor.** Si el enlace MQTT se cae, la alarma sigue detectando, la sirena sigue sonando y el teclado sigue abriendo la puerta. Lo único que se pierde son los eventos de ese rato.

## Sugerencia para el flujo de Node-RED

Suscribirse con comodín a `casa/+/evento` y separar por `msg.payload.tipo`:

- `INTRUSION` → notificación en el dashboard, fila roja en la bitácora, insertar en MongoDB
- `ACCESO` → insertar en la tabla `accesos` de PostgreSQL
- `FALLA` → aviso de mantenimiento, insertar en MongoDB

Así el mismo flujo sirve cuando se agreguen más zonas, sin tocar nada.
