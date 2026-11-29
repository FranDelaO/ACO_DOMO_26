# Subproceso E — Node-RED, dashboard y datos

Grupo 3 · ACO941 · Fase 4 · **Integrante 5**
Cubre los criterios C3 (dashboard desplegado en la infraestructura de la Fase 3) y C2 (MQTT).

## Las diez tareas y dónde está cada una

| # | Tarea | Dónde |
|---|---|---|
| 1 | Instalar `@flowfuse/node-red-dashboard` | Paso 1 de la instalación, abajo |
| 2 | Validar JSON y rangos; descartar y registrar inválidos | `flows-5-core.json` → nodos `Validar …` y `Registrar invalido` |
| 3 | Telemetría, eventos y alertas en MongoDB | `flows-5-datos.json` → colecciones `telemetria`, `eventos`, `estado_seguridad` |
| 4 | Usuarios y RFID en PostgreSQL; inicio de sesión | `sql/integrante5.sql` + grupo «Sesión» del dashboard |
| 5 | Indicadores por zona: gauges, gráficos y estados | `flows-5-core.json` → grupos «Ambiente» y «Seguridad» |
| 6 | Controles en `casa/<zona>/cmd` con confirmación en 5 s | `flows-5-core.json` → `Publicar comando`, `esperar 5 s`, `Confirmar ordenes` |
| 7 | Alertas: T > 32 °C, falla, intrusión y ESP32 offline | `flows-5-core.json` → `Decidir alertas` + sonido |
| 8 | Registrar cada acción en MongoDB | `flows-5-datos.json` → colección `acciones` |
| 9 | Paneles de Grafana con el historial | `grafana/dashboard-domotica.json` |
| 10 | Exportar `flows.json` y el dashboard de Grafana al repo | Paso 6 de la instalación |

## Instalación en la máquina virtual

### 1. Paquetes de Node-RED

En el editor, menú → *Manage palette* → *Install*, o por consola:

```bash
cd ~/.node-red
npm install @flowfuse/node-red-dashboard node-red-node-mongodb node-red-contrib-postgresql
sudo systemctl restart nodered
```

El primero es obligatorio. Los otros dos solo hacen falta para `flows-5-datos.json`.

### 2. Esquema de PostgreSQL

```bash
sudo -u postgres psql -d domotica -f sql/integrante5.sql
```

Crea la tabla `telemetria` que alimenta Grafana y deja dos usuarios de prueba: `admin` con PIN `2468` y `operador` con PIN `1357`.

### 3. Importar los flujos

Menú → *Import* → pegar el contenido, en este orden:

1. `node-red/flows-5-core.json`
2. `node-red/flows-5-datos.json`

El orden importa: el segundo usa los grupos del dashboard que define el primero.

### 4. Credenciales

Node-RED no guarda contraseñas en el archivo exportado, a propósito. Después de importar hay que abrir tres nodos y escribirlas:

- El nodo MQTT (`Mosquitto local`): usuario `esp32` y su contraseña, en la pestaña *Security*.
- El nodo `PostgreSQL domotica`: contraseña del usuario `noderd`.
- El nodo `MongoDB domotica`: si el broker tiene autenticación.

Luego *Deploy*.

### 5. Comprobar

El dashboard queda en `http://domotica.local/dashboard`.

```bash
# ver que llega telemetria
mosquitto_sub -h localhost -u esp32 -P CLAVE -t 'casa/#' -v

# inyectar una lectura de prueba sin depender del ESP32
mosquitto_pub -h localhost -u esp32 -P CLAVE -t 'casa/entrada/telemetria' \
  -m '{"temperatura":27.4,"humedad":61,"lux":120,"presencia":true}'

# probar la validacion con un mensaje roto a proposito
mosquitto_pub -h localhost -u esp32 -P CLAVE -t 'casa/entrada/telemetria' \
  -m '{"temperatura":999}'

# disparar una alerta critica
mosquitto_pub -h localhost -u esp32 -P CLAVE -t 'casa/entrada/evento' \
  -m '{"tipo":"INTRUSION","origen":"MC-38","detalle":"prueba"}'

# estado de seguridad retenido, con las claves exactas que publica el firmware
mosquitto_pub -h localhost -u esp32 -P CLAVE -r -t 'casa/entrada/seguridad/estado' \
  -m '{"alarma":"armada","en_alarma":false,"puerta":"cerrada","vibracion":false,
       "presencia":true,"cerradura":"cerrada","pestillo":"cerrado","bloqueado":false,
       "falla_pir":false,"falla_vibracion":false}'
```

El segundo debe aparecer en el contador «Mensajes descartados» y en la colección `invalidos` de MongoDB, no en los gauges.

### 6. Exportar al repositorio (tarea 10)

```bash
# flujos completos de Node-RED
cp ~/.node-red/flows.json <repo>/servidor/node-red/flows.json

# dashboard de Grafana: Dashboard settings -> JSON Model -> copiar
# o por API:
curl -s -u admin:CLAVE \
  http://localhost:3000/api/dashboards/uid/<uid> \
  | python3 -m json.tool > <repo>/servidor/grafana/dashboard-domotica.json
```

Ojo: `~/.node-red/flows.json` **no** incluye las credenciales (viven en `flows_cred.json`, que no debe subirse). Eso es lo correcto; el `.gitignore` del repositorio ya lo bloquea.

## Contrato de mensajes

Lo que el dashboard espera recibir:

| Tópico | Contenido |
|---|---|
| `casa/<zona>/telemetria` | `{"temperatura":24.3,"humedad":61,"lux":120,"presencia":true}` |
| `casa/<zona>/evento` | `{"tipo":"INTRUSION\|ACCESO\|FALLA","origen":"...","detalle":"..."}` |
| `casa/<zona>/seguridad/estado` | Estado completo del Subproceso C, retenido. Claves exactas: `alarma` (`"armada"`/`"desarmada"`), `en_alarma`, `puerta` (`"abierta"`/`"cerrada"`), `vibracion`, `presencia`, `cerradura`, `pestillo`, `bloqueado`, `falla_pir`, `falla_vibracion` |
| `casa/<zona>/online` | `online` / `offline` por Last Will |
| `casa/<zona>/status` | Lo mismo, con el nombre que usa el firmware base del Integrante 6 |

Lo que el dashboard publica:

| Tópico | Contenido |
|---|---|
| `casa/<zona>/cmd` | `{"luz":"on"}`, `{"alarma":"armar"}`, `{"setpoint":25}`, `{"pestillo":"abrir"}`, `{"cerradura":"abrir"}`, `{"sirena":"silenciar"}` |

Todo en QoS 1. Las claves desconocidas se ignoran, así que un solo tópico de comando sirve para los tres subprocesos: el firmware base reparte la carga a los módulos A, B y C y cada uno atiende lo suyo.

## Decisiones que conviene saber defender

**Por qué los nodos MQTT reciben texto y no JSON.** Están configurados en `utf8`, no en `json`. Si se pidiera JSON, Node-RED descartaría en silencio cualquier mensaje mal formado antes de que el flujo pudiera verlo, y la tarea 2 pide justamente registrar los inválidos. Al recibir texto crudo, el `JSON.parse` ocurre dentro de la función y el fallo se puede capturar, contar y guardar.

**Por qué Grafana lee de PostgreSQL y no de MongoDB.** El conector de MongoDB para Grafana es de Grafana Enterprise, que es de pago. En lugar de bloquear la tarea, Node-RED escribe la telemetría en los dos sitios: MongoDB conserva el histórico completo sin esquema fijo, y PostgreSQL guarda solo las magnitudes que se grafican. Es la misma lógica de la Fase 3 llevada un paso más allá, y resuelve el riesgo que la propia tarea 9 señalaba.

**Por qué la confirmación es de 5 segundos y no un acuse explícito.** El firmware no publica un ACK por cada orden, pero sí publica su estado cada vez que algo cambia. El flujo aprovecha eso: al enviar un comando guarda la orden como pendiente y arranca un temporizador; si llega cualquier estado del dispositivo antes de 5 segundos, la da por confirmada y muestra la demora real; si no llega, avisa en rojo y lo registra en MongoDB como «sin confirmación». Así se detecta un ESP32 caído sin tocar el firmware.

**Por qué las alertas tienen antirrepetición.** Una alerta que se repite cada cinco segundos deja de leerse. El flujo no vuelve a mostrar el mismo texto antes de un minuto.

## Verificado en la máquina virtual el 28 de noviembre

Todo esto se comprobó contra el servidor real de la Fase 3 (`srv-domotica`, 100.101.83.109), no en local:

- Los seis nodos MQTT de la pestaña E1 y los cinco de MongoDB en E2 reportan **connected**.
- Doce lecturas de telemetría entraron por MQTT y aparecieron a la vez en MongoDB, en la tabla `telemetria` de PostgreSQL y en los gauges del dashboard.
- Los dos mensajes defectuosos (temperatura 999 y texto que no es JSON) quedaron fuera de los gauges y subieron el contador «Mensajes descartados» a 4, que es lo que pide la tarea 2.
- Los tres eventos llegaron a la bitácora; los dos de tipo `ACCESO` además cayeron en la tabla `accesos`, y el `INTRUSION` no, que es el filtro correcto.
- Grafana responde `Database Connection OK` contra PostgreSQL y los seis paneles dibujan.

Dos cosas se corrigieron durante esa prueba y conviene saberlas:

**El filtro de zona en Grafana.** Los paneles de temperatura y humedad usaban `AND ($zona = 'All' OR zona = '$zona')`. Mientras la tabla `telemetria` estaba vacía, la variable `zona` no tenía ningún valor, `$zona` se interpolaba como cadena vacía y el SQL quedaba inválido: los dos paneles salían en «No data» con error, aunque los otros cuatro funcionaban. Se cambió a `AND zona LIKE '$zona'` con `allValue` igual a `%`, y la consulta de la variable lleva ahora `UNION SELECT 'entrada'` para que nunca quede vacía.

**La hora en la bitácora.** La VM está en UTC, así que los eventos del dashboard se ven seis horas adelantados. Grafana no se ve afectado porque `momento` es `TIMESTAMPTZ` y convierte solo. Se arregla de una vez en el servidor:

```bash
sudo timedatectl set-timezone America/El_Salvador
sudo systemctl restart nodered
```

## Limitación conocida

El PIN del inicio de sesión se compara contra la columna `pin_hash` en texto plano. Para la demostración sirve y muestra la integración con PostgreSQL, que es lo que pide la tarea, pero no es seguro. En producción esa columna debe guardar un hash bcrypt y la comparación hacerse con una librería. Conviene decirlo en el documento antes de que lo pregunten.
