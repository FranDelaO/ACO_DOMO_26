/* ===========================================================================
 *  CONFIGURACION DE RED - Subproceso D
 *  NO SUBIR ESTE ARCHIVO AL REPOSITORIO PUBLICO (va en .gitignore).
 *  En el repo se sube config_red.example.h con valores de ejemplo.
 * ======================================================================== */
#pragma once

// --- Wokwi (simulacion) -----------------------------------------------------
#define WIFI_SSID     "Wokwi-GUEST"
#define WIFI_PASS     ""
#define WIFI_CANAL    6              // canal 6: Wokwi conecta al instante

#define MQTT_HOST     "broker.hivemq.com"
#define MQTT_PORT     1883
#define MQTT_USER     ""
#define MQTT_PASS     ""

// Prefijo secreto del grupo, SIN barra final. Debe coincidir con el puente
// de Mosquitto en la VM:   topic casa/# both 1 "" udb-g3-9x4k/
#define MQTT_PREFIJO  "udb-g3-9x4k"

// --- ESP32 fisico en la red de la VM (sin puente) ---------------------------
// #define WIFI_SSID     "NOMBRE_RED"
// #define WIFI_PASS     "CLAVE_RED"
// #define WIFI_CANAL    0
// #define MQTT_HOST     "domotica.local"     // o la IP de la VM
// #define MQTT_USER     "esp32"
// #define MQTT_PASS     "CLAVE_BROKER"
// #define MQTT_PREFIJO  ""                   // vacio: habla directo con la VM
