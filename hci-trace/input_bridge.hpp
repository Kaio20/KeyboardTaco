/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once

#include <stratosphere.hpp>
#include "k380_trace.hpp"

#define AMS_K380_INPUT_INTERFACE_INFO(C, H) \
    AMS_SF_METHOD_INFO(C, H, K380_INPUT_START, Result, Start, (sf::Out<u32> version), (version)) \
    AMS_SF_METHOD_INFO(C, H, K380_INPUT_START_EXTENDED, Result, StartExtended, (sf::Out<u32> version), (version)) \
    AMS_SF_METHOD_INFO(C, H, K380_INPUT_START_DIAGNOSTIC, Result, StartDiagnostic, (sf::Out<u32> version), (version)) \
    AMS_SF_METHOD_INFO(C, H, K380_INPUT_READ, Result, Read, (sf::Out<K380InputFrame> frame), (frame)) \
    AMS_SF_METHOD_INFO(C, H, K380_INPUT_SCAN_BEGIN, Result, BeginScan, (), ()) \
    AMS_SF_METHOD_INFO(C, H, K380_INPUT_SCAN_READ, Result, ReadScan, (u32 index, sf::Out<K380ScanDevice> device), (index, device)) \
    AMS_SF_METHOD_INFO(C, H, K380_INPUT_REFRESH_ADDRESS, Result, RefreshAddress, (u64 expected, sf::Out<u64> address), (expected, address))

AMS_SF_DEFINE_INTERFACE(ams::mitm::uart, IK380InputService, AMS_K380_INPUT_INTERFACE_INFO, 0x9CCB4B38)

namespace ams::mitm::uart {

    k380::HidCapture ActiveK380Capture();
    k380::ScanResult ActiveClassicScan();
    void SetK380InputChannel(bool open);
    void ResetK380InputChannel();
    u64 RefreshK380Address(u64 expected);

    class K380InputService {
        private:
            u64 m_session = 0;
            bool m_scan = false;
            bool InUseByAnotherClient() const;
            Result Begin(u32 version, sf::Out<u32> out);
        public:
            ~K380InputService();
            Result Start(sf::Out<u32> version);
            Result StartExtended(sf::Out<u32> version);
            Result StartDiagnostic(sf::Out<u32> version);
            Result Read(sf::Out<K380InputFrame> frame);
            Result BeginScan();
            Result ReadScan(u32 index, sf::Out<K380ScanDevice> device);
            Result RefreshAddress(u64 expected, sf::Out<u64> address);
    };

    static_assert(IsIK380InputService<K380InputService>);

}
