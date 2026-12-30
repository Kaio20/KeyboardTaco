/* SPDX-License-Identifier: GPL-2.0-only */
/* UART forwarding adapted from the Atmosphère uart_mitm branch. */
#include <stratosphere.hpp>
#include "../amsmitm_fs_utils.hpp"
#include "../amsmitm_initialization.hpp"
#include "input_bridge.hpp"
#include "k380_address.h"
#include "uart_mitm_service.hpp"

namespace ams::mitm::uart {
    namespace {
        constexpr char LogPath[] = "k380-pairing.log";
        constexpr s64 LogSizeLimit = 256 * 1024;
        constexpr size_t LogQueueCapacity = 32;

        struct LogLine {
            char text[224];
            size_t size;
            int snapshot_handle = -1;
        };

        os::Mutex g_log_mutex(false);
        os::Event g_log_event(os::EventClearMode_AutoClear);
        LogLine g_log_queue[LogQueueCapacity]{};
        size_t g_log_next = 0;
        size_t g_log_count = 0;
        os::ThreadType g_log_thread;
        alignas(os::ThreadStackAlignment) u8 g_log_stack[0x4000];
        std::atomic<u64> g_keyboard_address{0};
        std::atomic<bool> g_refresh_address{false};
        u64 g_input_target = 0;

        u64 CurrentInputAddress() {
            const auto address = g_keyboard_address.load(std::memory_order_acquire);
            if (address != g_input_target) {
                g_input_target = address;
                ResetK380InputChannel();
            }
            return address;
        }

        u64 ReadKeyboardAddress() {
            FsFile file;
            if (R_FAILED(fs::OpenSdFile(&file, K380_ADDRESS_FILE, FsOpenMode_Read))) {
                return 0;
            }
            char text[K380_ADDRESS_FILE_LIMIT];
            u64 size = 0;
            const auto result = fsFileRead(&file, 0, text, sizeof(text), FsReadOption_None, &size);
            fsFileClose(&file);
            return R_SUCCEEDED(result) && size < sizeof(text) ? k380_parse_address(text, size) : 0;
        }

        void WriteLine(const char *line, size_t size) {
            R_DISCARD(fs::CreateAtmosphereSdFile(LogPath, 0, 0));
            FsFile file;
            if (R_FAILED(fs::OpenAtmosphereSdFile(&file, LogPath, FsOpenMode_Write | FsOpenMode_Append))) {
                return;
            }
            s64 offset = 0;
            if (R_SUCCEEDED(fsFileGetSize(&file, &offset)) && offset >= 0 && offset <= LogSizeLimit - static_cast<s64>(size)) {
                fsFileWrite(&file, offset, line, size, FsWriteOption_Flush);
            }
            fsFileClose(&file);
        }

        bool PopLine(LogLine &line) {
            std::scoped_lock lock(g_log_mutex);
            if (g_log_count == 0) {
                return false;
            }
            line = g_log_queue[g_log_next];
            g_log_next = (g_log_next + 1) % LogQueueCapacity;
            --g_log_count;
            return true;
        }

        void QueueLine(const LogLine &line, int length) {
            if (length <= 0 || static_cast<size_t>(length) >= sizeof(line.text)) {
                return;
            }
            {
                std::scoped_lock lock(g_log_mutex);
                if (line.snapshot_handle >= 0 && g_log_count != 0) {
                    auto &last = g_log_queue[(g_log_next + g_log_count - 1) % LogQueueCapacity];
                    if (last.snapshot_handle == line.snapshot_handle) {
                        last = line;
                        last.size = static_cast<size_t>(length);
                        return;
                    }
                }
                if (g_log_count == LogQueueCapacity) {
                    return;
                }
                auto &entry = g_log_queue[(g_log_next + g_log_count) % LogQueueCapacity];
                entry = line;
                entry.size = static_cast<size_t>(length);
                ++g_log_count;
            }
            g_log_event.Signal();
        }

        void WritePendingLines(void *) {
            mitm::WaitInitialized();
            const auto address = ReadKeyboardAddress();
            g_keyboard_address.store(address, std::memory_order_relaxed);
            LogPairing(address ? "Keyboard address loaded from SD" : "Keyboard address missing or invalid", -1, -1, -1, -1);
            while (true) {
                g_log_event.Wait();
                if (g_refresh_address.exchange(false, std::memory_order_acq_rel)) {
                    g_keyboard_address.store(ReadKeyboardAddress(), std::memory_order_release);
                }
                os::SleepThread(TimeSpan::FromMilliSeconds(200));
                LogLine line;
                for (size_t i = 0; i < LogQueueCapacity && PopLine(line); ++i) {
                    WriteLine(line.text, line.size);
                }
            }
        }

        void LogHidCounts(k380::HidUpdate update, const k380::HidCounts &counts) {
            constexpr const char *names[]{"link_open", "interrupt_open", "interrupt_close", "link_close", "counts", "mode"};
            if (update != k380::HidUpdate::Counters) {
                SetK380InputChannel(counts.local_cid != 0 && counts.mode == 0 &&
                                    update != k380::HidUpdate::ChannelClosed && update != k380::HidUpdate::LinkClosed);
            }
            LogLine line{};
            if (update == k380::HidUpdate::Counters) {
                line.snapshot_handle = counts.handle;
            }
            const auto tick = static_cast<unsigned long long>(armGetSystemTick());
            const auto n = std::snprintf(line.text, sizeof(line.text),
                                         "%llu K380 HID %s handle=0x%03x cid=0x%04x mode=%u rx_acl_pdus=%llu rx_interrupt_pdus=%llu rx_input_reports=%llu\n",
                                         tick, names[static_cast<size_t>(update)], static_cast<unsigned>(counts.handle),
                                         static_cast<unsigned>(counts.local_cid), static_cast<unsigned>(counts.mode),
                                         static_cast<unsigned long long>(counts.acl_pdus), static_cast<unsigned long long>(counts.interrupt_pdus),
                                         static_cast<unsigned long long>(counts.input_reports));
            QueueLine(line, n);
        }
    }

    u64 RefreshK380Address(u64 expected) {
        const auto address = CurrentInputAddress();
        if (expected && expected != address) {
            g_refresh_address.store(true, std::memory_order_release);
            g_log_event.Signal();
        }
        return address;
    }

    Result StartTraceLog() {
        const auto writer_priority = os::GetThreadCurrentPriority(os::GetCurrentThread()) + 1;
        R_TRY(os::CreateThread(&g_log_thread, WritePendingLines, nullptr, g_log_stack, sizeof(g_log_stack), writer_priority));
        os::StartThread(&g_log_thread);
        R_SUCCEED();
    }

    void LogPairing(const char *event, int status, int io, int oob, int auth) {
        LogLine line{};
        const auto tick = static_cast<unsigned long long>(armGetSystemTick());
        const auto n = std::snprintf(line.text, sizeof(line.text), "%llu %s status=%d io=%d oob=%d auth=%d\n",
                                     tick, event, status, io, oob, auth);
        QueueLine(line, n);
    }

    Result UartPortService::OpenPort(sf::Out<bool> out, u32 port, u32 baud_rate,
                                    UartFlowControlMode flow_control_mode, u32 device_variation,
                                    bool invert_tx, bool invert_rx, bool invert_rts, bool invert_cts,
                                    sf::CopyHandle &&send_handle, sf::CopyHandle &&receive_handle,
                                    u64 send_length, u64 receive_length) {
        bool opened = false;
        const Result rc = uartPortSessionOpenPortFwd(&m_port, &opened, port, baud_rate, flow_control_mode,
                                                    device_variation, invert_tx, invert_rx, invert_rts, invert_cts,
                                                    send_handle.GetOsHandle(), receive_handle.GetOsHandle(), send_length, receive_length);
        out.SetValue(opened);
        if (R_SUCCEEDED(rc) && opened) {
            m_trace = {};
            LogPairing("Bluetooth UART port opened", -1, -1, -1, -1);
        }
        R_RETURN(rc);
    }

    Result UartPortService::OpenPortForDev(sf::Out<bool> out, u32 port, u32 baud_rate,
                                          UartFlowControlMode flow_control_mode, u32 device_variation,
                                          bool invert_tx, bool invert_rx, bool invert_rts, bool invert_cts,
                                          sf::CopyHandle &&send_handle, sf::CopyHandle &&receive_handle,
                                          u64 send_length, u64 receive_length) {
        bool opened = false;
        const Result rc = uartPortSessionOpenPortForDevFwd(&m_port, &opened, port, baud_rate, flow_control_mode,
                                                          device_variation, invert_tx, invert_rx, invert_rts, invert_cts,
                                                          send_handle.GetOsHandle(), receive_handle.GetOsHandle(), send_length, receive_length);
        out.SetValue(opened);
        if (R_SUCCEEDED(rc) && opened) {
            m_trace = {};
            LogPairing("Bluetooth UART dev port opened", -1, -1, -1, -1);
        }
        R_RETURN(rc);
    }

    Result UartPortService::GetWritableLength(sf::Out<u64> out) {
        R_RETURN(uartPortSessionGetWritableLength(&m_port, out.GetPointer()));
    }

    Result UartPortService::Send(sf::Out<u64> out_size, const sf::InAutoSelectBuffer &data) {
        R_TRY(uartPortSessionSend(&m_port, data.GetPointer(), data.GetSize(), out_size.GetPointer()));
        m_trace.SetTargetAddress(CurrentInputAddress());
        m_trace.Feed(false, data.GetPointer(), std::min<u64>(data.GetSize(), out_size.GetValue()), LogPairing, LogHidCounts);
        R_SUCCEED();
    }

    Result UartPortService::GetReadableLength(sf::Out<u64> out) {
        R_RETURN(uartPortSessionGetReadableLength(&m_port, out.GetPointer()));
    }

    Result UartPortService::Receive(sf::Out<u64> out_size, const sf::OutAutoSelectBuffer &data) {
        R_TRY(uartPortSessionReceive(&m_port, data.GetPointer(), data.GetSize(), out_size.GetPointer()));
        m_trace.SetTargetAddress(CurrentInputAddress());
        m_trace.Feed(true, data.GetPointer(), std::min<u64>(data.GetSize(), out_size.GetValue()),
                     LogPairing, LogHidCounts, ActiveK380Capture(), ActiveClassicScan());
        R_SUCCEED();
    }

    Result UartPortService::BindPortEvent(sf::Out<bool> out, sf::OutCopyHandle out_handle,
                                         UartPortEventType type, s64 threshold) {
        Handle handle = INVALID_HANDLE;
        R_TRY(uartPortSessionBindPortEventFwd(&m_port, type, threshold, out.GetPointer(), &handle));
        out_handle.SetValue(handle, handle != INVALID_HANDLE);
        R_SUCCEED();
    }

    Result UartPortService::UnbindPortEvent(sf::Out<bool> out, UartPortEventType type) {
        R_RETURN(uartPortSessionUnbindPortEvent(&m_port, type, out.GetPointer()));
    }

    Result UartMitmService::CreatePortSession(sf::Out<sf::SharedPointer<impl::IPortSession>> out) {
        UartPortSession port{};
        const Result rc = uartCreatePortSessionFwd(m_forward_service.get(), &port);
        LogPairing("Bluetooth UART CreatePortSession", rc.GetValue(), -1, -1, -1);
        R_TRY(rc);
        const sf::cmif::DomainObjectId target_object_id{serviceGetObjectId(&port.s)};
        out.SetValue(sf::CreateSharedObjectEmplaced<impl::IPortSession, UartPortService>(port), target_object_id);
        R_SUCCEED();
    }
}
