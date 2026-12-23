// dos-mister: NitroSDK-PC's network service left out of the MiSTer build (no OpenSSL/QUIC for armhf there, and no
// online play to reach). Every call answers as the host does with no service configured: offline.
#include "net.h"

void pc_net_set_enabled(bool enabled) {
    (void)enabled;
}

bool pc_net_open(const char gameCode[4]) {
    (void)gameCode;
    return false;
}

int pc_net_state(void) {
    return 0;
}

uint32_t pc_net_resolve(const char *name) {
    (void)name;
    return 0;
}

int pc_net_socket(int type) {
    (void)type;
    return -1;
}

int pc_net_bind(int sock, uint16_t port) {
    (void)sock;
    (void)port;
    return -1;
}

int pc_net_connect(int sock, uint32_t addr, uint16_t port, bool secure) {
    (void)sock;
    (void)addr;
    (void)port;
    (void)secure;
    return -1;
}

int pc_net_status(int sock) {
    (void)sock;
    return -1;
}

int pc_net_send(int sock, const void *data, uint32_t size, uint32_t addr, uint16_t port) {
    (void)sock;
    (void)data;
    (void)size;
    (void)addr;
    (void)port;
    return -1;
}

int pc_net_receive(int sock, void *buffer, uint32_t size, uint32_t *addr, uint16_t *port, bool peek) {
    (void)sock;
    (void)buffer;
    (void)size;
    (void)addr;
    (void)port;
    (void)peek;
    return -1;
}

int pc_net_shutdown(int sock) {
    (void)sock;
    return -1;
}

void pc_net_close(int sock) {
    (void)sock;
}

void pc_net_close_all(void) {
}

void pc_net_stop(void) {
}
