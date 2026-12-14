// link_server.cpp — WiFi softAP, WebSocket server and comms task. See link_server.h.

#include "link_server.h"

#include <SD.h>
#include <WiFi.h>
#include <lwip/sockets.h>
#include "esp_wifi.h"
#include "shared_state.h"
#include "src/protocol/fields.h"
#include "src/protocol/frame.h"
#include "watchdog.h"

using namespace arrow;
using namespace arrow::v3;

LinkServer g_link;
SemaphoreHandle_t g_sdMutex = nullptr;

static LinkServer* s_self = nullptr;

bool LinkServer::begin(const char* passphrase, QueueHandle_t inbox) {
    s_self = this;
    _inbox = inbox;
    for (auto& fd : _fds) fd.store(-1);
    for (auto& s : _stalledFd) s.store(-1);
    _txq = xQueueCreate(OUTBOX_DEPTH, sizeof(TxItem));
    _fileq = xQueueCreate(8, sizeof(FileReq));
    if (_txq == nullptr || _fileq == nullptr) return false;

    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
    if (!WiFi.softAP(AP_SSID, passphrase, AP_CHANNEL, 0, stand::MAX_CLIENTS)) return false;
    wifi_config_t conf = {};
    if (esp_wifi_get_config(WIFI_IF_AP, &conf) == ESP_OK && conf.ap.beacon_interval != AP_BEACON_INTERVAL_TU) {
        conf.ap.beacon_interval = AP_BEACON_INTERVAL_TU;
        esp_wifi_set_config(WIFI_IF_AP, &conf);
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = WS_PORT;
    cfg.core_id = WORKER_TASK_CORE;
    cfg.task_priority = HTTPD_TASK_PRIO;
    cfg.stack_size = 6144;
    cfg.max_open_sockets = stand::MAX_CLIENTS + 1;
    cfg.lru_purge_enable = true;
    cfg.send_wait_timeout = WS_SEND_TIMEOUT_S;          // see config.h: keeps comms inside its WDT
    cfg.close_fn = &LinkServer::_onClose;
    if (httpd_start(&_server, &cfg) != ESP_OK) return false;

    httpd_uri_t ws = {};
    ws.uri = "/ws";
    ws.method = HTTP_GET;
    ws.handler = &LinkServer::_wsHandler;
    ws.is_websocket = true;
    ws.handle_ws_control_frames = false;
    httpd_register_uri_handler(_server, &ws);
    httpd_uri_t root = {};
    root.uri = "/";
    root.method = HTTP_GET;
    root.handler = &LinkServer::_rootHandler;
    httpd_register_uri_handler(_server, &root);

    return xTaskCreatePinnedToCore(&LinkServer::_commsTask, "comms", COMMS_TASK_STACK, this,
                                   COMMS_TASK_PRIO, nullptr, WORKER_TASK_CORE) == pdPASS;
}

// -- httpd side (httpd task) ---------------------------------------------------------

void LinkServer::_post(uint8_t kind, uint8_t client, const uint8_t* data, size_t len) {
    InboxItem it = {};
    it.kind = kind;
    it.client = client;
    it.len = (uint8_t)(len > RX_FRAME_MAX ? 0 : len);
    if (data != nullptr && it.len) memcpy(it.data, data, it.len);
    if (xQueueSend(_inbox, &it, 0) != pdTRUE) _dropped.fetch_add(1, std::memory_order_relaxed);
}

esp_err_t LinkServer::_rootHandler(httpd_req_t* req) {
    static const char kPage[] = "ARROW test stand. Connect with the desktop app (ws://192.168.4.1/ws).\n";
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, kPage, HTTPD_RESP_USE_STRLEN);
}

esp_err_t LinkServer::_wsHandler(httpd_req_t* req) {
    LinkServer* self = s_self;
    const int fd = httpd_req_to_sockfd(req);
    if (req->method == HTTP_GET) {                     // the handshake just completed
        for (uint8_t id = 1; id <= stand::MAX_CLIENTS; id++) {
            int expected = -1;
            if (self->_fds[id].load() != -1) continue;
            // Reset the slot before the fd makes it visible to the comms task. Only this (httpd)
            // task writes _fds, here and in _onClose, so the slot cannot be taken in between.
            self->_seq[id] = 0;
            self->_stalledFd[id].store(-1);
            if (self->_fds[id].compare_exchange_strong(expected, fd)) {
                self->_post(InboxItem::CONNECT, id);
                return ESP_OK;
            }
        }
        return ESP_FAIL;                               // full: the server closes it
    }
    httpd_ws_frame_t pkt = {};
    pkt.type = HTTPD_WS_TYPE_BINARY;
    if (httpd_ws_recv_frame(req, &pkt, 0) != ESP_OK) return ESP_FAIL;
    uint8_t buf[RX_FRAME_MAX];
    uint8_t* dst = buf;
    uint8_t* big = nullptr;
    if (pkt.len > sizeof buf) {                        // too big for any command: read and drop
        big = (uint8_t*)malloc(pkt.len);
        if (big == nullptr) return ESP_FAIL;
        dst = big;
    }
    pkt.payload = dst;
    const esp_err_t err = pkt.len ? httpd_ws_recv_frame(req, &pkt, pkt.len) : ESP_OK;
    if (err == ESP_OK && big == nullptr && pkt.type == HTTPD_WS_TYPE_BINARY) {
        for (uint8_t id = 1; id <= stand::MAX_CLIENTS; id++) {
            if (self->_fds[id].load() == fd) {
                self->_post(InboxItem::FRAME, id, buf, pkt.len);
                break;
            }
        }
    }
    free(big);
    return err;
}

void LinkServer::_onClose(httpd_handle_t, int fd) {
    // With a close_fn set, closing the socket is ours to do (esp_http_server docs).
    LinkServer* self = s_self;
    for (uint8_t id = 1; id <= stand::MAX_CLIENTS; id++) {
        int expected = fd;
        if (self->_fds[id].compare_exchange_strong(expected, -1)) {
            self->_post(InboxItem::DISCONNECT, id);
            break;
        }
    }
    close(fd);
}

// -- Outbox (state task): copy and return, never block --------------------------------

void LinkServer::send(uint8_t client, uint8_t type, const uint8_t* payload, size_t len, bool force) {
    if (_txq == nullptr || len > MAX_PAYLOAD) return;      // not started yet: nobody to tell
    TxItem tx;
    tx.client = client;
    tx.type = type;
    tx.force = force ? 1 : 0;
    tx.len = (uint16_t)len;
    if (len) memcpy(tx.payload, payload, len);
    if (xQueueSend(_txq, &tx, 0) != pdTRUE) _dropped.fetch_add(1, std::memory_order_relaxed);
}

void LinkServer::fileList(uint8_t client) {
    if (_fileq == nullptr) return;
    FileReq r = {1, client, 0, 0, 0, 0, 0};
    if (xQueueSend(_fileq, &r, 0) != pdTRUE) _dropped.fetch_add(1, std::memory_order_relaxed);
}

void LinkServer::fileRead(uint8_t client, uint16_t seq, uint8_t kind, uint16_t number, uint32_t offset,
                          uint16_t len) {
    if (_fileq == nullptr) return;
    FileReq r = {0, client, seq, kind, number, offset, len};
    if (xQueueSend(_fileq, &r, 0) != pdTRUE) _dropped.fetch_add(1, std::memory_order_relaxed);
}

uint8_t LinkServer::rssiNeg() {
    wifi_sta_list_t list = {};
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK || list.num == 0) return 0;
    int best = -127;
    for (int i = 0; i < list.num; i++) best = list.sta[i].rssi > best ? list.sta[i].rssi : best;
    return (uint8_t)(best < 0 ? -best : 0);
}

// -- comms task ------------------------------------------------------------------------

void LinkServer::_sendFrame(uint8_t client, uint8_t type, const uint8_t* payload, size_t len) {
    static uint8_t buf[MAX_FRAME_LEN];
    for (uint8_t id = 1; id <= stand::MAX_CLIENTS; id++) {
        const int fd = _fds[id].load();
        if (fd < 0 || _stalledFd[id].load() == fd || (client != 0 && client != id)) continue;
        const size_t n = encodeFrame(type, _seq[id]++, payload, len, buf, sizeof buf);
        if (n == 0) continue;
        httpd_ws_frame_t f = {};
        f.final = true;
        f.type = HTTPD_WS_TYPE_BINARY;
        f.payload = buf;
        f.len = n;
        const esp_err_t err = httpd_ws_send_frame_async(_server, fd, &f);
        feedWatchdog();                                // each send can take WS_SEND_TIMEOUT_S
        if (err != ESP_OK) {
            // The client stopped reading (its window stayed full for WS_SEND_TIMEOUT_S) or its
            // socket failed. Drop it now: otherwise every later frame to it costs this task
            // another second and the other clients' STATUS falls behind (bench check B13).
            // The close reaches StandCore as an ordinary DISCONNECT, so the lease and abort
            // rules are unchanged, and the app reconnects. The error tells a slow reader
            // (timeout) from a stand short of RAM (no memory) on the serial log.
            Serial.printf("[LINK] send to client %u failed (%s), closing it, t=%lu ms\n", (unsigned)id,
                          esp_err_to_name(err), (unsigned long)millis());
            _stalledFd[id].store(fd);
            _stalledClosed.fetch_add(1, std::memory_order_relaxed);
            httpd_sess_trigger_close(_server, fd);
        }
    }
}

void LinkServer::_nak(uint8_t client, uint16_t seq, uint8_t type, uint8_t result) {
    AckMsg a = {seq, type, result, Reason::NONE};
    uint8_t p[5];
    _sendFrame(client, MsgType::ACK, p, encode(a, p, sizeof p));
}

static bool pathFor(uint8_t kind, uint16_t number, char* out, size_t cap) {
    if (cap < 2) return false;
    out[0] = '/';
    return fileName(kind, number, out + 1, cap - 1) != 0;
}

void LinkServer::_serveFile(const FileReq& r) {
    char path[24];
    if (!pathFor(r.kind, r.number, path, sizeof path)) { _nak(r.client, r.seq, MSG_FILE_READ, AckResult::REJECTED); return; }
    static FileChunkMsg chunk;
    bool ok = false, past = false;
    if (xSemaphoreTake(g_sdMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
        File f = SD.open(path, FILE_READ);
        if (f) {
            if (r.offset > f.size()) {
                past = true;
            } else if (f.seek(r.offset)) {
                const uint16_t want = r.len > FILE_CHUNK_MAX ? (uint16_t)FILE_CHUNK_MAX : r.len;
                const int got = f.read(chunk.data, want);
                if (got >= 0) {
                    chunk.kind = r.kind;
                    chunk.number = r.number;
                    chunk.offset = r.offset;
                    chunk.n = (uint16_t)got;
                    ok = true;
                }
            }
            f.close();
        }
        xSemaphoreGive(g_sdMutex);
    }
    if (!ok) { _nak(r.client, r.seq, MSG_FILE_READ, past ? AckResult::BAD_LENGTH : AckResult::REJECTED); return; }
    static uint8_t p[MAX_PAYLOAD];
    _sendFrame(r.client, MsgType::FILE_CHUNK, p, encode(chunk, p, sizeof p));
    g_transferUntilMs.store(millis() + 2000, std::memory_order_relaxed);
}

static uint32_t sidecarBinCrc(uint16_t number) {
    // The .bin's CRC-32, from its sidecar ("bin_crc32": n), so a listing can carry it.
    char path[24];
    if (!pathFor(FileKind::BURST_JSON, number, path, sizeof path)) return 0;
    File j = SD.open(path, FILE_READ);
    if (!j) return 0;
    char text[1024] = {};
    j.read((uint8_t*)text, sizeof text - 1);
    j.close();
    const char* at = strstr(text, "\"bin_crc32\":");
    return at ? (uint32_t)strtoul(at + 12, nullptr, 10) : 0;
}

void LinkServer::_serveList(const FileReq& r) {
    struct Entry { uint8_t kind; uint16_t number; uint32_t size; };
    static Entry entries[64];
    uint16_t n = 0;
    if (xSemaphoreTake(g_sdMutex, pdMS_TO_TICKS(1000)) != pdTRUE) return;
    File root = SD.open("/");
    for (File f = root ? root.openNextFile() : File(); f && n < 64; f = root.openNextFile()) {
        uint8_t kind = 0;
        uint16_t number = 0;
        const char* name = f.name();
        if (name[0] == '/') name++;
        if (parseFileName(name, kind, number)) entries[n++] = {kind, number, (uint32_t)f.size()};
        f.close();
        feedWatchdog();                                // a slow card and a full directory
    }
    if (root) root.close();
    uint32_t crcs[64] = {};
    for (uint16_t i = 0; i < n; i++) {
        if (entries[i].kind == FileKind::BURST_BIN) crcs[i] = sidecarBinCrc(entries[i].number);
        feedWatchdog();
    }
    xSemaphoreGive(g_sdMutex);
    uint8_t p[32];
    for (uint16_t i = 0; i < n; i++) {
        FileInfoMsg m = {entries[i].kind, entries[i].number, entries[i].size, crcs[i], FilePurpose::LISTING, i, n};
        _sendFrame(r.client, MsgType::FILE_INFO, p, encode(m, p, sizeof p));
    }
}

void LinkServer::_commsTask(void* arg) {
    LinkServer* self = static_cast<LinkServer*>(arg);
    static TxItem tx;
    FileReq fr;
    // Watched like the ADC and state tasks: a hung comms task leaves the app blind (no STATUS,
    // no ACKs) while the stand still obeys it, so a reset to the safe boot state is better.
    // Every wait below is bounded: the queue wait (10 ms), the SD mutex (500/1000 ms), each
    // WebSocket send (WS_SEND_TIMEOUT_S, fed after each), and SD reads (the driver's timeouts).
    watchdogAddCurrentTask();
    for (;;) {
        feedWatchdog();
        if (xQueueReceive(self->_txq, &tx, pdMS_TO_TICKS(10)) == pdTRUE) {
            // A frame queued just before the quiet window opened must not leak into it.
            if (!g_quiet.load(std::memory_order_acquire) || tx.force) {
                self->_sendFrame(tx.client, tx.type, tx.payload, tx.len);
            }
        }
        if (!g_quiet.load(std::memory_order_acquire) && xQueueReceive(self->_fileq, &fr, 0) == pdTRUE) {
            if (fr.list) self->_serveList(fr);
            else self->_serveFile(fr);
        }
    }
}
