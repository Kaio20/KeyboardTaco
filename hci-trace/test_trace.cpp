/* SPDX-License-Identifier: GPL-2.0-only */
#include "k380_trace.hpp"
#include "k380_address.h"

#include <array>
#include <cassert>
#include <span>
#include <string>
#include <vector>

namespace {
    struct Entry {
        std::string name;
        int status;
        int io;
        int oob;
        int auth;
    };

    std::vector<Entry> events;

    void Record(const char *event, int status, int io, int oob, int auth) {
        events.push_back({event, status, io, oob, auth});
    }

    std::vector<std::pair<k380::HidUpdate, k380::HidCounts>> hid_updates;

    void RecordHid(k380::HidUpdate update, const k380::HidCounts &counts) {
        hid_updates.emplace_back(update, counts);
    }

    using Bytes = std::vector<std::uint8_t>;

    void Append16(Bytes &bytes, unsigned value) {
        bytes.push_back(static_cast<std::uint8_t>(value));
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    }

    Bytes L2cap(unsigned cid, std::initializer_list<std::uint8_t> payload) {
        Bytes frame;
        Append16(frame, payload.size());
        Append16(frame, cid);
        frame.insert(frame.end(), payload);
        return frame;
    }

    void Acl(k380::PairingTrace &trace, bool incoming, std::span<const std::uint8_t> pdu,
             unsigned handle = 0x12, unsigned boundary = 2, k380::HidCapture capture = {}) {
        Bytes frame{0x02};
        Append16(frame, handle | (boundary << 12));
        Append16(frame, pdu.size());
        frame.insert(frame.end(), pdu.begin(), pdu.end());
        for (const auto byte : frame) {
            trace.Feed(incoming, &byte, 1, Record, RecordHid, capture);
        }
    }

    void TestHidTrace() {
        k380::PairingTrace trace;
        trace.SetTargetAddress(UINT64_C(0x021122334455));
        const std::uint8_t link[]{0x04, 0x03, 0x0b, 0, 0x12, 0, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 1, 0};
        trace.Feed(true, link, sizeof(link), Record, RecordHid);
        assert(hid_updates.back().first == k380::HidUpdate::LinkOpened);

        const auto report = L2cap(0x0040, {0xa1, 1, 2, 3});
        Acl(trace, true, report);
        assert(hid_updates.back().second.input_reports == 0);

        const auto request = L2cap(1, {0x02, 0x05, 0x04, 0, 0x13, 0, 0x40, 0});
        Acl(trace, false, std::span(request).first(7), 0x12, 0);
        Acl(trace, false, std::span(request).subspan(7), 0x12, 1);
        Acl(trace, true, L2cap(1, {0x03, 0x05, 0x08, 0, 0x41, 0, 0x40, 0, 1, 0, 0, 0}));
        assert(hid_updates.back().second.local_cid == 0);
        Acl(trace, true, L2cap(1, {0x03, 0x05, 0x08, 0, 0x41, 0, 0x40, 0, 0, 0, 0, 0}));
        assert(hid_updates.back().second.local_cid == 0x0040);

        Acl(trace, true, std::span(report).first(5));
        assert(hid_updates.back().second.input_reports == 0);
        Acl(trace, true, report, 0x33);
        Acl(trace, true, std::span(report).subspan(5), 0x12, 1);
        assert(hid_updates.back().second.input_reports == 1);
        Acl(trace, true, L2cap(0x0041, {0xa1, 1}));
        Acl(trace, false, L2cap(0x0041, {0xa1, 1}));
        Acl(trace, true, L2cap(0x0040, {0xa2, 1}));
        Acl(trace, true, L2cap(0x0040, {0xa1}));
        assert(hid_updates.back().second.input_reports == 1);
        assert(hid_updates.back().second.interrupt_pdus == 3);

        Acl(trace, false, L2cap(1, {0x04, 0x06, 0x0f, 0, 0x41, 0, 0, 0,
                                    4, 9, 3, 10, 0, 0, 0, 0, 0, 60, 0}));
        Acl(trace, true, L2cap(1, {0x05, 0x06, 0x06, 0, 0x40, 0, 0, 0, 0, 0}));
        Acl(trace, true, report);
        assert(hid_updates.back().second.mode == 3 && hid_updates.back().second.input_reports == 1);

        Acl(trace, false, L2cap(1, {0x06, 0x07, 0x04, 0, 0x41, 0, 0x40, 0}));
        assert(hid_updates.back().first == k380::HidUpdate::ChannelClosed);
        Acl(trace, true, report);
        assert(hid_updates.back().second.local_cid == 0 && hid_updates.back().second.input_reports == 1);

        Acl(trace, true, L2cap(1, {0x02, 0x08, 0x04, 0, 0x13, 0, 0x46, 0}));
        Acl(trace, false, L2cap(1, {0x03, 0x08, 0x08, 0, 0x44, 0, 0x46, 0, 0, 0, 0, 0}));
        Acl(trace, true, L2cap(0x0044, {0xa1, 1, 2}));
        assert(hid_updates.back().second.input_reports == 2);

        const std::uint8_t disconnect[]{0x04, 0x05, 0x04, 0, 0x12, 0, 0x13};
        trace.Feed(true, disconnect, sizeof(disconnect), Record, RecordHid);
        assert(hid_updates.back().first == k380::HidUpdate::LinkClosed);
        const auto before = hid_updates.size();
        Acl(trace, true, L2cap(0x0044, {0xa1, 1, 2}));
        assert(hid_updates.size() == before);
    }

    std::vector<Bytes> captured;
    std::vector<std::pair<std::uint8_t, std::size_t>> unknown;

    void ReceiveKeyboardReport(const std::uint8_t *report, std::size_t size) {
        captured.emplace_back(report, report + size);
    }

    void ReceiveUnknownReport(std::uint8_t id, std::size_t size) {
        unknown.emplace_back(id, size);
    }

    void TestTargetChange() {
        k380::PairingTrace trace;
        const k380::HidCapture capture{1, ReceiveKeyboardReport};
        const auto request = L2cap(1, {0x02, 0x08, 0x04, 0, 0x13, 0, 0x40, 0});
        const auto response = L2cap(1, {0x03, 0x08, 0x08, 0, 0x41, 0, 0x40, 0, 0, 0, 0, 0});
        const auto report = L2cap(0x0040, {0xa1, 1, 0, 0, 0x04, 0, 0, 0, 0, 0});
        const std::uint8_t first_link[]{0x04, 0x03, 0x0b, 0, 0x12, 0, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 1, 0};
        const std::uint8_t next_link[]{0x04, 0x03, 0x0b, 0, 0x34, 0, 0x56, 0x44, 0x33, 0x22, 0x11, 0x02, 1, 0};

        captured.clear();
        trace.SetTargetAddress(UINT64_C(0x021122334455));
        trace.Feed(true, first_link, sizeof first_link, Record, RecordHid);
        Acl(trace, false, request);
        Acl(trace, true, response);
        Acl(trace, true, report, 0x12, 2, capture);
        assert(captured.size() == 1);

        trace.SetTargetAddress(UINT64_C(0x021122334456));
        Acl(trace, true, report, 0x12, 2, capture);
        trace.Feed(true, first_link, sizeof first_link, Record, RecordHid);
        Acl(trace, true, report, 0x12, 2, capture);
        assert(captured.size() == 1);

        trace.Feed(true, next_link, sizeof next_link, Record, RecordHid);
        Acl(trace, false, request, 0x34);
        Acl(trace, true, response, 0x34);
        Acl(trace, true, report, 0x34, 2, capture);
        assert(captured.size() == 2);
        captured.clear();
    }

    void TestKeyboardCapture() {
        k380::PairingTrace trace;
        trace.SetTargetAddress(UINT64_C(0x021122334455));
        const std::uint8_t link[]{0x04, 0x03, 0x0b, 0, 0x12, 0, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 1, 0};
        trace.Feed(true, link, sizeof(link), Record, RecordHid);
        Acl(trace, false, L2cap(1, {0x02, 0x08, 0x04, 0, 0x13, 0, 0x40, 0}));
        Acl(trace, true, L2cap(1, {0x03, 0x08, 0x08, 0, 0x41, 0, 0x40, 0, 0, 0, 0, 0}));

        const k380::HidCapture capture{1, ReceiveKeyboardReport};
        const k380::HidCapture restarted{2, ReceiveKeyboardReport};
        const auto report = L2cap(0x0040, {0xa1, 1, 0x02, 0, 0x04, 0, 0, 0, 0, 0});
        Acl(trace, true, report);
        Acl(trace, true, report, 0x33, 2, capture);
        Acl(trace, true, L2cap(0x0040, {0xa1, 2, 0, 0, 0, 0, 0, 0, 0, 0}), 0x12, 2, capture);
        Acl(trace, true, std::span(report).first(7), 0x12, 2, capture);
        Acl(trace, true, std::span(report).subspan(7), 0x12, 1, restarted);
        assert(captured.empty());
        assert(hid_updates.back().second.input_reports == 3);

        Acl(trace, true, std::span(report).first(7), 0x12, 2, restarted);
        Acl(trace, true, std::span(report).subspan(7), 0x12, 1, restarted);
        const Bytes expected{1, 0x02, 0, 0x04, 0, 0, 0, 0, 0};
        assert(captured.size() == 1 && captured.front() == expected);

        Acl(trace, true, L2cap(0x0040, {0xa1, 2, 0x40, 0}), 0x12, 2, restarted);
        Acl(trace, true, L2cap(0x0040, {0xa1, 4, 1}), 0x12, 2, restarted);
        assert(captured.size() == 3 && captured[1] == (Bytes{2, 0x40, 0}) && captured[2] == (Bytes{4, 1}));

        const k380::HidCapture diagnostic{3, ReceiveKeyboardReport, ReceiveUnknownReport};
        Acl(trace, true, L2cap(0x0040, {0xa1, 0xff, 0x12}), 0x12, 2, diagnostic);
        const auto long_report=L2cap(0x0040, {0xa1, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
        Acl(trace, true, std::span(long_report).first(6), 0x12, 2, diagnostic);
        Acl(trace, true, std::span(long_report).subspan(6), 0x12, 1, diagnostic);
        assert(captured.size() == 3 && unknown.size() == 2);
        assert(unknown[0].first == 0xff && unknown[0].second == 2);
        assert(unknown[1].first == 0x11 && unknown[1].second == 15);
    }

    std::vector<std::pair<K380ScanDevice, bool>> scan_hits;

    void ReceiveScan(const K380ScanDevice &device, bool target) {
        scan_hits.emplace_back(device, target);
    }

    void TestInquiryTrace() {
        k380::PairingTrace trace;
        trace.SetTargetAddress(UINT64_C(0x021122334455));
        events.clear();
        const std::uint8_t inquiry[]{1, 1, 4, 5, 0x33, 0x8b, 0x9e, 8, 0};
        trace.Feed(false, inquiry, sizeof(inquiry), Record);
        const std::uint8_t result[]{4, 0x22, 29, 2, 1, 2, 3, 4, 5, 6, 0, 0, 0, 0, 0, 0, 0, 0,
                                    0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 0, 0, 0, 0, 0, 0, 0, 0};
        trace.Feed(true, result, sizeof(result), Record, nullptr, {}, ReceiveScan);
        assert(scan_hits.size() == 2);
        assert(scan_hits[0].first.address[0] == 6 && !scan_hits[0].second);
        assert(scan_hits[1].first.address[0] == 0x02 && scan_hits[1].first.address[5] == 0x55 && scan_hits[1].second);

        std::array<std::uint8_t, 258> extended{4, 0x2f, 255, 1, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02};
        const std::uint8_t names[]{4, 0x08, 'K', '3', '8', 5, 0x09, 'K', '3', '8', '0'};
        std::copy(std::begin(names), std::end(names), extended.begin() + 18);
        trace.Feed(true, extended.data(), extended.size(), Record, nullptr, {}, ReceiveScan);
        assert(scan_hits.size() == 3 && scan_hits[2].first.complete_name && scan_hits[2].second);
        assert(std::string(scan_hits[2].first.name) == "K380");

        const std::uint8_t complete[]{4, 1, 1, 0};
        trace.Feed(true, complete, sizeof(complete), Record);
        trace.Feed(true, result, sizeof(result), Record, nullptr, {}, ReceiveScan);
        assert(scan_hits.size() == 3);
        assert(events.size() == 3);
        assert(events[0].name == "HCI Inquiry command");
        assert(events[1].name == "K380 responded to HCI Inquiry");
        assert(events[2].name == "HCI Inquiry complete" && events[2].status == 0);
    }
}

int main() {
    const auto parse = [](const std::string &text) { return k380_parse_address(text.data(), text.size()); };
    assert(parse("02:11:22:33:44:55\r\n") == UINT64_C(0x021122334455));
    assert(parse(" 02-11-22-33-44-aa ") == UINT64_C(0x0211223344aa));
    assert(parse("\xef\xbb\xbf" "021122334455") == UINT64_C(0x021122334455));
    assert(parse("02-11:22:33:44:55") == 0);
    assert(parse("02112233445") == 0);
    assert(parse("02112233445g") == 0);
    assert(parse("000000000000") == 0);
    assert(parse("FF:FF:FF:FF:FF:FF") == 0);
    k380::PairingTrace trace;
    trace.SetTargetAddress(UINT64_C(0x021122334455));
    const uint8_t ignored[]{
        0x02, 0x01, 0x00, 0x09, 0x00, 0x04, 0x31, 0x06, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02,
        0x04, 0x31, 0x06, 0x00, 0x44, 0x33, 0x22, 0x11, 0x02,
        0x04, 0x18, 0x17, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02,
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 5,
    };
    trace.Feed(true, ignored, sizeof(ignored), Record);
    assert(events.empty());

    const uint8_t controller[]{
        0x04, 0x0e, 0x04, 1, 0x03, 0x0c, 0,
        0x04, 0x03, 0x0b, 0, 0x12, 0x00, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 1, 0,
        0x04, 0x31, 0x06, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02,
        0x04, 0x32, 0x09, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 2, 0, 3,
    };
    for (const auto byte : controller) {
        trace.Feed(true, &byte, 1, Record);
    }
    assert(events.size() == 4);
    assert(events[1].name == "ACL Connection Complete" && events[1].status == 0);
    assert(events[2].name == "IO Capability Request");
    assert(events[3].name == "K380 IO Capability Response" && events[3].io == 2 && events[3].auth == 3);

    const uint8_t host[]{0x01, 0x2b, 0x04, 0x09, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 1, 0, 3};
    const uint8_t completion[]{
        0x04, 0x3b, 0x0a, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02, 0x40, 0xe2, 0x01, 0x00,
        0x04, 0x36, 0x07, 0x05, 0x55, 0x44, 0x33, 0x22, 0x11, 0x02,
        0x04, 0x06, 0x03, 0x05, 0x12, 0x00,
        0x04, 0x05, 0x04, 0, 0x12, 0x00, 0x13,
        0x04, 0x06, 0x03, 0, 0x12, 0x00,
    };
    trace.Feed(false, host, 4, Record);
    trace.Feed(true, completion, sizeof(completion), Record);
    trace.Feed(false, host + 4, sizeof(host) - 4, Record);
    assert(events.size() == 9);
    assert(events[4].name == "User Passkey Notification" && events[4].status == -1 && events[4].auth == -1);
    assert(events[5].name == "Simple Pairing Complete" && events[5].status == 5);
    assert(events[6].name == "Authentication Complete" && events[6].status == 5);
    assert(events[7].name == "Disconnection Complete reason" && events[7].status == 0x13);
    assert(events[8].name == "Switch IO Capability Reply" && events[8].io == 1 && events[8].auth == 3);
    TestHidTrace();
    TestKeyboardCapture();
    TestInquiryTrace();
    TestTargetChange();
}
