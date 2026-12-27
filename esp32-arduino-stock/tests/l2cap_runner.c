#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>

// Compile the real dependency source, with only ESP SDK services mocked.
#include DS4_L2CAP_SOURCE

static unsigned requests, configs, responses, enables, disables, disconnects, acks;
static uint16_t next_cid, last_psm, last_config_cid, last_response;
static bool connect_ok, config_ok, response_ok;
static BD_ADDR target = {0x8c, 0x41, 0xf2, 0xae, 0xe2, 0xb9};

void host_log(const char* tag, const char* format, ...) {
    (void)tag;
    (void)format;
}

uint16_t L2CA_Register(uint16_t psm, tL2CAP_APPL_INFO* callbacks) {
    assert(callbacks->pL2CA_ConnectCfm_Cb == ps4_l2cap_connect_cfm_cback);
    return psm;
}
void L2CA_Deregister(uint16_t psm) {}
bool BTM_SetSecurityLevel(bool originator, const char* name, uint8_t id,
                         uint16_t level, uint16_t psm, uint32_t proto, uint32_t channel) {
    return true;
}
uint16_t L2CA_ErtmConnectReq(uint16_t psm, BD_ADDR address, tL2CAP_ERTM_INFO* info) {
    ++requests;
    last_psm = psm;
    assert(!memcmp(address, target, sizeof(target)));
    return connect_ok ? next_cid++ : 0;
}
bool L2CA_ErtmConnectRsp(BD_ADDR address, uint8_t id, uint16_t cid, uint16_t result,
                       uint16_t status, tL2CAP_ERTM_INFO* info) {
    last_response = result;
    return response_ok;
}
bool L2CA_ConfigReq(uint16_t cid, tL2CAP_CFG_INFO* cfg) {
    ++configs;
    last_config_cid = cid;
    assert(cfg->mtu_present && cfg->mtu == 672 && !cfg->fcr_present);
    return config_ok;
}
bool L2CA_ConfigRsp(uint16_t cid, tL2CAP_CFG_INFO* cfg) {
    ++responses;
    assert(cfg->result == L2CAP_CFG_OK);
    return response_ok;
}
bool L2CA_DisconnectReq(uint16_t cid) {
    ++disconnects;
    return true;
}
bool L2CA_DisconnectRsp(uint16_t cid) {
    ++acks;
    return true;
}
uint8_t L2CA_DataWrite(uint16_t cid, BT_HDR* buffer) {
    free(buffer);
    return L2CAP_DW_SUCCESS;
}
void ps4ConnectEvent(uint8_t connected) {
    if (connected) ++enables;
    else ++disables;
}
void parsePacket(uint8_t* data) {}

static void reset(void) {
    ps4_l2cap_abort(0);
    requests = configs = responses = enables = disables = disconnects = acks = 0;
    next_cid = 0x40;
    last_psm = last_config_cid = last_response = 0;
    connect_ok = config_ok = response_ok = true;
    ps4_l2cap_init_services();
}

static void configure(uint16_t cid, bool peer_first) {
    tL2CAP_CFG_INFO cfg = {.mtu_present = true, .mtu = 672};
    if (peer_first) {
        ps4_l2cap_config_ind_cback(cid, &cfg);
        ps4_l2cap_config_cfm_cback(cid, &cfg);
    } else {
        ps4_l2cap_config_cfm_cback(cid, &cfg);
        ps4_l2cap_config_ind_cback(cid, &cfg);
    }
}

int main(void) {
    for (unsigned order = 0; order < 2; ++order) {
        reset();
        assert(ps4_l2cap_connect(target) == 0x40);
        assert(requests == 1 && last_psm == BT_PSM_HID_CONTROL);
        assert(ps4_l2cap_reconnect() == -1 && requests == 1);
        BD_ADDR other = {2, 1, 2, 3, 4, 5};
        assert(ps4_l2cap_connect(other) == -1);
        assert(!memcmp(g_bd_addr, target, sizeof(target)));
        ps4_l2cap_connect_cfm_cback(0x40, L2CAP_CONN_OK);
        assert(configs == 1 && last_config_cid == 0x40);
        tL2CAP_CFG_INFO cfg = {0};
        if (order) ps4_l2cap_config_cfm_cback(0x40, &cfg);
        else ps4_l2cap_config_ind_cback(0x40, &cfg);
        assert(requests == 1 && !enables);
        if (order) ps4_l2cap_config_ind_cback(0x40, &cfg);
        else ps4_l2cap_config_cfm_cback(0x40, &cfg);
        assert(requests == 2 && last_psm == BT_PSM_HID_INTERRUPT);
        assert(l2cap_interrupt_channel == 0x41 && !enables);
        ps4_l2cap_connect_cfm_cback(0x41, L2CAP_CONN_OK);
        assert(configs == 2 && last_config_cid == 0x41);
        configure(0x41, order != 0);
        assert(is_connected && enables == 1);
        configure(0x41, true);
        assert(enables == 1 && requests == 2);
        assert(ps4_l2cap_reconnect() == -1 && requests == 2);
        ps4_l2cap_disconnect_ind_cback(0x41, true);
        assert(!is_connected && !l2cap_control_channel && !l2cap_interrupt_channel);
        assert(acks == 1 && disconnects == 1 && disables == 1);
        assert(ps4_l2cap_reconnect() == 0x42);
        ps4_l2cap_disconnect_cfm_cback(0x40, 0);  // Stale callback.
        assert(l2cap_control_channel == 0x42);
    }

    reset();
    connect_ok = false;
    assert(ps4_l2cap_connect(target) == -1 && !link_busy);
    reset();
    assert(ps4_l2cap_connect(target) == 0x40);
    ps4_l2cap_connect_cfm_cback(0x40, 4);
    assert(!link_busy && !l2cap_control_channel && !disconnects);

    reset();
    assert(ps4_l2cap_connect(target) == 0x40);
    config_ok = false;
    ps4_l2cap_connect_cfm_cback(0x40, 0);
    assert(!link_busy && disconnects == 1 && !enables);

    reset();
    assert(ps4_l2cap_connect(target) == 0x40);
    ps4_l2cap_connect_cfm_cback(0x40, 0);
    tL2CAP_CFG_INFO cfg = {.result = L2CAP_CFG_PENDING};
    ps4_l2cap_config_cfm_cback(0x40, &cfg);
    assert(link_busy && !control_local_configured);
    cfg.result = L2CAP_CFG_UNACCEPTABLE_PARAMS;
    ps4_l2cap_config_cfm_cback(0x40, &cfg);
    assert(!link_busy && disconnects == 1 && !enables);

    reset();
    assert(ps4_l2cap_connect(target) == 0x40);
    ps4_l2cap_connect_cfm_cback(0x40, 0);
    connect_ok = false;  // Interrupt channel allocation fails.
    configure(0x40, true);
    assert(!link_busy && disconnects == 1 && !enables);

    reset();
    assert(ps4_l2cap_connect(target) == 0x40);
    ps4_l2cap_connect_cfm_cback(0x40, 0);
    response_ok = false;
    cfg.result = 0;
    ps4_l2cap_config_ind_cback(0x40, &cfg);
    assert(!link_busy && disconnects == 1 && !enables);

    reset();
    assert(ps4_l2cap_connect(target) == 0x40);
    ps4_l2cap_connect_cfm_cback(0x40, 0);
    configure(0x40, false);
    ps4_l2cap_connect_cfm_cback(0x41, 4);
    assert(!link_busy && disconnects == 1 && !enables);

    reset();
    assert(ps4_l2cap_connect(target) == 0x40);
    ps4_l2cap_connect_cfm_cback(0x40, 0);
    cfg.result = 0;
    cfg.flags = 1;  // A continued peer configuration is not complete yet.
    ps4_l2cap_config_ind_cback(0x40, &cfg);
    ps4_l2cap_config_cfm_cback(0x40, &cfg);
    assert(requests == 1 && !control_remote_configured);
    cfg.flags = 0;
    ps4_l2cap_config_ind_cback(0x40, &cfg);
    assert(requests == 2 && !enables);

    // Preserve the controller-initiated path without opening duplicate channels.
    reset();
    ps4_l2cap_connect_ind_cback(target, 0x50, BT_PSM_HID_CONTROL, 1);
    assert(last_response == L2CAP_CONN_OK && configs == 1);
    configure(0x50, true);
    assert(!requests && !enables);
    ps4_l2cap_connect_ind_cback(target, 0x51, BT_PSM_HID_INTERRUPT, 2);
    assert(configs == 2);
    configure(0x51, false);
    assert(is_connected && enables == 1 && !requests);
    ps4_l2cap_connect_ind_cback(target, 0x52, BT_PSM_HID_CONTROL, 3);
    assert(last_response == L2CAP_CONN_NO_RESOURCES && l2cap_control_channel == 0x50);
    ps4_l2cap_disconnect_ind_cback(0x50, false);
    assert(!link_busy && disconnects == 1);
    return 0;
}
