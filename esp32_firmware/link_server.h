#pragma once
// link_server.h — the stand's WiFi access point and WebSocket server, and the queues that
// connect them to the state task (wireless spec sections 8, 10, 12).
//
//   httpd task (prio 6)  --- InboxItem (CONNECT / DISCONNECT / FRAME) --->  state task
//   state task (StandCore) --- Outbox::send() copies a TxItem ------------>  comms task
//   comms task (prio 8): frames each TxItem per client (its own seq), sends it, and
//   serves FILE_LIST / FILE_READ from the SD card under g_sdMutex.
//
// Nothing here ever blocks the state task: Outbox calls only copy into a queue with a
// zero timeout (a full queue drops the message and counts it).

#include <Arduino.h>
#include <atomic>
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "config.h"
#include "src/stand/stand_core.h"

// Everything the state task is told, from the network, the init task and the SD task.
struct InboxItem {
    enum Kind : uint8_t { CONNECT, DISCONNECT, FRAME, INIT_STEP, BURST_READY };
    uint8_t kind;
    uint8_t client;
    uint8_t len;
    uint8_t data[RX_FRAME_MAX];
    // INIT_STEP: step, result; BURST_READY: number. Values packed below.
    int32_t a, b, c, d, e;
};

extern SemaphoreHandle_t g_sdMutex;     // the SD card: SD task writes, comms task reads

class LinkServer : public arrow::stand::Outbox {
public:
    // Starts the softAP, the HTTP/WebSocket server and the comms task.
    bool begin(const char* passphrase, QueueHandle_t inbox);

    // Outbox (called from the state task only).
    void send(uint8_t client, uint8_t type, const uint8_t* payload, size_t len, bool force) override;
    void fileList(uint8_t client) override;
    void fileRead(uint8_t client, uint16_t seq, uint8_t kind, uint16_t number, uint32_t offset,
                  uint16_t len) override;

    // RSSI of the strongest connected station, as a positive number (62 = -62 dBm), 0 if none.
    uint8_t rssiNeg();
    uint32_t droppedTx() const { return _dropped.load(std::memory_order_relaxed); }
    // Clients disconnected because a send to them failed or timed out (they stopped reading).
    uint32_t stalledClosed() const { return _stalledClosed.load(std::memory_order_relaxed); }

private:
    struct TxItem {
        uint8_t client;       // 0 = everyone
        uint8_t type;
        uint8_t force;
        uint16_t len;
        uint8_t payload[arrow::v3::MAX_PAYLOAD];
    };
    struct FileReq {
        uint8_t list;         // 1 = FILE_LIST, 0 = FILE_READ
        uint8_t client;
        uint16_t seq;
        uint8_t kind;
        uint16_t number;
        uint32_t offset;
        uint16_t len;
    };

    httpd_handle_t _server = nullptr;
    QueueHandle_t _inbox = nullptr;
    QueueHandle_t _txq = nullptr;
    QueueHandle_t _fileq = nullptr;
    std::atomic<int> _fds[arrow::stand::MAX_CLIENTS + 1];
    uint16_t _seq[arrow::stand::MAX_CLIENTS + 1] = {};
    // The socket whose send failed, per slot (-1 = none): skipped until it is closed. Keyed on
    // the fd, not the slot, so a new client that reuses the slot is never muted by mistake.
    std::atomic<int> _stalledFd[arrow::stand::MAX_CLIENTS + 1];
    std::atomic<uint32_t> _dropped{0};
    std::atomic<uint32_t> _stalledClosed{0};

    static esp_err_t _wsHandler(httpd_req_t* req);
    static esp_err_t _rootHandler(httpd_req_t* req);
    static void _onClose(httpd_handle_t hd, int fd);
    static void _commsTask(void* arg);
    void _post(uint8_t kind, uint8_t client, const uint8_t* data = nullptr, size_t len = 0);
    void _sendFrame(uint8_t client, uint8_t type, const uint8_t* payload, size_t len);
    void _serveFile(const FileReq& r);
    void _serveList(const FileReq& r);
    void _nak(uint8_t client, uint16_t seq, uint8_t type, uint8_t result);
};

extern LinkServer g_link;
