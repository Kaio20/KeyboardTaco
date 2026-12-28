/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "hid_acl_trace.hpp"

namespace k380 {

class PairingTrace {
public:
    using Log = void (*)(const char *event, int status, int io, int oob, int auth);

    void Feed(bool from_controller, const void *input, std::size_t size, Log log, HidLog hid_log = nullptr) {
        auto &frame = from_controller ? incoming : outgoing;
        auto *bytes = static_cast<const std::uint8_t *>(input);
        while (size != 0) {
            if (frame.remaining != 0) {
                const auto count = std::min(size, frame.remaining);
                if (frame.command_or_event) {
                    std::memcpy(frame.payload + frame.payload_size, bytes, count);
                    frame.payload_size += count;
                } else if (frame.target_acl) {
                    hid.FeedPacket(from_controller, bytes, count);
                }
                bytes += count;
                size -= count;
                frame.remaining -= count;
                if (frame.remaining != 0) {
                    continue;
                }
                Complete(frame, from_controller, log, hid_log);
                frame.header_size = 0;
                continue;
            }

            frame.header[frame.header_size++] = *bytes++;
            --size;
            const auto type = frame.header[0];
            constexpr std::size_t header_lengths[]{0, 4, 5, 4, 3, 5};
            if (type == 0 || type >= sizeof(header_lengths) / sizeof(*header_lengths)) {
                frame.header_size = 0;
                continue;
            }
            if (frame.header_size != header_lengths[type]) {
                continue;
            }

            frame.payload_size = 0;
            frame.command_or_event = type == (from_controller ? 4 : 1);
            frame.target_acl = false;
            if (type == 2 || type == 5) {
                frame.remaining = ReadLe16(frame.header + 3);
                if (type == 5) {
                    frame.remaining &= 0x3fff;
                } else {
                    const auto flags = ReadLe16(frame.header + 1);
                    frame.target_acl = (flags & 0x0fff) == connection_handle && (flags & 0xc000) == 0;
                    if (frame.target_acl && frame.remaining != 0) {
                        hid.BeginPacket(from_controller, (flags >> 12) & 3);
                    }
                }
            } else {
                frame.remaining = frame.header[frame.header_size - 1];
            }
            if (frame.remaining == 0) {
                frame.header_size = 0;
            }
        }
    }

private:
    struct Frame {
        std::uint8_t header[5]{};
        std::uint8_t payload[255]{};
        std::size_t header_size = 0;
        std::size_t payload_size = 0;
        std::size_t remaining = 0;
        bool command_or_event = false;
        bool target_acl = false;
    };

    // Bluetooth device addresses in HCI packets are least-significant octet first.
    static constexpr std::uint8_t address[]{0xc2, 0xa9, 0x65, 0x35, 0x73, 0xf4};
    Frame incoming;
    Frame outgoing;
    HidAclTrace hid;
    int connection_handle = -1;
    bool saw_controller_event = false;

    static bool IsTarget(const Frame &frame, std::size_t offset) {
        return frame.payload_size >= offset + sizeof(address) &&
               std::memcmp(frame.payload + offset, address, sizeof(address)) == 0;
    }

    void Complete(Frame &frame, bool from_controller, Log log, HidLog hid_log) {
        if (frame.target_acl) {
            hid.EndPacket(from_controller, hid_log);
        }
        if (!frame.command_or_event) {
            return;
        }
        if (from_controller) {
            ControllerEvent(frame, log, hid_log);
        } else {
            HostCommand(frame, log);
        }
        std::memset(frame.payload, 0, frame.payload_size);
    }

    void HostCommand(const Frame &frame, Log log) {
        const auto opcode = ReadLe16(frame.header + 1);
        const auto *p = frame.payload;
        const auto n = frame.payload_size;
        if (opcode == 0x0411 && n == 2 && ReadLe16(p) == connection_handle) {
            log("Authentication Requested", -1, -1, -1, -1);
        }
        if (!IsTarget(frame, 0)) {
            return;
        }
        switch (opcode) {
            case 0x0405: log("Create Connection", -1, -1, -1, -1); break;
            case 0x042b:
                if (n == 9) log("Switch IO Capability Reply", -1, p[6], p[7], p[8]);
                break;
            case 0x0434:
                if (n == 7) log("Switch IO Capability Negative Reply", p[6], -1, -1, -1);
                break;
            case 0x042c: log("Switch User Confirmation Reply", -1, -1, -1, -1); break;
            case 0x042d: log("Switch User Confirmation Negative Reply", -1, -1, -1, -1); break;
            default: break;
        }
    }

    void ControllerEvent(const Frame &frame, Log log, HidLog hid_log) {
        const auto event = frame.header[1];
        const auto *p = frame.payload;
        const auto n = frame.payload_size;
        switch (event) {
            case 0x0e:
                if (!saw_controller_event && n >= 3) {
                    saw_controller_event = true;
                    log("HCI Command Complete observed on UART", -1, -1, -1, -1);
                }
                break;
            case 0x03:
                if (n == 11 && IsTarget(frame, 3) && p[9] == 1) {
                    log("ACL Connection Complete", p[0], -1, -1, -1);
                    if (p[0] == 0) {
                        connection_handle = ReadLe16(p + 1);
                        hid.OpenLink(connection_handle, hid_log);
                    }
                }
                break;
            case 0x05:
                if (n == 4 && ReadLe16(p + 1) == connection_handle) {
                    log("Disconnection Complete reason", p[3], -1, -1, -1);
                    if (p[0] == 0) {
                        hid.CloseLink(hid_log);
                        connection_handle = -1;
                    }
                }
                break;
            case 0x06:
                if (n == 3 && ReadLe16(p + 1) == connection_handle) {
                    log("Authentication Complete", p[0], -1, -1, -1);
                }
                break;
            case 0x16:
                if (IsTarget(frame, 0)) log("PIN Code Request", -1, -1, -1, -1);
                break;
            case 0x31:
                if (IsTarget(frame, 0)) log("IO Capability Request", -1, -1, -1, -1);
                break;
            case 0x32:
                if (n == 9 && IsTarget(frame, 0)) log("K380 IO Capability Response", -1, p[6], p[7], p[8]);
                break;
            case 0x33:
                if (IsTarget(frame, 0)) log("User Confirmation Request", -1, -1, -1, -1);
                break;
            case 0x34:
                if (IsTarget(frame, 0)) log("User Passkey Request", -1, -1, -1, -1);
                break;
            case 0x36:
                if (n == 7 && IsTarget(frame, 1)) log("Simple Pairing Complete", p[0], -1, -1, -1);
                break;
            case 0x3b:
                if (IsTarget(frame, 0)) log("User Passkey Notification", -1, -1, -1, -1);
                break;
            default: break;
        }
    }
};

} // namespace k380
