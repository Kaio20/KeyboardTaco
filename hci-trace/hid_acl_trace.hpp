/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "k380_input.h"

namespace k380 {

constexpr std::uint16_t ReadLe16(const std::uint8_t *bytes) {
    return bytes[0] | (bytes[1] << 8);
}

struct HidCounts {
    int handle = -1;
    std::uint16_t local_cid = 0;
    std::uint8_t mode = 0;
    std::uint64_t acl_pdus = 0;
    std::uint64_t interrupt_pdus = 0;
    std::uint64_t input_reports = 0;
};

enum class HidUpdate { LinkOpened, ChannelOpened, ChannelClosed, LinkClosed, Counters, Mode };
using HidLog = void (*)(HidUpdate, const HidCounts &);

struct HidCapture {
    std::uint64_t session = 0;
    void (*receive)(const std::uint8_t *report, std::size_t size) = nullptr;
    void (*unknown)(std::uint8_t id, std::size_t size) = nullptr;
};

class HidAclTrace {
public:
    void OpenLink(int handle, HidLog log) {
        Reset();
        counts.handle = handle;
        Publish(HidUpdate::LinkOpened, log);
    }

    void CloseLink(HidLog log) {
        Publish(HidUpdate::LinkClosed, log);
        Reset();
    }

    void BeginPacket(bool incoming, unsigned boundary) {
        auto &pdu = pdus[incoming];
        if (boundary != 1) {
            pdu = {};
            pdu.active = boundary == 0 || boundary == 2;
        }
    }

    void FeedPacket(bool incoming, const std::uint8_t *bytes, std::size_t size, HidCapture capture = {}) {
        auto &pdu = pdus[incoming];
        if (!pdu.active) {
            return;
        }
        const auto header_bytes = std::min(size, sizeof(pdu.header) - pdu.header_size);
        if (header_bytes != 0) {
            std::memcpy(pdu.header + pdu.header_size, bytes, header_bytes);
            pdu.header_size += header_bytes;
            bytes += header_bytes;
            size -= header_bytes;
            if (pdu.header_size < sizeof(pdu.header)) {
                return;
            }
        }

        const auto length = ReadLe16(pdu.header);
        const auto cid = ReadLe16(pdu.header + 2);
        if (size > length - pdu.received) {
            pdu = {};
            return;
        }
        if (size != 0 && pdu.received == 0 && incoming && counts.local_cid != 0 && cid == counts.local_cid) {
            pdu.hid_header = bytes[0];
            if (capture.receive != nullptr && counts.mode == 0 && pdu.hid_header == 0xa1 &&
                length > 1 && (length <= 1 + sizeof(pdu.report) || capture.unknown != nullptr)) {
                pdu.capture_session = capture.session;
            }
        }
        if (pdu.capture_session != 0) {
            if (capture.session != pdu.capture_session) {
                std::memset(pdu.report, 0, sizeof(pdu.report));
                pdu.capture_session = 0;
            } else if (size != 0) {
                const auto skip = pdu.received == 0 ? 1u : 0u;
                const auto offset = pdu.received + skip - 1;
                const auto keep = length <= 1 + sizeof(pdu.report) ? sizeof(pdu.report) : 1;
                if (offset < keep) std::memcpy(pdu.report + offset, bytes + skip, std::min(size - skip, keep - offset));
            }
        }
        if (cid == SignallingCid && pdu.received < sizeof(pdu.signalling)) {
            const auto captured = std::min(size, sizeof(pdu.signalling) - pdu.received);
            if (captured != 0) {
                std::memcpy(pdu.signalling + pdu.received, bytes, captured);
            }
        }
        pdu.received += size;
    }

    void EndPacket(bool incoming, HidLog log, HidCapture capture = {}) {
        auto &pdu = pdus[incoming];
        if (!pdu.active || pdu.header_size != sizeof(pdu.header) || pdu.received != ReadLe16(pdu.header)) {
            return;
        }
        pdu.active = false;
        const auto cid = ReadLe16(pdu.header + 2);
        if (incoming) {
            ++counts.acl_pdus;
            if (counts.local_cid != 0 && cid == counts.local_cid) {
                ++counts.interrupt_pdus;
                if (counts.mode == 0 && pdu.received > 1 && pdu.hid_header == 0xa1) {
                    ++counts.input_reports;
                    if (pdu.capture_session != 0 && pdu.capture_session == capture.session && capture.receive != nullptr) {
                        if (k380InputReportSize(pdu.report[0]) == pdu.received - 1) {
                            capture.receive(pdu.report, pdu.received - 1);
                        } else if (capture.unknown != nullptr) {
                            capture.unknown(pdu.report[0], pdu.received - 1);
                        }
                    }
                }
            }
        }
        std::memset(pdu.report, 0, sizeof(pdu.report));
        if (cid == SignallingCid) {
            ReadSignalling(incoming, pdu.signalling, std::min(pdu.received, sizeof(pdu.signalling)), log);
        }
        if (incoming) {
            Publish(HidUpdate::Counters, log);
        }
    }

private:
    static constexpr std::uint16_t SignallingCid = 0x0001;
    static constexpr std::uint16_t HidInterruptPsm = 0x0013;
    static constexpr std::uint16_t FirstDynamicCid = 0x0040;

    struct Pdu {
        std::uint8_t header[4]{};
        std::uint8_t signalling[128]{};
        std::uint8_t report[K380_KEYBOARD_REPORT_SIZE]{};
        std::size_t header_size = 0;
        std::size_t received = 0;
        std::uint64_t capture_session = 0;
        std::uint8_t hid_header = 0;
        bool active = false;
    };

    struct ChannelRequest {
        std::uint8_t identifier = 0;
        std::uint16_t source_cid = 0;
    };

    struct ConfigurationRequest {
        std::uint8_t identifier = 0;
        std::uint8_t mode = 0;
    };

    Pdu pdus[2]{};
    ChannelRequest opening[2]{};
    ConfigurationRequest configuring[2]{};
    HidCounts counts{};
    std::uint16_t remote_cid = 0;

    void Reset() {
        *this = {};
    }

    void Publish(HidUpdate update, HidLog log) const {
        if (log != nullptr) {
            log(update, counts);
        }
    }

    void ReadSignalling(bool incoming, const std::uint8_t *bytes, std::size_t size, HidLog log) {
        while (size >= 4) {
            const auto length = ReadLe16(bytes + 2);
            if (length > size - 4) {
                return;
            }
            ReadCommand(incoming, bytes[0], bytes[1], bytes + 4, length, log);
            size -= length + 4;
            bytes += length + 4;
        }
    }

    void ReadCommand(bool incoming, std::uint8_t command, std::uint8_t id,
                     const std::uint8_t *data, std::size_t size, HidLog log) {
        if (id == 0) {
            return;
        }
        switch (command) {
            case 0x02: // Connection Request: PSM, source CID.
                if (size == 4 && ReadLe16(data) == HidInterruptPsm && ReadLe16(data + 2) >= FirstDynamicCid) {
                    opening[incoming] = {id, ReadLe16(data + 2)};
                }
                break;
            case 0x03: // Connection Response: destination CID, source CID, result, status.
                if (size == 8) {
                    OpenChannel(incoming, id, data, log);
                }
                break;
            case 0x04: // Configuration Request: destination CID, flags, options.
                if (size >= 4 && counts.local_cid != 0 && ReadLe16(data) == (incoming ? counts.local_cid : remote_cid)) {
                    configuring[incoming] = {id, ConfigurationMode(data + 4, size - 4)};
                }
                break;
            case 0x05: // Configuration Response: source CID, flags, result, options.
                if (size >= 6 && counts.local_cid != 0 && configuring[!incoming].identifier == id &&
                    ReadLe16(data) == (incoming ? counts.local_cid : remote_cid) && ReadLe16(data + 2) == 0 &&
                    ReadLe16(data + 4) == 0) {
                    const auto proposed = configuring[!incoming].mode;
                    const auto accepted = ConfigurationMode(data + 6, size - 6);
                    const auto mode = accepted != 0 ? accepted : proposed;
                    configuring[!incoming] = {};
                    if (mode != 0 && mode != counts.mode) {
                        counts.mode = mode;
                        Publish(HidUpdate::Mode, log);
                    }
                }
                break;
            case 0x06: // Disconnection Request: destination CID, source CID.
                if (size == 4 && counts.local_cid != 0 && ReadLe16(data) == (incoming ? counts.local_cid : remote_cid) &&
                    ReadLe16(data + 2) == (incoming ? remote_cid : counts.local_cid)) {
                    Publish(HidUpdate::ChannelClosed, log);
                    counts.local_cid = remote_cid = 0;
                    configuring[0] = configuring[1] = {};
                }
                break;
            default:
                break;
        }
    }

    void OpenChannel(bool incoming, std::uint8_t id, const std::uint8_t *data, HidLog log) {
        auto &request = opening[!incoming];
        const auto dcid = ReadLe16(data);
        const auto scid = ReadLe16(data + 2);
        const auto result = ReadLe16(data + 4);
        if (request.identifier != id || request.source_cid != scid || result == 1) {
            return;
        }
        request = {};
        if (result != 0 || dcid < FirstDynamicCid) {
            return;
        }
        counts.local_cid = incoming ? scid : dcid;
        remote_cid = incoming ? dcid : scid;
        counts.mode = 0;
        configuring[0] = configuring[1] = {};
        Publish(HidUpdate::ChannelOpened, log);
    }

    static std::uint8_t ConfigurationMode(const std::uint8_t *options, std::size_t size) {
        while (size >= 2 && options[1] <= size - 2) {
            if ((options[0] & 0x7f) == 4 && options[1] == 9) {
                return options[2];
            }
            const auto length = options[1] + 2;
            size -= length;
            options += length;
        }
        return 0;
    }
};

} // namespace k380
