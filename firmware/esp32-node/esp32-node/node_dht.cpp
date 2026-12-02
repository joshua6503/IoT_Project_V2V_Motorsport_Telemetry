/**
 * node_dht.cpp - see node_dht.h.
 *
 * Library: Adafruit "DHT sensor library" (maintained by Adafruit, ESP32 supported). It disables
 * interrupts only during the ~4 ms bit-banged part of a read, so the Wi-Fi/MQTT tasks on the other core
 * are not stalled. The HC-SR04 echo ISR can be delayed by that window: io_us_disturb() lets node_io
 * discard the overlapping ultrasonic measurement.
 */
#include <Arduino.h>
#include <DHT.h>

#include "config.h"
#include "node_dht.h"
#include "node_io.h"

#ifndef PIN_DHT
#define PIN_DHT 4
#endif
#ifndef DHT_PERIOD_MS
#define DHT_PERIOD_MS 2500u
#endif
#ifndef DHT_STALE_MS
#define DHT_STALE_MS 7500u
#endif

static DHT               s_dht(PIN_DHT, DHT11);
static volatile float    s_temp_c  = -127.0f;
static volatile uint32_t s_good_ms = 0;
static volatile bool     s_have    = false;
static volatile uint32_t s_ok      = 0;
static volatile uint32_t s_fail    = 0;

static void dht_task(void *arg)
{
    (void)arg;
    s_dht.begin();
    vTaskDelay(pdMS_TO_TICKS(2000)); /* DHT11 needs about 1 s after power-up before the first read */
    for (;;)
    {
        io_us_disturb(); /* before: a measurement already in flight is discarded */
        float t = s_dht.readTemperature();
        io_us_disturb(); /* after: one started during the read is discarded */
        if (isnan(t))
        {
            s_fail = s_fail + 1;
        }
        else
        {
            s_temp_c  = t;
            s_good_ms = millis();
            s_have    = true;
            s_ok      = s_ok + 1;
        }
        vTaskDelay(pdMS_TO_TICKS(DHT_PERIOD_MS));
    }
}

void dht_init(void)
{
    xTaskCreate(dht_task, "dht", 3072, NULL, 1, NULL);
}

bool dht_get(uint32_t now_ms, float *temp_c)
{
    bool valid = s_have && ((uint32_t)(now_ms - s_good_ms) <= DHT_STALE_MS);
    *temp_c    = valid ? s_temp_c : -127.0f;
    return valid;
}

void dht_counters(uint32_t *ok, uint32_t *fail)
{
    *ok   = s_ok;
    *fail = s_fail;
}
