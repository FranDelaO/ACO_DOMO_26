-- ===========================================================================
--  Subproceso E - Integrante 5
--  Esquema de PostgreSQL para el dashboard y para Grafana
--
--  Ejecutar en la VM:
--      sudo -u postgres psql -d domotica -f integrante5.sql
-- ===========================================================================

-- --- Tarea 4: usuarios y tarjetas RFID -------------------------------------
-- La tabla ya existe desde la Fase 3; estas sentencias son idempotentes y
-- solo agregan lo que falta.
CREATE TABLE IF NOT EXISTS usuarios (
    id        SERIAL PRIMARY KEY,
    nombre    VARCHAR(80)  NOT NULL UNIQUE,
    uid_rfid  VARCHAR(32)  UNIQUE,
    pin_hash  VARCHAR(255),
    rol       VARCHAR(20)  DEFAULT 'usuario',
    activo    BOOLEAN      DEFAULT true,
    creado    TIMESTAMP    DEFAULT now()
);

CREATE TABLE IF NOT EXISTS accesos (
    id          SERIAL PRIMARY KEY,
    usuario_id  INTEGER REFERENCES usuarios(id),
    metodo      VARCHAR(20),
    credencial  VARCHAR(64),
    resultado   VARCHAR(60),
    momento     TIMESTAMP DEFAULT now()
);
CREATE INDEX IF NOT EXISTS idx_accesos_momento ON accesos (momento DESC);

-- --- Tarea 9: telemetria en PostgreSQL para Grafana ------------------------
-- El conector de MongoDB para Grafana es de pago (Grafana Enterprise). Para
-- no depender de el, la misma telemetria que Node-RED guarda en MongoDB se
-- escribe tambien aqui, y Grafana lee de PostgreSQL, que si tiene conector
-- libre. MongoDB conserva el historico completo sin esquema fijo; PostgreSQL
-- guarda solo las magnitudes que se grafican.
CREATE TABLE IF NOT EXISTS telemetria (
    id          BIGSERIAL PRIMARY KEY,
    zona        VARCHAR(40) NOT NULL,
    temperatura REAL,
    humedad     REAL,
    lux         REAL,
    presencia   BOOLEAN,
    momento     TIMESTAMPTZ DEFAULT now()
);
CREATE INDEX IF NOT EXISTS idx_telemetria_momento ON telemetria (momento DESC);
CREATE INDEX IF NOT EXISTS idx_telemetria_zona    ON telemetria (zona, momento DESC);

-- --- Usuarios de prueba ----------------------------------------------------
-- Advertencia: pin_hash guarda el PIN en claro solo para la demostracion.
-- En produccion debe guardarse un hash bcrypt y compararse con una libreria.
-- La tabla usuarios puede venir de la Fase 3 sin UNIQUE en nombre, en cuyo
-- caso el CREATE TABLE de arriba no la modifica y ON CONFLICT (nombre) falla
-- con "no unique or exclusion constraint matching". Se agrega la restriccion
-- antes de insertar; si ya existe, el ALTER da error y psql sigue adelante.
ALTER TABLE usuarios ADD CONSTRAINT usuarios_nombre_key UNIQUE (nombre);

-- uid_rfid queda nulo: la tarjeta A1B2C3D4 pertenece al usuario creado en la
-- Fase 3 y es la que lee el ESP32. Estos dos son solo para el login web.
INSERT INTO usuarios (nombre, pin_hash, rol) VALUES ('admin','2468','admin')
  ON CONFLICT (nombre) DO UPDATE SET pin_hash = EXCLUDED.pin_hash, activo = true;
INSERT INTO usuarios (nombre, pin_hash, rol) VALUES ('operador','1357','usuario')
  ON CONFLICT (nombre) DO UPDATE SET pin_hash = EXCLUDED.pin_hash, activo = true;

-- --- Permisos --------------------------------------------------------------
GRANT ALL PRIVILEGES ON ALL TABLES    IN SCHEMA public TO noderd;
GRANT USAGE, SELECT  ON ALL SEQUENCES IN SCHEMA public TO noderd;

-- --- Comprobaciones --------------------------------------------------------
-- SELECT nombre, rol, uid_rfid FROM usuarios;
-- SELECT zona, temperatura, humedad, momento FROM telemetria
--   ORDER BY momento DESC LIMIT 20;
-- SELECT metodo, credencial, resultado, momento FROM accesos
--   ORDER BY momento DESC LIMIT 20;
