/**
 * esp32-node.ino - secondary V2V node B (ESP32 classic, Arduino core).
 *
 * Phase F2/F5: Wi-Fi + MQTT, plus V2V over BLE advertising when BLE_ENABLE is 1 (node_ble.*, ADR-0006).
 *  - brake pot, TPS pot, HC-SR04 distance, DHT11 temperature -> alert_evaluate() (firmware/common)
 *    -> hard_brake / obstacle / overtemp alerts, like node A
 *  - BOOT button -> manual alert (info) + node-local confirmation
 *  - LEDs / buzzer driven by alert_pattern_for() (DEC-004)
 *  - telemetry 5 Hz, alerts QoS 1, status retained + LWT (node_net.cpp)
 *  - speed_model_step() each sample -> speed_kmh and odo_m (decisions D1, D2)
 *  - per-variable topics sensor/{brake_pct,tps_pct,speed_kmh,temp_c,distance_cm} 2 Hz each, plain text
 * The main loop never blocks: no delay(), everything is scheduled with millis().
 */
#include <Preferences.h>
#include <esp_system.h>

#include "config.h"
#include "node_dht.h"
#include "node_ble.h"
#include "node_io.h"
#include "node_lcd.h"
#include "node_net.h"
#include "src/alert_logic.h"
#include "src/alert_pattern.h"
#include "src/speed_model.h"
#include "src/v2v_protocol.h"

/* Control Theory line C (D-FAN-2): fan PI control; 0 = no fan code at all, node B as on main. */
#ifndef APP_ENABLE_FAN_PID
#define APP_ENABLE_FAN_PID 0
#endif
#if APP_ENABLE_FAN_PID
#include "node_fan.h"
/* Node B's own hard_brake also drives the fan supervisor (local bench test of the cooperative brake). */
#ifndef FAN_LOCAL_BRAKE_TRIGGER
#define FAN_LOCAL_BRAKE_TRIGGER 1
#endif
#ifndef FAN_LOCAL_BRAKE_HOLD_MS
#define FAN_LOCAL_BRAKE_HOLD_MS 3000u
#endif
#endif

static alert_ctx_t   s_alert_ctx;
static speed_model_t s_speed; /* simulated speed and odometer from TPS and brake (D1) */
static alert_t     s_alert = {V2V_ALERT_NONE, V2V_SEVERITY_INFO, false};

static float    s_brake_pct  = 0.0f;
static uint32_t s_brake_mv   = 0;
static float    s_tps_pct    = 0.0f;
static uint32_t s_tps_mv     = 0;
static float    s_dist_cm    = -1.0f; /* < 0: no valid distance */
static float    s_temp_c     = -127.0f;
static v2v_alert_type_t s_last_alert_type = V2V_ALERT_NONE; /* last (type, severity) seen, to publish edges */
static v2v_severity_t   s_last_alert_sev  = V2V_SEVERITY_INFO;
/* Remote alert shown on the LCD: where it came from (BLE or MQTT cmd), set when it is applied. */
static lcd_src_t        s_rem_src         = LCD_SRC_NONE;
static alert_t          s_rem_alert       = {V2V_ALERT_NONE, V2V_SEVERITY_INFO, false};
static uint8_t  s_sensor_ok  = 0;
static bool     s_tps_valid  = false;
static uint32_t s_tlm_seq    = 0;
static uint16_t s_alert_seq  = 0;
static uint32_t s_tlm_sent   = 0;
static uint32_t s_tlm_drop   = 0;

/* Boot diagnostics: reboot counter and reset reason, persisted in NVS, serial only. */
static uint32_t    s_boot_count   = 0;
static const char *s_reset_reason = "?";
static char        s_prev_rst[16]  = "?"; /* reset reason of the previous boot (NVS) */
static char        s_wd_reason[80] = "-"; /* last watchdog restart reason (NVS), "-" if none */

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r)
    {
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "UNKNOWN";
    }
}

static uint32_t s_next_brake_ms  = 0;
static uint32_t s_next_tlm_ms    = 0;
static uint32_t s_next_status_ms = 0;
static uint32_t s_next_sensor_ms = 0;

/* Per-variable topic rate (MP2); default here so an older config.h still builds. */
#ifndef SENSOR_PERIOD_MS
#define SENSOR_PERIOD_MS 500u /* 2 Hz per topic */
#endif
/* One topic per slot, round-robin: each topic is published every SENSOR_PERIOD_MS, the load stays smooth. */
#define SENSOR_SLOT_MS (SENSOR_PERIOD_MS / (uint32_t)NET_SENSOR_COUNT)

#define TLM_JSON_MAX NET_TLM_JSON_MAX /* shared with the publish queue item in node_net.cpp */

static const char *alert_type_str(v2v_alert_type_t t)
{
    switch (t)
    {
    case V2V_ALERT_MANUAL:     return "manual";
    case V2V_ALERT_HARD_BRAKE: return "hard_brake";
    case V2V_ALERT_OBSTACLE:   return "obstacle";
    case V2V_ALERT_OVERTEMP:   return "overtemp";
    default:                   return "none";
    }
}

static const char *severity_str(v2v_severity_t s)
{
    switch (s)
    {
    case V2V_SEVERITY_WARNING:  return "warning";
    case V2V_SEVERITY_CRITICAL: return "critical";
    default:                    return "info";
    }
}

/** true when @p *next is due; advances it by @p period without accumulating drift. */
static bool due(uint32_t now, uint32_t *next, uint32_t period)
{
    if ((int32_t)(now - *next) < 0)
    {
        return false;
    }
    *next += period;
    if ((int32_t)(now - *next) >= 0) /* fell far behind: resync instead of bursting */
    {
        *next = now + period;
    }
    return true;
}

static void raise_alert(v2v_alert_type_t type, v2v_severity_t sev, uint32_t now)
{
    char json[160];
    int  n = snprintf(json, sizeof(json),
                     "{\"node_id\":\"%s\",\"ts_ms\":%lu,\"seq\":%u,\"alert_type\":\"%s\",\"severity\":\"%s\"}",
                     NODE_ID_STR, (unsigned long)now, (unsigned)s_alert_seq,
                     alert_type_str(type), severity_str(sev));
    ble_tx(type, sev, false, now); /* V2V broadcast of a LOCAL alert; a received alert never reaches here (no loops) */
    bool sent = net_publish_alert(json, n);
    Serial.printf("[alert] %s/%s seq=%u %s\n", alert_type_str(type), severity_str(sev),
                  (unsigned)s_alert_seq, sent ? "published" : "NOT published (mqtt down)");
    s_alert_seq++; /* uint16, wraps like v2v_packet_t.seq */
}

/** One sample of every sensor, then the alert evaluation shared with node A (alert_evaluate). */
static void sample_sensors(uint32_t now)
{
    s_brake_mv = io_read_brake_mv();
    bool brake_ok = io_brake_mv_valid(s_brake_mv);
    s_brake_pct   = brake_ok ? io_brake_pct_from_mv(s_brake_mv) : 0.0f;

    s_tps_mv    = io_read_tps_mv();
    bool tps_ok = io_tps_mv_valid(s_tps_mv);
    s_tps_pct   = tps_ok ? io_tps_pct_from_mv(s_tps_mv) : 0.0f;
#if APP_ENABLE_FAN_PID
    fan_set_driver(s_tps_pct, s_brake_pct, tps_ok, brake_ok); /* driver reference (D-FAN-5) */
#endif

    bool dist_ok = io_us_poll(now, &s_dist_cm); /* last good distance, never blocks */
    bool temp_ok = dht_get(now, &s_temp_c);     /* value of the DHT11 task */

    s_sensor_ok = (brake_ok ? ALERT_SENSOR_BRAKE : 0u) | (dist_ok ? ALERT_SENSOR_DIST : 0u) |
                  (temp_ok ? ALERT_SENSOR_TEMP : 0u);
    s_tps_valid = tps_ok;

    /* An invalid input counts as 0 % (no throttle / no brake), as on node A. */
    speed_model_step(&s_speed, tps_ok ? s_tps_pct : 0.0f, brake_ok ? s_brake_pct : 0.0f,
                     (float)BRAKE_SAMPLE_MS / 1000.0f);

    telemetry_t t = {};
    t.ts_ms       = now;
    t.distance_cm = dist_ok ? s_dist_cm : -1.0f;
    t.temp_c      = temp_ok ? s_temp_c : 0.0f;
    t.brake_pct   = s_brake_pct;
    t.tps_pct     = s_tps_pct;
    t.sensor_ok   = s_sensor_ok;

    /* sensor_fault comes from alert_evaluate(): any of DIST/TEMP/BRAKE missing from sensor_ok. */
    alert_evaluate(&s_alert_ctx, &t, &s_alert);

    /* Publish every new alert (type or severity changed), like node A: obstacle and overtemp too. */
    if ((s_alert.type != V2V_ALERT_NONE) &&
        ((s_alert.type != s_last_alert_type) || (s_alert.severity != s_last_alert_sev)))
    {
        raise_alert(s_alert.type, s_alert.severity, now);
    }
    if ((s_alert.type == V2V_ALERT_NONE) && (s_last_alert_type != V2V_ALERT_NONE))
    {
        ble_tx(s_last_alert_type, s_last_alert_sev, true, now); /* the local alert ended: tell the other node */
    }
#if APP_ENABLE_FAN_PID && FAN_LOCAL_BRAKE_TRIGGER
    if ((s_alert.type == V2V_ALERT_HARD_BRAKE) && (s_last_alert_type != V2V_ALERT_HARD_BRAKE))
    {
        fan_on_alert(now, FAN_LOCAL_BRAKE_HOLD_MS, "local"); /* rising edge of the local hard_brake */
    }
    else if ((s_alert.type != V2V_ALERT_HARD_BRAKE) && (s_last_alert_type == V2V_ALERT_HARD_BRAKE))
    {
        fan_on_clear(); /* the local hard_brake ended */
    }
#endif
    s_last_alert_type = s_alert.type;
    s_last_alert_sev  = s_alert.severity;

    /* Same two lines as node A (lcd_text); the LCD task refreshes at 4 Hz, this only posts the values. */
    lcd_dash_t d    = {};
    d.speed_valid   = true; /* speed_model output, always valid */
    d.speed_kmh     = s_speed.speed_kmh;
    d.tps_valid     = tps_ok;
    d.tps_pct       = s_tps_pct;
    d.brake_valid   = brake_ok;
    d.brake_pct     = s_brake_pct;
    d.alert_type    = s_alert.type;
    if ((s_rem_src != LCD_SRC_NONE) && io_remote_active(now))
    {
        d.remote_src  = s_rem_src; /* line 2 says BLE or MQT: proof of the path in the demo */
        d.remote_type = s_rem_alert.type;
        d.remote_sev  = s_rem_alert.severity;
    }
    lcd_post(&d);
}

/** Append `,"key":<value>` (one decimal) or `,"key":null` to @p b; returns the new length. */
static size_t json_opt(char *b, size_t cap, size_t len, const char *key, bool valid, float v)
{
    int n = valid ? snprintf(b + len, cap - len, ",\"%s\":%.1f", key, (double)v)
                  : snprintf(b + len, cap - len, ",\"%s\":null", key);
    return ((n > 0) && ((size_t)n < cap - len)) ? len + (size_t)n : len;
}

static void publish_telemetry(uint32_t now)
{
    char   json[TLM_JSON_MAX];
    size_t len = (size_t)snprintf(json, sizeof(json),
                                  "{\"node_id\":\"%s\",\"ts_ms\":%lu,\"seq\":%lu,\"brake_pct\":%.1f",
                                  NODE_ID_STR, (unsigned long)now, (unsigned long)s_tlm_seq, (double)s_brake_pct);
    len = json_opt(json, sizeof(json), len, "tps_pct", s_tps_valid, s_tps_pct);
    len = json_opt(json, sizeof(json), len, "temp_c", (s_sensor_ok & ALERT_SENSOR_TEMP) != 0u, s_temp_c);
    len = json_opt(json, sizeof(json), len, "distance_cm", (s_sensor_ok & ALERT_SENSOR_DIST) != 0u, s_dist_cm);
    len = json_opt(json, sizeof(json), len, "speed_kmh", true, s_speed.speed_kmh);
    len = json_opt(json, sizeof(json), len, "odo_m", true, s_speed.odo_m);
#if BLE_ENABLE
    {
        ble_stats_t bs;
        ble_stats(&bs);
        int m = snprintf(json + len, sizeof(json) - len, ",\"ble_rx\":%lu,\"ble_tx\":%lu", (unsigned long)bs.rx,
                         (unsigned long)bs.tx);
        len   = ((m > 0) && ((size_t)m < sizeof(json) - len)) ? len + (size_t)m : len;
    }
#endif
    int n = snprintf(json + len, sizeof(json) - len, ",\"sensor_ok\":%u}", (unsigned)s_sensor_ok);
    len   = ((n > 0) && ((size_t)n < sizeof(json) - len)) ? len + (size_t)n : len;
    s_tlm_seq++; /* counts every sample, so a gap on the broker means loss */
    if (net_publish_telemetry(json, (int)len))
    {
        s_tlm_sent++;
    }
    else
    {
        s_tlm_drop++;
    }
}

/** Plain decimal text, one decimal place, or "null" when @p valid is false (interfaces/mqtt-topics.md). */
static void publish_sensor_value(net_sensor_t which, bool valid, float v)
{
    char txt[16];
    int  n = valid ? snprintf(txt, sizeof(txt), "%.1f", (double)v) : snprintf(txt, sizeof(txt), "null");
    (void)net_publish_sensor(which, txt, n); /* informative: dropped when the link is down */
}

/** One per-variable topic per call, round-robin. */
static void publish_sensor(void)
{
    static uint8_t s_slot = 0;
    switch (s_slot)
    {
    case NET_SENSOR_BRAKE_PCT:
        publish_sensor_value(NET_SENSOR_BRAKE_PCT, (s_sensor_ok & ALERT_SENSOR_BRAKE) != 0u, s_brake_pct);
        break;
    case NET_SENSOR_TPS_PCT:
        publish_sensor_value(NET_SENSOR_TPS_PCT, s_tps_valid, s_tps_pct);
        break;
    case NET_SENSOR_SPEED_KMH:
        publish_sensor_value(NET_SENSOR_SPEED_KMH, true, s_speed.speed_kmh); /* never null: from the model */
        break;
    case NET_SENSOR_TEMP_C:
        publish_sensor_value(NET_SENSOR_TEMP_C, (s_sensor_ok & ALERT_SENSOR_TEMP) != 0u, s_temp_c);
        break;
    default:
        publish_sensor_value(NET_SENSOR_DISTANCE_CM, (s_sensor_ok & ALERT_SENSOR_DIST) != 0u, s_dist_cm);
        break;
    }
    s_slot = (uint8_t)((s_slot + 1u) % (uint8_t)NET_SENSOR_COUNT);
}

void setup()
{
    Serial.begin(115200);
    Serial.printf("\n[%s] v2v protocol v%u.%u, F2 wifi+mqtt\n", NODE_ID_STR,
                  (unsigned)V2V_PROTOCOL_VERSION_MAJOR, (unsigned)V2V_PROTOCOL_VERSION_MINOR);

    /* Boot diagnostics, serial only (the MQTT payload contract is frozen). */
    Preferences prefs;
    prefs.begin("v2v", false);
    s_boot_count = prefs.getUInt("boots", 0) + 1;
    prefs.putUInt("boots", s_boot_count);
    prefs.getString("rst", "?").toCharArray(s_prev_rst, sizeof(s_prev_rst));
    prefs.getString("wd", "-").toCharArray(s_wd_reason, sizeof(s_wd_reason));
    s_reset_reason = reset_reason_str(esp_reset_reason());
    prefs.putString("rst", s_reset_reason);
    prefs.end();
    Serial.printf("[boot] count=%lu reset_reason=%s prev_rst=%s wd=\"%s\"\n", (unsigned long)s_boot_count,
                  s_reset_reason, s_prev_rst, s_wd_reason);

    io_init();
#if APP_ENABLE_FAN_PID
    fan_start();
#endif
    dht_init();
    lcd_start(); /* no-op with LCD_ENABLE 0 */
#if defined(BUZZER_SELFTEST) && BUZZER_SELFTEST
    io_buzzer_selftest();
#endif
    speed_model_init(&s_speed, NULL); /* defaults (target, to validate) */
    alert_init(&s_alert_ctx, NULL); /* bench defaults from firmware/common (ASSUMPTION, OPEN-005) */
    net_init();
    ble_start(); /* no-op with BLE_ENABLE 0; after net_init(): Wi-Fi first, then BLE (coexistence) */

    uint32_t now     = millis();
    s_next_brake_ms  = now;
    s_next_tlm_ms    = now + TELEMETRY_PERIOD_MS;
    s_next_status_ms = now + STATUS_LOG_MS;
    s_next_sensor_ms = now + SENSOR_SLOT_MS; /* offset from the 200 ms telemetry tick */
}

void loop()
{
    uint32_t now = millis();

    net_loop(now);
#if APP_ENABLE_FAN_PID
    fan_serial_poll(); /* the only Serial reader on node B (D-FAN-8) */
#endif

    if (due(now, &s_next_brake_ms, BRAKE_SAMPLE_MS))
    {
        sample_sensors(now);
    }

    if (io_button_pressed(now))
    {
        Serial.println("[btn] BOOT pressed");
        io_manual_feedback(now);
        raise_alert(V2V_ALERT_MANUAL, V2V_SEVERITY_INFO, now);
    }

    if (due(now, &s_next_tlm_ms, TELEMETRY_PERIOD_MS))
    {
        publish_telemetry(now);
    }

    if (due(now, &s_next_sensor_ms, SENSOR_SLOT_MS))
    {
        publish_sensor();
    }

    /* V2V alerts heard over BLE: the same actuation as an MQTT cmd, no broker involved; never re-broadcast. */
    ble_event_t bev;
    while (ble_poll(&bev))
    {
        if (bev.cmd.kind == ALERT_CMD_ALERT)
        {
            alert_t ra = {bev.cmd.alert_type, bev.cmd.severity, false};
            io_remote_alert(&ra, bev.cmd.duration_ms, now);
#if APP_ENABLE_FAN_PID
            if (ra.type == V2V_ALERT_HARD_BRAKE)
            {
                fan_on_alert(now, bev.cmd.duration_ms, "ble"); /* cooperative brake (D-FAN-6) */
            }
#endif
            s_rem_src   = LCD_SRC_BLE;
            s_rem_alert = ra;
            Serial.printf("[ble] rx alert %s/%s %lu ms from=%s seq=%lu rssi=%d (BLE, no broker)\n",
                          alert_type_str(bev.cmd.alert_type), severity_str(bev.cmd.severity),
                          (unsigned long)bev.cmd.duration_ms, bev.cmd.source_node, (unsigned long)bev.cmd.seq,
                          (int)bev.rssi);
        }
        else
        {
            io_remote_clear(now);
#if APP_ENABLE_FAN_PID
            fan_on_clear();
#endif
            Serial.printf("[ble] rx clear from=%s seq=%lu rssi=%d (BLE, no broker)\n", bev.cmd.origin,
                          (unsigned long)bev.cmd.seq, (int)bev.rssi);
        }
    }

    /* Remote commands (DEC-013): actuate only, never publish an alert (no loops). */
    net_cmd_t cmd;
    while (net_cmd_poll(&cmd))
    {
        if (cmd.kind == NET_CMD_ALERT)
        {
            alert_t ra = {cmd.alert_type, cmd.severity, false};
            io_remote_alert(&ra, cmd.duration_ms, now);
#if APP_ENABLE_FAN_PID
            if (ra.type == V2V_ALERT_HARD_BRAKE)
            {
                fan_on_alert(now, cmd.duration_ms, "mqtt"); /* cooperative brake (D-FAN-6) */
            }
#endif
            s_rem_src   = LCD_SRC_MQTT;
            s_rem_alert = ra;
            Serial.printf("[cmd] applied alert %s/%s %lu ms origin=%s seq=%lu source=%s\n",
                          alert_type_str(cmd.alert_type), severity_str(cmd.severity),
                          (unsigned long)cmd.duration_ms, cmd.origin, (unsigned long)cmd.seq,
                          (cmd.source_node[0] != 0) ? cmd.source_node : "-");
        }
        else
        {
            io_remote_clear(now);
#if APP_ENABLE_FAN_PID
            fan_on_clear();
#endif
            Serial.printf("[cmd] applied clear origin=%s seq=%lu\n", cmd.origin, (unsigned long)cmd.seq);
        }
    }

    alert_t         shown = io_effective_alert(&s_alert, now);
    alert_pattern_t p     = alert_pattern_for(&shown, now);
    io_apply(&p, now);

    if (due(now, &s_next_status_ms, STATUS_LOG_MS))
    {
        char diag[128];
        net_diag_str(diag, sizeof(diag));
#if APP_ENABLE_FAN_PID
        /* Fan fields go at the end of the [st] line, after the network diagnostics. */
        char         diag_fan[sizeof(diag) + 96];
        fan_status_t fs;
        fan_status(&fs);
        snprintf(diag_fan, sizeof(diag_fan), "%s fan=%.0frpm r=%.1f y=%.1f u=%.1f sup=%d mode=%c rej=%lu", diag,
                 (double)fs.rpm, (double)fs.ref, (double)fs.y, (double)fs.u, fs.sup, (fs.mode != 0) ? fs.mode : '-',
                 (unsigned long)fs.rej);
#define ST_TAIL diag_fan
#else
#define ST_TAIL diag
#endif
        ble_stats_t bs;
        ble_stats(&bs);
        Serial.printf("[st] wifi=%d mqtt=%d brake=%.1f%% (%lu mV) tps=%.1f%% (%lu mV) dist=%.1f cm (echo %lu us %s) temp=%.1f C speed=%.1f km/h odo=%.1f m sensor_ok=%u alert=%s remote=%d tlm sent=%lu drop=%lu boots=%lu rst=%s prev=%s wd=\"%s\" ble=%d tx=%lu rx=%lu dup=%lu bad=%lu self=%lu unk=%lu qdrop=%lu/%lu heap=%lu hmin=%lu %s\n",
                      (int)net_wifi_connected(), (int)net_mqtt_connected(), (double)s_brake_pct,
                      (unsigned long)s_brake_mv, (double)s_tps_pct, (unsigned long)s_tps_mv, (double)s_dist_cm,
                      (unsigned long)io_us_last_echo_us(), io_us_status(), (double)s_temp_c, (double)s_speed.speed_kmh, (double)s_speed.odo_m, (unsigned)s_sensor_ok, alert_type_str(s_alert.type),
                      (int)io_remote_active(now), (unsigned long)s_tlm_sent, (unsigned long)s_tlm_drop, (unsigned long)s_boot_count,
                      s_reset_reason, s_prev_rst, s_wd_reason, (int)ble_ready(), (unsigned long)bs.tx,
                      (unsigned long)bs.rx, (unsigned long)bs.dup, (unsigned long)bs.bad, (unsigned long)bs.self,
                      (unsigned long)bs.unknown, (unsigned long)bs.rx_drop, (unsigned long)bs.tx_drop,
                      (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(), ST_TAIL);
    }
}
