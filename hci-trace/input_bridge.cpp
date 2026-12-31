/* SPDX-License-Identifier: GPL-2.0-only */
#include "input_bridge.hpp"

namespace ams::mitm::uart {
    namespace {
        static_assert(sizeof(K380InputFrame) == 16);
        static_assert(sizeof(K380ScanDevice) == 72);
        constexpr size_t Capacity = 128;

        // Both producers and the reader run on the UART server's IPC thread.
        K380InputFrame g_pending[Capacity]{};
        size_t g_next = 0;
        size_t g_count = 0;
        u32 g_dropped = 0;
        u64 g_session = 0;
        u64 g_issued_sessions = 0;
        u32 g_version = 0;
        bool g_channel_open = false;
        bool g_scanning = false;
        K380ScanDevice g_scan_devices[K380_SCAN_CAPACITY]{};
        size_t g_scan_count = 0;

        void ClearQueue() {
            std::memset(g_pending, 0, sizeof(g_pending));
            g_next = g_count = 0;
        }

        void Enqueue(u8 kind, const u8 *report = nullptr, size_t size = 0) {
            if (g_session == 0) {
                return;
            }
            if (g_count == Capacity) {
                g_dropped += static_cast<u32>(g_count);
                ClearQueue();
            }
            auto &frame = g_pending[(g_next + g_count) % Capacity];
            frame.kind = kind;
            if (report != nullptr) {
                std::memcpy(frame.report, report, size);
                frame.report_size = static_cast<u8>(size);
            }
            ++g_count;
        }

        void PublishReport(const u8 *report, size_t size) {
            if (g_version >= K380_INPUT_EXTENDED_VERSION || report[0] == K380_KEYBOARD_REPORT_ID) {
                Enqueue(K380_INPUT_REPORT, report, size);
            }
        }

        void PublishUnknown(u8 id, size_t size) {
            const u8 info[]{id, static_cast<u8>(size), static_cast<u8>(size >> 8)};
            Enqueue(K380_INPUT_UNKNOWN_REPORT, info, sizeof(info));
        }

        void PublishScanDevice(const K380ScanDevice &candidate, bool target) {
            constexpr u8 empty_address[6]{};
            if (std::memcmp(candidate.address, empty_address, sizeof(empty_address)) == 0) return;
            for (size_t i = 0; i < g_scan_count; ++i) {
                auto &device = g_scan_devices[i];
                if (std::memcmp(device.address, candidate.address, sizeof(device.address)) == 0) {
                    if (candidate.complete_name || (candidate.name[0] && !device.name[0])) device = candidate;
                    return;
                }
            }
            if (g_scan_count < K380_SCAN_CAPACITY) g_scan_devices[g_scan_count++] = candidate;
            else if (target) g_scan_devices[K380_SCAN_CAPACITY - 1] = candidate;
        }
    }

    k380::HidCapture ActiveK380Capture() {
        if (g_session == 0) {
            return {};
        }
        return {g_session, PublishReport, g_version == K380_INPUT_DIAGNOSTIC_VERSION ? PublishUnknown : nullptr};
    }

    k380::ScanResult ActiveClassicScan() {
        return g_scanning ? PublishScanDevice : nullptr;
    }

    void SetK380InputChannel(bool open) {
        if (g_channel_open != open) {
            g_channel_open = open;
            Enqueue(K380_INPUT_RESET);
        }
    }

    void ResetK380InputChannel() {
        g_channel_open = false;
        g_dropped = 0;
        ClearQueue();
        Enqueue(K380_INPUT_RESET);
    }

    Result K380InputService::RefreshAddress(u64 expected, sf::Out<u64> address) {
        R_UNLESS(!expected || !InUseByAnotherClient(), svc::ResultOutOfSessions());
        address.SetValue(RefreshK380Address(expected));
        R_SUCCEED();
    }

    K380InputService::~K380InputService() {
        if (m_scan) {
            g_scanning = false;
            g_scan_count = 0;
            std::memset(g_scan_devices, 0, sizeof(g_scan_devices));
        }
        if (m_session != 0 && m_session == g_session) {
            g_session = 0;
            g_dropped = 0;
            ClearQueue();
        }
    }

    bool K380InputService::InUseByAnotherClient() const {
        return (g_session != 0 && g_session != m_session) || (g_scanning && !m_scan);
    }

    Result K380InputService::Begin(u32 version, sf::Out<u32> out) {
        R_UNLESS(!InUseByAnotherClient(), svc::ResultOutOfSessions());

        ++g_issued_sessions;
        if (g_issued_sessions == 0) {
            ++g_issued_sessions;
        }
        g_session = m_session = g_issued_sessions;
        g_version = version;
        g_dropped = 0;
        ClearQueue();
        out.SetValue(version);
        R_SUCCEED();
    }

    Result K380InputService::Start(sf::Out<u32> version) {
        R_RETURN(Begin(K380_INPUT_VERSION, version));
    }

    Result K380InputService::StartExtended(sf::Out<u32> version) {
        R_RETURN(Begin(K380_INPUT_EXTENDED_VERSION, version));
    }

    Result K380InputService::StartDiagnostic(sf::Out<u32> version) {
        R_RETURN(Begin(K380_INPUT_DIAGNOSTIC_VERSION, version));
    }

    Result K380InputService::Read(sf::Out<K380InputFrame> out) {
        K380InputFrame frame{};
        if (m_session != 0 && m_session == g_session) {
            if (g_count != 0) {
                frame = g_pending[g_next];
                g_pending[g_next] = {};
                g_next = (g_next + 1) % Capacity;
                --g_count;
            }
            frame.channel_open = g_channel_open;
            frame.dropped = g_dropped;
            g_dropped = 0;
        }
        out.SetValue(frame);
        R_SUCCEED();
    }

    Result K380InputService::BeginScan() {
        R_UNLESS(!InUseByAnotherClient(), svc::ResultOutOfSessions());
        g_scan_count = 0;
        g_scanning = m_scan = true;
        R_SUCCEED();
    }

    Result K380InputService::ReadScan(u32 index, sf::Out<K380ScanDevice> out) {
        out.SetValue(m_scan && index < g_scan_count ? g_scan_devices[index] : K380ScanDevice{});
        R_SUCCEED();
    }
}
