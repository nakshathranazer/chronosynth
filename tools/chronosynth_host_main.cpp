// Task 46/47/50: host executable that links with a generated chronosynth
// program object and turns the emitted MMIO writes into Control IR packets
// sent over UART with ACK / retry / timeout.
#include "chronosynth/runtime/protocol.h"
#include "chronosynth/runtime/serial_port.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" int chronosynth_generated_entry(int argc, char** argv);

namespace {
using namespace chronosynth::runtime;

struct Config {
    std::string  device         = "/dev/ttyUSB1";
    unsigned int baud           = 115200;
    int          ack_timeout_ms = 200;
    int          max_retries    = 3;
};

Config cfg_from_env() {
    Config c;
    if (const char* v = std::getenv("CHRONO_DEVICE"))  c.device         = v;
    if (const char* v = std::getenv("CHRONO_BAUD"))    c.baud           = (unsigned)std::atoi(v);
    if (const char* v = std::getenv("CHRONO_ACK_MS"))  c.ack_timeout_ms = std::atoi(v);
    if (const char* v = std::getenv("CHRONO_RETRIES")) c.max_retries    = std::atoi(v);
    return c;
}

// readExact requires an exact size, so read the fixed 10-byte header first,
// then payload+CRC as a second exact read.
bool read_reply(SerialPort& port, int timeout_ms,
                Packet& out, std::string& err)
{
    uint8_t hdr[10];
    if (!port.readExact(hdr, sizeof(hdr), timeout_ms, &err)) return false;

    // header layout: C H ver type seq(4,BE) plen(2,BE)
    if (hdr[0] != 'C' || hdr[1] != 'H') { err = "bad magic"; return false; }
    uint16_t plen = (static_cast<uint16_t>(hdr[8]) << 8) | hdr[9];
    if (plen > kMaxPayloadSize) { err = "reply payload too large"; return false; }

    std::vector<uint8_t> full(10 + plen + 4);
    std::memcpy(full.data(), hdr, 10);
    if (!port.readExact(full.data() + 10, plen + 4, timeout_ms, &err))
        return false;

    auto dr = decodePacket(full);
    if (!dr.ok()) { err = "decode: " + dr.diagnostic; return false; }
    out = dr.packet;
    return true;
}

struct SendResult { bool ok=false; int attempts=0; uint32_t seq_id=0; std::string error; };

// Task 50: retry on write / read / NAK / ERROR, up to max_retries.
SendResult send_with_retry(SerialPort& port, uint32_t seq,
                           const std::vector<uint8_t>& payload,
                           int timeout_ms, int max_retries)
{
    SendResult r; r.seq_id = seq;

    Packet cmd; cmd.type = MessageType::COMMAND;
    cmd.sequence = seq; cmd.payload = payload;
    auto bytes = encodePacket(cmd);
    std::string err;

    for (int attempt = 0; attempt < max_retries; ++attempt) {
        ++r.attempts;
        port.flush_input();                             // drop stale bytes

        if (!port.writeAll(bytes.data(), bytes.size(), timeout_ms, &err)) {
            r.error = "write: " + err; continue;
        }
        Packet reply;
        if (!read_reply(port, timeout_ms, reply, err)) {
            r.error = "read: " + err; continue;
        }
        if (reply.type == MessageType::ACK && reply.sequence == seq) {
            r.ok = true; r.error.clear(); return r;
        }
        if (reply.type == MessageType::ERROR) {
            r.error = "device ERROR"; continue;
        }
        r.error = "unexpected reply type=" +
                  std::to_string((int)reply.type) +
                  " seq=" + std::to_string(reply.sequence);
    }
    if (r.error.empty()) r.error = "ack timeout";
    return r;
}

struct HostState {
    SerialPort  port;
    Config      cfg;
    uint32_t    opcode_reg = 0;
    uint32_t    seq        = 1;
    uint32_t    timestamp  = 0;
};
HostState g_host;
} // namespace

extern "C" void chronosynth_mmio_write32(uint64_t offset, uint32_t value) {
    switch (offset) {
        case 8:   // OPCODE: (idx<<8) | opcode
            g_host.opcode_reg = value;
            break;
        case 0:   // CTRL: bit 0 = start
            if (value & 1u) {
                std::vector<uint8_t> payload = {
                    (uint8_t)( g_host.opcode_reg        & 0xFF),
                    (uint8_t)((g_host.opcode_reg >>  8) & 0xFF),
                    (uint8_t)((g_host.opcode_reg >> 16) & 0xFF),
                    (uint8_t)((g_host.opcode_reg >> 24) & 0xFF)};
                auto r = send_with_retry(g_host.port, g_host.seq++, payload,
                                         g_host.cfg.ack_timeout_ms,
                                         g_host.cfg.max_retries);
                std::fprintf(stderr,
                    "chronosynth_host: cmd=0x%08x  %s  attempts=%d%s\n",
                    g_host.opcode_reg, r.ok ? "ACK" : "FAIL", r.attempts,
                    r.error.empty() ? "" : (std::string("  ") + r.error).c_str());
                if (!r.ok) std::exit(2);   // hard-fail
            }
            break;
        default: break;
    }
}

extern "C" uint32_t chronosynth_mmio_read32(uint64_t offset) {
    switch (offset) {
        case  4: return 2;                  // STATUS: DONE
        case 12: return 0;                  // SYNDROME
        case 16: return g_host.timestamp++; // TIMESTAMP
        default: return 0;
    }
}

extern "C" void chronosynth_delay_cycles(uint32_t) { /* no-op on host */ }

int main(int argc, char** argv) {
    g_host.cfg = cfg_from_env();
    std::string err;
    if (!g_host.port.open(g_host.cfg.device, g_host.cfg.baud, &err)) {
        std::fprintf(stderr,
            "chronosynth_host: cannot open %s @ %u: %s\n",
            g_host.cfg.device.c_str(), g_host.cfg.baud, err.c_str());
        return 1;
    }
    std::fprintf(stderr,
        "chronosynth_host: opened %s @ %u (retries=%d, ack=%dms)\n",
        g_host.cfg.device.c_str(), g_host.cfg.baud,
        g_host.cfg.max_retries, g_host.cfg.ack_timeout_ms);

    int rc = chronosynth_generated_entry(argc, argv);

    g_host.port.close();
    return rc;
}
