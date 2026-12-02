/**
 * @file test_v2v_adv.c
 * @brief Unity tests for firmware/common v2v_adv: CRC, wire layout, AD element, receive validation, mapping to
 *        alert_cmd_t, de-duplication (including a sender reboot) and transmit sequence numbers.
 */
#include <string.h>

#include "unity.h"

#include "v2v_adv.h"

void setUp(void) {}
void tearDown(void) {}

static v2v_packet_t sample(void)
{
    v2v_packet_t p = {0};
    p.version      = V2V_PROTOCOL_VERSION;
    p.alert_type   = V2V_ALERT_HARD_BRAKE;
    p.severity     = V2V_SEVERITY_CRITICAL;
    p.flags        = 0u;
    p.node_id      = 0x0001u;
    p.seq          = 17u;
    p.timestamp_ms = 123789u;
    return p;
}

/* A valid AD element with the CRC flag, ready to be corrupted by a test. */
static size_t valid_ad(uint8_t *out, size_t cap)
{
    v2v_packet_t p = sample();
    p.flags        = V2V_FLAG_CRC_PRESENT;
    return v2v_adv_encode(&p, out, cap);
}

/* ------------------------------------------------------------------------- */
/* CRC and wire layout                                                       */
/* ------------------------------------------------------------------------- */

static void test_crc16_check_value(void)
{
    /* CRC-16/CCITT-FALSE check value for "123456789" is 0x29B1. */
    TEST_ASSERT_EQUAL_HEX16(0x29B1, v2v_crc16((const uint8_t *)"123456789", 9u));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, v2v_crc16(NULL, 0u));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, v2v_crc16((const uint8_t *)"", 0u));
}

static void test_packet_write_matches_contract_example(void)
{
    /* interfaces/ble-adv.md: 02 02 02 00 | 01 00 | 11 00 | 8D E3 01 00 | 00 00 | 00 00 */
    static const uint8_t expect[16] = {0x02, 0x02, 0x02, 0x00, 0x01, 0x00, 0x11, 0x00,
                                       0x8D, 0xE3, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    v2v_packet_t p                  = sample();
    uint8_t raw[16];
    v2v_packet_write(&p, raw);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, raw, 16);
}

static void test_packet_round_trip(void)
{
    v2v_packet_t p = sample();
    p.flags        = V2V_FLAG_CRC_PRESENT | V2V_FLAG_CLEAR;
    p.crc16        = 0xBEEFu;
    p.reserved     = 0x1234u;
    p.seq          = 0xFFFEu;
    p.timestamp_ms = 0xA1B2C3D4u;
    uint8_t raw[16];
    v2v_packet_write(&p, raw);
    v2v_packet_t q;
    v2v_packet_read(raw, &q);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&p, &q, sizeof p);
    TEST_ASSERT_EQUAL_HEX8(0xD4, raw[8]); /* little-endian */
    TEST_ASSERT_EQUAL_HEX8(0xA1, raw[11]);
}

/* ------------------------------------------------------------------------- */
/* AD element                                                                */
/* ------------------------------------------------------------------------- */

static void test_encode_matches_contract_example(void)
{
    /* interfaces/ble-adv.md example (no CRC flag): 13 FF FF FF | packet bytes */
    static const uint8_t expect[20] = {0x13, 0xFF, 0xFF, 0xFF, 0x02, 0x02, 0x02, 0x00, 0x01, 0x00,
                                       0x11, 0x00, 0x8D, 0xE3, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    v2v_packet_t p                  = sample();
    uint8_t ad[V2V_BLE_AD_LEN];
    TEST_ASSERT_EQUAL_size_t(V2V_BLE_AD_LEN, v2v_adv_encode(&p, ad, sizeof ad));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, ad, 20);
}

static void test_encode_sets_crc_and_zeroes_reserved(void)
{
    v2v_packet_t p = sample();
    p.flags        = V2V_FLAG_CRC_PRESENT;
    p.reserved     = 0x5555u;
    p.crc16        = 0x0000u; /* ignored: computed here */
    uint8_t ad[V2V_BLE_AD_LEN];
    TEST_ASSERT_EQUAL_size_t(V2V_BLE_AD_LEN, v2v_adv_encode(&p, ad, sizeof ad));
    uint16_t crc = v2v_crc16(&ad[4], V2V_CRC_COVERED_LEN);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc & 0xFFu), ad[16]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 8), ad[17]);
    TEST_ASSERT_EQUAL_HEX8(0x00, ad[18]);
    TEST_ASSERT_EQUAL_HEX8(0x00, ad[19]);
}

static void test_encode_rejects_bad_arguments(void)
{
    v2v_packet_t p = sample();
    uint8_t ad[V2V_BLE_AD_LEN];
    TEST_ASSERT_EQUAL_size_t(0u, v2v_adv_encode(NULL, ad, sizeof ad));
    TEST_ASSERT_EQUAL_size_t(0u, v2v_adv_encode(&p, NULL, sizeof ad));
    TEST_ASSERT_EQUAL_size_t(0u, v2v_adv_encode(&p, ad, V2V_BLE_AD_LEN - 1u));
}

static void test_find_round_trip(void)
{
    uint8_t ad[V2V_BLE_AD_LEN];
    TEST_ASSERT_EQUAL_size_t(V2V_BLE_AD_LEN, valid_ad(ad, sizeof ad));
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_find(ad, sizeof ad, &out));
    TEST_ASSERT_EQUAL_UINT8(V2V_ALERT_HARD_BRAKE, out.alert_type);
    TEST_ASSERT_EQUAL_UINT8(V2V_SEVERITY_CRITICAL, out.severity);
    TEST_ASSERT_EQUAL_UINT16(1u, out.node_id);
    TEST_ASSERT_EQUAL_UINT16(17u, out.seq);
    TEST_ASSERT_EQUAL_UINT32(123789u, out.timestamp_ms);
}

static void test_find_skips_other_elements(void)
{
    uint8_t ad[3 + 6 + V2V_BLE_AD_LEN + 2];
    size_t n = 0u;
    ad[n++]  = 0x02; ad[n++] = 0x01; ad[n++] = 0x06;                   /* flags */
    ad[n++]  = 0x05; ad[n++] = 0xFF; ad[n++] = 0x4C; ad[n++] = 0x00;   /* other company's manufacturer data */
    ad[n++]  = 0x01; ad[n++] = 0x02;
    uint8_t v[V2V_BLE_AD_LEN];
    (void)valid_ad(v, sizeof v);
    memcpy(&ad[n], v, sizeof v);
    n += sizeof v;
    ad[n++] = 0x00; /* early termination / padding */
    ad[n++] = 0xAA;
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_find(ad, n, &out));
    TEST_ASSERT_EQUAL_UINT16(17u, out.seq);
}

static void test_find_no_manufacturer_data(void)
{
    static const uint8_t ad[] = {0x02, 0x01, 0x06, 0x05, 0x09, 'a', 'b', 'c', 'd'};
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_NO_MFR, v2v_adv_find(ad, sizeof ad, &out));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_NO_MFR, v2v_adv_find(ad, 0u, &out));
}

static void test_find_wrong_company(void)
{
    uint8_t ad[V2V_BLE_AD_LEN];
    (void)valid_ad(ad, sizeof ad);
    ad[2] = 0x4C; /* company ID low byte */
    ad[3] = 0x00;
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_COMPANY, v2v_adv_find(ad, sizeof ad, &out));
}

static void test_find_wrong_manufacturer_length(void)
{
    /* Our company ID but 17 bytes instead of 18. */
    uint8_t ad[V2V_BLE_AD_LEN];
    (void)valid_ad(ad, sizeof ad);
    ad[0] = (uint8_t)(ad[0] - 1u);
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_LENGTH, v2v_adv_find(ad, sizeof ad - 1u, &out));
    /* One byte too many. */
    uint8_t big[V2V_BLE_AD_LEN + 1u];
    (void)valid_ad(big, sizeof big);
    big[0] = (uint8_t)(big[0] + 1u);
    big[V2V_BLE_AD_LEN] = 0u;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_LENGTH, v2v_adv_find(big, sizeof big, &out));
}

static void test_find_truncated_structure(void)
{
    uint8_t ad[V2V_BLE_AD_LEN];
    (void)valid_ad(ad, sizeof ad);
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_LENGTH, v2v_adv_find(ad, sizeof ad - 3u, &out));
}

static void test_find_bad_arguments(void)
{
    uint8_t ad[V2V_BLE_AD_LEN];
    (void)valid_ad(ad, sizeof ad);
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_ARG, v2v_adv_find(NULL, 20u, &out));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_ARG, v2v_adv_find(ad, sizeof ad, NULL));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_ARG, v2v_adv_decode_mfr(NULL, 18u, &out));
}

/* ------------------------------------------------------------------------- */
/* Validation of the packet                                                  */
/* ------------------------------------------------------------------------- */

static v2v_adv_status_t decode_with(void (*mut)(uint8_t *ad))
{
    uint8_t ad[V2V_BLE_AD_LEN];
    (void)valid_ad(ad, sizeof ad);
    if (mut != NULL)
    {
        mut(ad);
    }
    v2v_packet_t out;
    return v2v_adv_decode_mfr(&ad[2], V2V_BLE_MFR_LEN, &out);
}

static void mut_version_major(uint8_t *ad) { ad[4] = 0x12; }
static void mut_version_minor(uint8_t *ad) { ad[4] = 0x0F; }
static void mut_type_none(uint8_t *ad) { ad[5] = 0x00; }
static void mut_type_high(uint8_t *ad) { ad[5] = 0x05; }
static void mut_severity(uint8_t *ad) { ad[6] = 0x03; }
static void mut_payload_bit(uint8_t *ad) { ad[10] ^= 0x01; } /* inside the CRC-covered bytes */
static void mut_crc(uint8_t *ad) { ad[16] ^= 0xFF; }
static void mut_no_crc_flag(uint8_t *ad) { ad[7] = 0x00; ad[16] ^= 0xFF; } /* CRC not claimed: not checked */
static void mut_reserved(uint8_t *ad) { ad[18] = 0x77; ad[19] = 0x77; }

static void test_decode_validation(void)
{
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, decode_with(NULL));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_VERSION, decode_with(mut_version_major));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_CRC, decode_with(mut_version_minor)); /* major 0 accepted; the CRC then fails */
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_FIELD, decode_with(mut_type_none));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_FIELD, decode_with(mut_type_high));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_FIELD, decode_with(mut_severity));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_CRC, decode_with(mut_payload_bit));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_CRC, decode_with(mut_crc));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, decode_with(mut_no_crc_flag));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, decode_with(mut_reserved));          /* reserved ignored on receive */
}

static void test_decode_accepts_other_minor_when_crc_not_used(void)
{
    v2v_packet_t p = sample();
    p.version      = 0x01; /* v0.1 */
    uint8_t ad[V2V_BLE_AD_LEN];
    TEST_ASSERT_EQUAL_size_t(V2V_BLE_AD_LEN, v2v_adv_encode(&p, ad, sizeof ad));
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_find(ad, sizeof ad, &out));
    TEST_ASSERT_EQUAL_HEX8(0x01, out.version);
}

static void test_decode_unknown_flag_bits_ignored(void)
{
    v2v_packet_t p = sample();
    p.flags        = 0xF0u; /* no known bit set, unknown bits only */
    uint8_t ad[V2V_BLE_AD_LEN];
    (void)v2v_adv_encode(&p, ad, sizeof ad);
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_find(ad, sizeof ad, &out));
}

/* ------------------------------------------------------------------------- */
/* Mapping to alert_cmd_t                                                    */
/* ------------------------------------------------------------------------- */

static void test_to_cmd_alert(void)
{
    v2v_packet_t p = sample();
    alert_cmd_t c;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_to_cmd(&p, 0x0002u, &c));
    TEST_ASSERT_EQUAL_INT(ALERT_CMD_ALERT, c.kind);
    TEST_ASSERT_EQUAL_UINT32(17u, c.seq);
    TEST_ASSERT_EQUAL_STRING("ble-rw612-a", c.origin);
    TEST_ASSERT_EQUAL_STRING("rw612-a", c.source_node);
    TEST_ASSERT_EQUAL_INT(V2V_ALERT_HARD_BRAKE, c.alert_type);
    TEST_ASSERT_EQUAL_INT(V2V_SEVERITY_CRITICAL, c.severity);
    TEST_ASSERT_EQUAL_UINT32(V2V_BLE_RX_ALERT_MS, c.duration_ms);
    TEST_ASSERT_EQUAL_UINT32(ALERT_CMD_DURATION_DEFAULT_MS, c.duration_ms);
}

static void test_to_cmd_clear(void)
{
    v2v_packet_t p = sample();
    p.node_id      = 0x0002u;
    p.flags        = V2V_FLAG_CLEAR;
    alert_cmd_t c;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_to_cmd(&p, 0x0001u, &c));
    TEST_ASSERT_EQUAL_INT(ALERT_CMD_CLEAR, c.kind);
    TEST_ASSERT_EQUAL_STRING("ble-esp32-b", c.origin);
    TEST_ASSERT_EQUAL_UINT32(17u, c.seq);
}

static void test_to_cmd_rejects_unknown_and_own_node(void)
{
    v2v_packet_t p = sample();
    alert_cmd_t c;
    p.node_id = 0x0042u;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_NODE, v2v_adv_to_cmd(&p, 0x0001u, &c));
    p.node_id = 0x0001u;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_SELF, v2v_adv_to_cmd(&p, 0x0001u, &c));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_ARG, v2v_adv_to_cmd(NULL, 0x0001u, &c));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_ARG, v2v_adv_to_cmd(&p, 0x0002u, NULL));
}

static void test_node_names(void)
{
    TEST_ASSERT_EQUAL_STRING("rw612-a", v2v_adv_node_name(0x0001u));
    TEST_ASSERT_EQUAL_STRING("esp32-b", v2v_adv_node_name(0x0002u));
    TEST_ASSERT_NULL(v2v_adv_node_name(0x0100u));
    TEST_ASSERT_EQUAL_STRING("ble-esp32-b", v2v_adv_origin(0x0002u));
    TEST_ASSERT_NULL(v2v_adv_origin(0u));
}

/* ------------------------------------------------------------------------- */
/* Transmit sequence and de-duplication                                      */
/* ------------------------------------------------------------------------- */

static void test_tx_make_alert_and_clear(void)
{
    v2v_adv_tx_t tx;
    v2v_adv_tx_init(&tx, 0x0001u, 0xFFFFu);
    v2v_packet_t a, c;
    TEST_ASSERT_TRUE(v2v_adv_tx_make(&tx, V2V_ALERT_OBSTACLE, V2V_SEVERITY_WARNING, false, 1000u, &a));
    TEST_ASSERT_TRUE(v2v_adv_tx_make(&tx, V2V_ALERT_OBSTACLE, V2V_SEVERITY_WARNING, true, 2500u, &c));
    TEST_ASSERT_EQUAL_HEX8(V2V_PROTOCOL_VERSION, a.version);
    TEST_ASSERT_EQUAL_HEX8(V2V_FLAG_CRC_PRESENT, a.flags);
    TEST_ASSERT_EQUAL_HEX8(V2V_FLAG_CRC_PRESENT | V2V_FLAG_CLEAR, c.flags);
    TEST_ASSERT_EQUAL_UINT16(0xFFFFu, a.seq);
    TEST_ASSERT_EQUAL_UINT16(0x0000u, c.seq); /* wraps */
    TEST_ASSERT_EQUAL_UINT16(0x0001u, tx.seq);
    TEST_ASSERT_EQUAL_UINT16(1u, a.node_id);
    TEST_ASSERT_EQUAL_UINT32(2500u, c.timestamp_ms);
    /* what we build is what the receiver accepts */
    uint8_t ad[V2V_BLE_AD_LEN];
    TEST_ASSERT_EQUAL_size_t(V2V_BLE_AD_LEN, v2v_adv_encode(&c, ad, sizeof ad));
    v2v_packet_t out;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_find(ad, sizeof ad, &out));
    TEST_ASSERT_TRUE((out.flags & V2V_FLAG_CLEAR) != 0u);
}

static void test_tx_make_rejects_invalid_and_keeps_seq(void)
{
    v2v_adv_tx_t tx;
    v2v_adv_tx_init(&tx, 0x0002u, 7u);
    v2v_packet_t p;
    TEST_ASSERT_FALSE(v2v_adv_tx_make(&tx, V2V_ALERT_NONE, V2V_SEVERITY_INFO, false, 0u, &p));
    TEST_ASSERT_FALSE(v2v_adv_tx_make(&tx, (v2v_alert_type_t)9, V2V_SEVERITY_INFO, false, 0u, &p));
    TEST_ASSERT_FALSE(v2v_adv_tx_make(&tx, V2V_ALERT_MANUAL, (v2v_severity_t)3, false, 0u, &p));
    TEST_ASSERT_EQUAL_UINT16(7u, tx.seq);
    TEST_ASSERT_FALSE(v2v_adv_tx_make(NULL, V2V_ALERT_MANUAL, V2V_SEVERITY_INFO, false, 0u, &p));
}

/* The burst repeats the same packet: only the first copy is applied. */
static void test_dedupe_burst_repeats(void)
{
    alert_cmd_dedupe_t d;
    alert_cmd_dedupe_init(&d);
    v2v_packet_t p = sample();
    alert_cmd_t c;
    int applied = 0;
    for (int i = 0; i < 25; i++)
    {
        TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_to_cmd(&p, 0x0002u, &c));
        if (!alert_cmd_dedupe_seen(&d, &c))
        {
            applied++;
        }
    }
    TEST_ASSERT_EQUAL_INT(1, applied);
}

/* A new alert (new seq) from the same node is applied; the same seq from the other node is a different key. */
static void test_dedupe_new_seq_and_other_node(void)
{
    alert_cmd_dedupe_t d;
    alert_cmd_dedupe_init(&d);
    v2v_packet_t a = sample();
    v2v_packet_t b = sample();
    b.seq          = 18u;
    v2v_packet_t o = sample();
    o.node_id      = 0x0002u;
    alert_cmd_t c;
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_to_cmd(&a, 0x0099u, &c));
    TEST_ASSERT_FALSE(alert_cmd_dedupe_seen(&d, &c));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_to_cmd(&b, 0x0099u, &c));
    TEST_ASSERT_FALSE(alert_cmd_dedupe_seen(&d, &c));
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_to_cmd(&o, 0x0099u, &c));
    TEST_ASSERT_FALSE(alert_cmd_dedupe_seen(&d, &c));
}

/* A sender that restarts its counter at the same seq is dropped (why the contract demands a random start). */
static void test_dedupe_reboot_collision_and_random_start(void)
{
    alert_cmd_dedupe_t d;
    alert_cmd_dedupe_init(&d);
    alert_cmd_t c;
    v2v_packet_t p;
    v2v_adv_tx_t tx;

    v2v_adv_tx_init(&tx, 0x0001u, 0u); /* boot 1 starts at 0 (the bad choice) */
    TEST_ASSERT_TRUE(v2v_adv_tx_make(&tx, V2V_ALERT_HARD_BRAKE, V2V_SEVERITY_CRITICAL, false, 0u, &p));
    (void)v2v_adv_to_cmd(&p, 0x0002u, &c);
    TEST_ASSERT_FALSE(alert_cmd_dedupe_seen(&d, &c));

    v2v_adv_tx_init(&tx, 0x0001u, 0u); /* reboot, same start: the new alert looks like a repeat */
    TEST_ASSERT_TRUE(v2v_adv_tx_make(&tx, V2V_ALERT_HARD_BRAKE, V2V_SEVERITY_CRITICAL, false, 0u, &p));
    (void)v2v_adv_to_cmd(&p, 0x0002u, &c);
    TEST_ASSERT_TRUE(alert_cmd_dedupe_seen(&d, &c));

    v2v_adv_tx_init(&tx, 0x0001u, 0x5A5Au); /* reboot with a different start: accepted */
    TEST_ASSERT_TRUE(v2v_adv_tx_make(&tx, V2V_ALERT_HARD_BRAKE, V2V_SEVERITY_CRITICAL, false, 0u, &p));
    (void)v2v_adv_to_cmd(&p, 0x0002u, &c);
    TEST_ASSERT_FALSE(alert_cmd_dedupe_seen(&d, &c));
}

static void test_status_names(void)
{
    TEST_ASSERT_EQUAL_STRING("OK", v2v_adv_status_name(V2V_ADV_OK));
    TEST_ASSERT_EQUAL_STRING("ERR_CRC", v2v_adv_status_name(V2V_ADV_ERR_CRC));
    TEST_ASSERT_EQUAL_STRING("ERR_SELF", v2v_adv_status_name(V2V_ADV_ERR_SELF));
    TEST_ASSERT_EQUAL_STRING("ERR_?", v2v_adv_status_name((v2v_adv_status_t)99));
}

/* v0.3: the advertising data also carries a Complete Local Name ("V2V-A" / "V2V-B"); the receiver must find the
 * packet with the name after or before it, and the name must never decide anything. */
static size_t name_el(uint8_t *out, const char *name)
{
    size_t len = strlen(name);
    out[0]     = (uint8_t)(len + 1u);
    out[1]     = (uint8_t)V2V_BLE_AD_TYPE_NAME;
    memcpy(&out[2], name, len);
    return len + 2u;
}

static void test_find_with_local_name(void)
{
    uint8_t v[V2V_BLE_AD_LEN];
    (void)valid_ad(v, sizeof v);
    uint8_t ad[V2V_BLE_LEGACY_ADV_MAX];
    v2v_packet_t out;

    /* mfr first, then the name: the order the nodes send */
    size_t n = 0u;
    memcpy(ad, v, sizeof v);
    n += sizeof v;
    n += name_el(&ad[n], V2V_BLE_NAME_ESP32_B);
    TEST_ASSERT_EQUAL_size_t(27u, n);
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_find(ad, n, &out));
    TEST_ASSERT_EQUAL_UINT16(1u, out.node_id); /* from the packet, not from the name */
    TEST_ASSERT_EQUAL_UINT16(17u, out.seq);

    /* name first (another stack may reorder), plus Flags: worst case 30 of 31 */
    n = 0u;
    ad[n++] = 0x02; ad[n++] = 0x01; ad[n++] = 0x04; /* flags: BR/EDR not supported */
    n += name_el(&ad[n], V2V_BLE_NAME_RW612_A);
    memcpy(&ad[n], v, sizeof v);
    n += sizeof v;
    TEST_ASSERT_EQUAL_size_t(30u, n);
    TEST_ASSERT_TRUE(n <= V2V_BLE_LEGACY_ADV_MAX);
    TEST_ASSERT_EQUAL_INT(V2V_ADV_OK, v2v_adv_find(ad, n, &out));
    TEST_ASSERT_EQUAL_UINT16(17u, out.seq);

    /* a name alone (any device called "V2V-A") is not a packet */
    n = name_el(ad, V2V_BLE_NAME_RW612_A);
    TEST_ASSERT_EQUAL_INT(V2V_ADV_ERR_NO_MFR, v2v_adv_find(ad, n, &out));
}

static void test_name_budget(void)
{
    TEST_ASSERT_TRUE(strlen(V2V_BLE_NAME_RW612_A) <= V2V_BLE_NAME_MAX_LEN);
    TEST_ASSERT_TRUE(strlen(V2V_BLE_NAME_ESP32_B) <= V2V_BLE_NAME_MAX_LEN);
    /* Flags (3) + MFR element + name header (2) + longest name fits the legacy payload */
    TEST_ASSERT_EQUAL_UINT(V2V_BLE_LEGACY_ADV_MAX, 3u + V2V_BLE_AD_LEN + 2u + V2V_BLE_NAME_MAX_LEN);
}

static void test_constants_consistent(void)
{
    TEST_ASSERT_EQUAL_UINT(18u, V2V_BLE_MFR_LEN);
    TEST_ASSERT_EQUAL_UINT(V2V_BLE_MFR_LEN + 2u, V2V_BLE_AD_LEN);
    TEST_ASSERT_EQUAL_UINT(V2V_PACKET_SIZE + 2u, V2V_BLE_MFR_LEN);
    TEST_ASSERT_TRUE(V2V_BLE_AD_LEN <= 31u); /* legacy advertising payload */
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, V2V_BLE_COMPANY_ID);
    TEST_ASSERT_EQUAL_UINT(ALERT_CMD_DURATION_DEFAULT_MS, V2V_BLE_RX_ALERT_MS);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc16_check_value);
    RUN_TEST(test_packet_write_matches_contract_example);
    RUN_TEST(test_packet_round_trip);
    RUN_TEST(test_encode_matches_contract_example);
    RUN_TEST(test_encode_sets_crc_and_zeroes_reserved);
    RUN_TEST(test_encode_rejects_bad_arguments);
    RUN_TEST(test_find_round_trip);
    RUN_TEST(test_find_skips_other_elements);
    RUN_TEST(test_find_no_manufacturer_data);
    RUN_TEST(test_find_wrong_company);
    RUN_TEST(test_find_wrong_manufacturer_length);
    RUN_TEST(test_find_truncated_structure);
    RUN_TEST(test_find_bad_arguments);
    RUN_TEST(test_decode_validation);
    RUN_TEST(test_decode_accepts_other_minor_when_crc_not_used);
    RUN_TEST(test_decode_unknown_flag_bits_ignored);
    RUN_TEST(test_to_cmd_alert);
    RUN_TEST(test_to_cmd_clear);
    RUN_TEST(test_to_cmd_rejects_unknown_and_own_node);
    RUN_TEST(test_node_names);
    RUN_TEST(test_tx_make_alert_and_clear);
    RUN_TEST(test_tx_make_rejects_invalid_and_keeps_seq);
    RUN_TEST(test_dedupe_burst_repeats);
    RUN_TEST(test_dedupe_new_seq_and_other_node);
    RUN_TEST(test_dedupe_reboot_collision_and_random_start);
    RUN_TEST(test_status_names);
    RUN_TEST(test_constants_consistent);
    RUN_TEST(test_find_with_local_name);
    RUN_TEST(test_name_budget);
    return UNITY_END();
}
