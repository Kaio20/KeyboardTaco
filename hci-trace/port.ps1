param(
    [Parameter(Mandatory)] [string] $AtmosphereSource,
    [Parameter(Mandatory)] [string] $UpstreamUartSource
)

$ErrorActionPreference = 'Stop'
$atmosphereRoot = (Resolve-Path -LiteralPath $AtmosphereSource).Path
$upstreamRoot = (Resolve-Path -LiteralPath $UpstreamUartSource).Path
$mitmSource = Join-Path $atmosphereRoot 'stratosphere/ams_mitm/source'
$moduleManagement = Join-Path $mitmSource 'amsmitm_module_management.cpp'
$versionHeader = Join-Path $atmosphereRoot 'libraries/libvapours/include/vapours/ams/ams_api_version.h'
$version = Get-Content -LiteralPath $versionHeader -Raw
if ($version -notmatch 'ATMOSPHERE_RELEASE_VERSION_MAJOR\s+1\b' -or
    $version -notmatch 'ATMOSPHERE_RELEASE_VERSION_MINOR\s+12\b' -or
    $version -notmatch 'ATMOSPHERE_RELEASE_VERSION_MICRO\s+2\b') {
    throw 'This port requires the Atmosphère 1.12.2 source tree.'
}

$traceSource = Join-Path $mitmSource 'uart_mitm'
New-Item -ItemType Directory -Force -Path $traceSource | Out-Null
foreach ($file in @('uart_shim.c', 'uart_shim.h')) {
    Copy-Item -LiteralPath (Join-Path $upstreamRoot $file) -Destination $traceSource
}
$moduleHeader = Get-Content -LiteralPath (Join-Path $upstreamRoot 'uartmitm_module.hpp') -Raw
$moduleHeader = $moduleHeader.Replace('AMS_GET_SYSTEM_THREAD_PRIORITY(uart, IpcServer) - 1', 'AMS_GET_SYSTEM_THREAD_PRIORITY(socket, ResolverIpcServer) - 1')
$moduleHeader = $moduleHeader.Replace('    DEFINE_MITM_MODULE_CLASS', "    void DeclareTraceUart();`n`n    DEFINE_MITM_MODULE_CLASS")
[IO.File]::WriteAllText((Join-Path $traceSource 'uartmitm_module.hpp'), $moduleHeader)
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'k380_trace.hpp') -Destination $traceSource
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'hid_acl_trace.hpp') -Destination $traceSource
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'uart_port.cpp') -Destination $traceSource

$service = Get-Content -LiteralPath (Join-Path $upstreamRoot 'uart_mitm_service.hpp') -Raw
$service = $service.Replace('#include "uart_mitm_logger.hpp"', '#include "k380_trace.hpp"')
$service = $service.Replace('sf::CopyHandle ', 'sf::CopyHandle &&')
$service = $service.Replace('is_invert_cts, send_handle, receive_handle,', 'is_invert_cts, std::move(send_handle), std::move(receive_handle),')
$service = $service.Replace('IPortSession, AMS_UART_IPORTSESSION_MITM_INTERFACE_INFO)', 'IPortSession, AMS_UART_IPORTSESSION_MITM_INTERFACE_INFO, 0)')
$service = $service.Replace('IUartMitmInterface, AMS_UART_MITM_INTERFACE_INFO)', 'IUartMitmInterface, AMS_UART_MITM_INTERFACE_INFO, 0)')
$oldPortState = '(?s)    class UartPortService \{.*?(?=        public:\s*/\* Actual command API\. \*/)'
$newPortState = @'
    Result StartTraceLog();
    void LogPairing(const char *event, int status, int io, int oob, int auth);

    class UartPortService {
        private:
            UartPortSession m_port;
            k380::PairingTrace m_trace;
        public:
            explicit UartPortService(UartPortSession port) : m_port(port) {}
            ~UartPortService() { uartPortSessionClose(&m_port); }

'@
if ([regex]::Matches($service, $oldPortState).Count -ne 1) {
    throw 'Unexpected upstream UART interface.'
}
[IO.File]::WriteAllText((Join-Path $traceSource 'uart_mitm_service.hpp'), ($service -replace $oldPortState, ($newPortState + "`n")))

$module = Get-Content -LiteralPath (Join-Path $upstreamRoot 'uartmitm_module.cpp') -Raw
$module = $module.Replace('#include "uart_mitm_logger.hpp"', '')
$module = $module.Replace('static constexpr size_t MaxDomains = 0;', 'static constexpr size_t MaxDomains = 4;')
$module = $module.Replace('static constexpr size_t MaxDomainObjects = 0;', "static constexpr size_t MaxDomainObjects = 24;`n            static constexpr bool CanDeferInvokeRequest = false;`n            static constexpr bool CanManageMitmServers = true;")
$module = $module.Replace('        ServerManager g_server_manager;', "        ServerManager g_server_manager;`n        Result g_uart_declaration;")
$module = $module.Replace('                case PortIndex_Mitm:', "                case PortIndex_Mitm:`n                    LogPairing(`"Bluetooth UART service intercepted`", -1, -1, -1, -1);")
$start = $module.IndexOf('        bool ShouldMitmUart()')
if ($start -lt 0) { throw 'Unexpected upstream UART initializer.' }
$module = $module.Substring(0, $start) + @'
    }

    void DeclareTraceUart() {
        if (hos::GetVersion() == hos::Version_21_1_0) {
            g_uart_declaration = sm::mitm::DeclareFutureMitm(UartMitmServiceName);
        }
    }

    void MitmModule::ThreadFunction(void *) {
        if (hos::GetVersion() != hos::Version_21_1_0) {
            return;
        }
        if (R_FAILED(StartTraceLog())) {
            if (R_SUCCEEDED(g_uart_declaration)) {
                R_DISCARD(sm::mitm::ClearFutureMitm(UartMitmServiceName));
            }
            return;
        }
        LogPairing("=== KeyboardTaco HCI trace v3 for F4:73:35:65:A9:C2 ===", -1, -1, -1, -1);
        LogPairing("Early UART declaration", g_uart_declaration.GetValue(), -1, -1, -1);

        const auto result = g_server_manager.RegisterMitmServer<UartMitmService>(PortIndex_Mitm, UartMitmServiceName);
        if (R_FAILED(result)) {
            LogPairing("KeyboardTaco UART registration failed", result.GetValue(), -1, -1, -1);
            if (R_SUCCEEDED(g_uart_declaration)) {
                R_DISCARD(sm::mitm::ClearFutureMitm(UartMitmServiceName));
            }
            return;
        }
        LogPairing("UART registration complete", -1, -1, -1, -1);
        g_server_manager.LoopProcess();
    }
}
'@
[IO.File]::WriteAllText((Join-Path $traceSource 'uartmitm_module.cpp'), $module)

$management = Get-Content -LiteralPath $moduleManagement -Raw
if ($management -notmatch 'uart_mitm/uartmitm_module.hpp') {
    $management = $management.Replace('#include "mitm_pm/mitm_pm_module.hpp"', "#include `"mitm_pm/mitm_pm_module.hpp`"`n#include `"uart_mitm/uartmitm_module.hpp`"")
    $management = $management.Replace('            ModuleId_PmService,', "            ModuleId_PmService,`n            ModuleId_UartTrace,")
    $management = $management.Replace('            GetModuleDefinition<pm::MitmModule>(),', "            GetModuleDefinition<pm::MitmModule>(),`n            GetModuleDefinition<uart::MitmModule>(),")
}
if ($management -notmatch 'uart::DeclareTraceUart\(') {
    $management = $management.Replace('    void LaunchAllModules() {', "    void LaunchAllModules() {`n        uart::DeclareTraceUart();`n")
}
[IO.File]::WriteAllText($moduleManagement, $management)
