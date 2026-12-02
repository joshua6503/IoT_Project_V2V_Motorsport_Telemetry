/**
 * node_dht.cpp - see node_dht.h.
 *
 * Own DHT11 bit-bang with a hard 100 us timeout per edge (the Adafruit library times out after 240000
 * digitalRead() iterations, hundreds of ms, with interrupts off: a missing or silent sensor tripped the
 * interrupt watchdog, bench 2026-12-02). Interrupts are off only while the 40 bits are read, at most
 * a few ms. The HC-SR04 echo ISR can be delayed by that window: io_us_disturb() lets node_io discard the
 * overlapping ultrasonic measurement.
 */
#include <Arduino.h>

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

static portMUX_TYPE      s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile float    s_temp_c  = -127.0f;
static volatile uint32_t s_good_ms = 0;
static volatile bool     s_have    = false;
static volatile uint32_t s_ok      = 0;
static volatile uint32_t s_fail    = 0;

/* Microseconds the pin stays at 'level', or -1 if it is still there after 100 us. */
static int32_t wait_while(int level)
{
    uint32_t t0 = micros();
    while (digitalRead(PIN_DHT) == level)
    {
        if ((uint32_t)(micros() - t0) > 100u)
        {
            return -1;
        }
    }
    return (int32_t)(micros() - t0);
}

/* One DHT11 read. Returns true and sets *temp_c on a valid frame (checksum ok). */
static bool dht11_read(float *temp_c)
{
    uint8_t d[5] = {0, 0, 0, 0, 0};
    pinMode(PIN_DHT, OUTPUT);
    digitalWrite(PIN_DHT, LOW);
    delay(20); /* start signal: at least 18 ms low */
    bool ok = true;
    portENTER_CRITICAL(&s_mux);
    digitalWrite(PIN_DHT, HIGH);
    pinMode(PIN_DHT, INPUT_PULLUP);
    delayMicroseconds(30);
    ok = (wait_while(HIGH) >= 0); /* line is released high, then the sensor pulls it low */
    ok = ok && (wait_while(LOW) >= 0);  /* ~80 us low */
    ok = ok && (wait_while(HIGH) >= 0); /* ~80 us high */
    for (int i = 0; ok && i < 40; i++)
    {
        if (wait_while(LOW) < 0) /* ~50 us low */
        {
            ok = false;
            break;
        }
        int32_t h = wait_while(HIGH); /* ~27 us = 0, ~70 us = 1 */
        if (h < 0)
        {
            ok = false;
            break;
        }
        d[i / 8] = (uint8_t)((d[i / 8] << 1) | (h > 40 ? 1 : 0));
    }
    portEXIT_CRITICAL(&s_mux);
    pinMode(PIN_DHT, INPUT_PULLUP);
    if (!ok || (uint8_t)(d[0] + d[1] + d[2] + d[3]) != d[4])
    {
        return false;
    }
    float t = (float)(d[2] & 0x7Fu) + (float)(d[3] & 0x0Fu) * 0.1f;
    *temp_c = (d[2] & 0x80u) ? -t : t;
    return true;
}

static void dht_task(void *arg)
{
    (void)arg;
    pinMode(PIN_DHT, INPUT_PULLUP);
    vTaskDelay(pdMS_TO_TICKS(2000)); /* DHT11 needs about 1 s after power-up before the first read */
    for (;;)
    {
        io_us_disturb(); /* before: a measurement already in flight is discarded */
        float t  = 0.0f;
        bool  ok = dht11_read(&t);
        io_us_disturb(); /* after: one started during the read is discarded */
        if (!ok)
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
        Serial.printf("[dht] %s ok=%lu fail=%lu temp=%.1f idle=%d\n", ok ? "ok" : "FAIL", (unsigned long)s_ok,
                      (unsigned long)s_fail, ok ? t : -127.0f, digitalRead(PIN_DHT));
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
