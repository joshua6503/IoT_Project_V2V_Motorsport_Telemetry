/**
 * node_dht.h - DHT11 temperature on its own task, so loop() and the MQTT path never wait for it.
 *
 * A DHT11 read takes about 25 ms and the library switches interrupts off for about 4 ms of it, so it
 * must not run in loop(). dht_init() starts a task that reads every DHT_PERIOD_MS (datasheet: sampling
 * period > 2 s) and publishes the result through volatile values; loop() only reads them.
 */
#ifndef NODE_DHT_H
#define NODE_DHT_H

#include <stdbool.h>
#include <stdint.h>

/** Start the DHT11 task. Call once from setup(). */
void dht_init(void);

/**
 * Latest temperature.
 * @param[out] temp_c Degrees C of the last good read, or -127 when invalid.
 * @return true when the last good read is younger than DHT_STALE_MS.
 */
bool dht_get(uint32_t now_ms, float *temp_c);

/** Counters for the status line: good reads and failed reads since boot. */
void dht_counters(uint32_t *ok, uint32_t *fail);

#endif /* NODE_DHT_H */
