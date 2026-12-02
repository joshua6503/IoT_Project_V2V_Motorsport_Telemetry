/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/src/v2v_adv.c
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file v2v_adv.c
 * @brief See v2v_adv.h.
 */
#include "v2v_adv.h"

#include <string.h>

#define MFR_COMPANY_LEN 2u

/* Known nodes (interfaces/README.md identifier mapping). */
typedef struct
{
    uint16_t id;
    const char *name;
    const char *origin;
} node_entry_t;

static const node_entry_t k_nodes[] = {
    {0x0001u, "rw612-a", "ble-rw612-a"},
    {0x0002u, "esp32-b", "ble-esp32-b"},
};

static const node_entry_t *find_node(uint16_t id)
{
    for (size_t i = 0u; i < (sizeof k_nodes / sizeof k_nodes[0]); i++)
    {
        if (k_nodes[i].id == id)
        {
            return &k_nodes[i];
        }
    }
    return NULL;
}

const char *v2v_adv_status_name(v2v_adv_status_t s)
{
    switch (s)
    {
        case V2V_ADV_OK:          return "OK";
        case V2V_ADV_ERR_ARG:     return "ERR_ARG";
        case V2V_ADV_ERR_NO_MFR:  return "ERR_NO_MFR";
        case V2V_ADV_ERR_COMPANY: return "ERR_COMPANY";
        case V2V_ADV_ERR_LENGTH:  return "ERR_LENGTH";
        case V2V_ADV_ERR_VERSION: return "ERR_VERSION";
        case V2V_ADV_ERR_FIELD:   return "ERR_FIELD";
        case V2V_ADV_ERR_CRC:     return "ERR_CRC";
        case V2V_ADV_ERR_NODE:    return "ERR_NODE";
        case V2V_ADV_ERR_SELF:    return "ERR_SELF";
        default:                  return "ERR_?";
    }
}

uint16_t v2v_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    if (data == NULL)
    {
        return crc;
    }
    for (size_t i = 0u; i < len; i++)
    {
        crc = (uint16_t)(crc ^ (uint16_t)((uint16_t)data[i] << 8));
        for (uint8_t b = 0u; b < 8u; b++)
        {
            crc = ((crc & 0x8000u) != 0u) ? (uint16_t)((uint16_t)(crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void v2v_packet_write(const v2v_packet_t *pkt, uint8_t *out)
{
    if ((pkt == NULL) || (out == NULL))
    {
        return;
    }
    out[0] = pkt->version;
    out[1] = pkt->alert_type;
    out[2] = pkt->severity;
    out[3] = pkt->flags;
    put16(&out[4], pkt->node_id);
    put16(&out[6], pkt->seq);
    put32(&out[8], pkt->timestamp_ms);
    put16(&out[12], pkt->crc16);
    put16(&out[14], pkt->reserved);
}

void v2v_packet_read(const uint8_t *in, v2v_packet_t *pkt)
{
    if ((in == NULL) || (pkt == NULL))
    {
        return;
    }
    pkt->version      = in[0];
    pkt->alert_type   = in[1];
    pkt->severity     = in[2];
    pkt->flags        = in[3];
    pkt->node_id      = get16(&in[4]);
    pkt->seq          = get16(&in[6]);
    pkt->timestamp_ms = get32(&in[8]);
    pkt->crc16        = get16(&in[12]);
    pkt->reserved     = get16(&in[14]);
}

size_t v2v_adv_encode(const v2v_packet_t *pkt, uint8_t *out, size_t cap)
{
    if ((pkt == NULL) || (out == NULL) || (cap < V2V_BLE_AD_LEN))
    {
        return 0u;
    }
    v2v_packet_t p = *pkt;
    p.reserved     = 0u;
    uint8_t raw[V2V_PACKET_SIZE];
    v2v_packet_write(&p, raw);
    if ((p.flags & V2V_FLAG_CRC_PRESENT) != 0u)
    {
        p.crc16 = v2v_crc16(raw, V2V_CRC_COVERED_LEN);
        put16(&raw[12], p.crc16);
    }
    out[0] = (uint8_t)(1u + V2V_BLE_MFR_LEN); /* AD type byte + manufacturer data */
    out[1] = V2V_BLE_AD_TYPE_MFR;
    put16(&out[2], (uint16_t)V2V_BLE_COMPANY_ID);
    (void)memcpy(&out[2u + MFR_COMPANY_LEN], raw, V2V_PACKET_SIZE);
    return V2V_BLE_AD_LEN;
}

v2v_adv_status_t v2v_adv_decode_mfr(const uint8_t *mfr, size_t len, v2v_packet_t *out)
{
    if ((mfr == NULL) || (out == NULL))
    {
        return V2V_ADV_ERR_ARG;
    }
    if (len != V2V_BLE_MFR_LEN)
    {
        return V2V_ADV_ERR_LENGTH;
    }
    if (get16(mfr) != (uint16_t)V2V_BLE_COMPANY_ID)
    {
        return V2V_ADV_ERR_COMPANY;
    }
    const uint8_t *raw = &mfr[MFR_COMPANY_LEN];
    v2v_packet_t p;
    v2v_packet_read(raw, &p);
    if ((uint8_t)(p.version >> 4) != (uint8_t)V2V_PROTOCOL_VERSION_MAJOR)
    {
        return V2V_ADV_ERR_VERSION;
    }
    if ((p.alert_type < (uint8_t)V2V_ALERT_MANUAL) || (p.alert_type > (uint8_t)V2V_ALERT_OVERTEMP) ||
        (p.severity > (uint8_t)V2V_SEVERITY_CRITICAL))
    {
        return V2V_ADV_ERR_FIELD;
    }
    if (((p.flags & V2V_FLAG_CRC_PRESENT) != 0u) && (p.crc16 != v2v_crc16(raw, V2V_CRC_COVERED_LEN)))
    {
        return V2V_ADV_ERR_CRC;
    }
    *out = p;
    return V2V_ADV_OK;
}

v2v_adv_status_t v2v_adv_find(const uint8_t *ad, size_t len, v2v_packet_t *out)
{
    if ((ad == NULL) || (out == NULL))
    {
        return V2V_ADV_ERR_ARG;
    }
    bool seen_mfr = false;
    size_t i      = 0u;
    while (i < len)
    {
        size_t l = ad[i]; /* length of type + data */
        if (l == 0u)
        {
            break; /* early termination: the rest is padding */
        }
        if ((i + 1u + l) > len)
        {
            return V2V_ADV_ERR_LENGTH; /* truncated element */
        }
        if (ad[i + 1u] == V2V_BLE_AD_TYPE_MFR)
        {
            const uint8_t *mfr = &ad[i + 2u];
            size_t mfr_len     = l - 1u;
            seen_mfr           = true;
            if ((mfr_len >= MFR_COMPANY_LEN) && (get16(mfr) == (uint16_t)V2V_BLE_COMPANY_ID))
            {
                return v2v_adv_decode_mfr(mfr, mfr_len, out);
            }
        }
        i += 1u + l;
    }
    return seen_mfr ? V2V_ADV_ERR_COMPANY : V2V_ADV_ERR_NO_MFR;
}

const char *v2v_adv_node_name(uint16_t node_id)
{
    const node_entry_t *n = find_node(node_id);
    return (n != NULL) ? n->name : NULL;
}

const char *v2v_adv_origin(uint16_t node_id)
{
    const node_entry_t *n = find_node(node_id);
    return (n != NULL) ? n->origin : NULL;
}

v2v_adv_status_t v2v_adv_to_cmd(const v2v_packet_t *pkt, uint16_t self_node_id, alert_cmd_t *out)
{
    if ((pkt == NULL) || (out == NULL))
    {
        return V2V_ADV_ERR_ARG;
    }
    const node_entry_t *n = find_node(pkt->node_id);
    if (n == NULL)
    {
        return V2V_ADV_ERR_NODE;
    }
    if (pkt->node_id == self_node_id)
    {
        return V2V_ADV_ERR_SELF;
    }
    (void)memset(out, 0, sizeof *out);
    out->kind = ((pkt->flags & V2V_FLAG_CLEAR) != 0u) ? ALERT_CMD_CLEAR : ALERT_CMD_ALERT;
    out->seq  = pkt->seq;
    (void)strcpy(out->origin, n->origin);
    if (out->kind == ALERT_CMD_ALERT)
    {
        out->alert_type  = (v2v_alert_type_t)pkt->alert_type;
        out->severity    = (v2v_severity_t)pkt->severity;
        out->duration_ms = V2V_BLE_RX_ALERT_MS;
        (void)strcpy(out->source_node, n->name);
    }
    return V2V_ADV_OK;
}

void v2v_adv_tx_init(v2v_adv_tx_t *tx, uint16_t node_id, uint16_t seed)
{
    if (tx == NULL)
    {
        return;
    }
    tx->node_id = node_id;
    tx->seq     = seed;
}

bool v2v_adv_tx_make(v2v_adv_tx_t *tx, v2v_alert_type_t type, v2v_severity_t severity, bool clear, uint32_t ts_ms,
                     v2v_packet_t *out)
{
    if ((tx == NULL) || (out == NULL))
    {
        return false;
    }
    (void)memset(out, 0, sizeof *out);
    if (((uint8_t)type < (uint8_t)V2V_ALERT_MANUAL) || ((uint8_t)type > (uint8_t)V2V_ALERT_OVERTEMP) ||
        ((uint8_t)severity > (uint8_t)V2V_SEVERITY_CRITICAL))
    {
        return false;
    }
    out->version      = V2V_PROTOCOL_VERSION;
    out->alert_type   = (uint8_t)type;
    out->severity     = (uint8_t)severity;
    out->flags        = (uint8_t)(V2V_FLAG_CRC_PRESENT | (clear ? V2V_FLAG_CLEAR : 0u));
    out->node_id      = tx->node_id;
    out->seq          = tx->seq;
    out->timestamp_ms = ts_ms;
    tx->seq           = (uint16_t)(tx->seq + 1u);
    return true;
}
