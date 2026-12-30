#include <switch.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "keyboard_taco/k380_address.h"
#include "keyboard_taco/k380_text.h"
#include "setup.h"

#define DIRECTORY "sdmc:/switch/KeyboardTaco"
#define VERSION "0.4.2"
#define NS_PER_SECOND 1000000000ULL

static BtdrvAddress k380_address;
static BtdrvAddress target;
static BtdrvAddress driver_target;
static bool k380_configured;
static bool target_selected;
static bool setup_reboot_pending;
static char target_name[64]="No keyboard selected";
static FILE *logfile;
static PadState pad;
static bool running=true;
static bool driver_available;
static bool manager_available;
enum { ManagerListCapacity=12 };
static size_t manager_limit=ManagerListCapacity;
static Event mc_core_event;
static Event mc_hid_event;
static bool mc_hid_connected;
static const char *status_color=CONSOLE_WHITE;
static char status_text[128];

static void load_keyboard_address(void) {
    FILE *file=fopen("sdmc:" K380_ADDRESS_FILE,"rb");
    if (!file) return;
    char text[K380_ADDRESS_FILE_LIMIT];
    const size_t size=fread(text,1,sizeof(text),file);
    uint64_t address=size<sizeof(text)&&!ferror(file)?k380_parse_address(text,size):0;
    fclose(file);
    if (!address) return;
    for (size_t i=6;i>0;--i) {
        k380_address.address[i-1]=(u8)address;
        address>>=8;
    }
    driver_target=target=k380_address;
    k380_configured=target_selected=true;
    snprintf(target_name,sizeof(target_name),"Logitech K380 (configured)");
}

static void record(const char *fmt, ...) {
    if (!logfile) return;
    va_list args;
    va_start(args,fmt);
    vfprintf(logfile,fmt,args);
    va_end(args);
    fflush(logfile);
}

static void result(const char *operation,Result rc) {
    record("%s: 0x%08lX\n",operation,(unsigned long)rc);
}

static void status(const char *color,const char *fmt, ...) {
    status_color=color;
    va_list args;
    va_start(args,fmt);
    vsnprintf(status_text,sizeof(status_text),fmt,args);
    va_end(args);
    record("Result: %s\n",status_text);
}

static void close_driver(void) {
    if (eventActive(&mc_core_event)) eventClose(&mc_core_event);
    if (eventActive(&mc_hid_event)) eventClose(&mc_hid_event);
    mc_hid_connected=false;
    if (driver_available) btdrvExit();
    driver_available=false;
}

static void driver_result(const char *operation,Result rc) {
    result(operation,rc);
    if (rc==KERNELRESULT(ConnectionClosed)) close_driver();
}

static bool ensure_driver(void) {
    if (driver_available) return true;
    const Result rc=btdrvInitialize();
    result("btdrvInitialize",rc);
    driver_available=R_SUCCEEDED(rc);
    if (!driver_available)
        status(CONSOLE_RED,"Could not open the Bluetooth driver (0x%08lX).",(unsigned long)rc);
    return driver_available;
}

static Result open_input_port(Service *service) {
    Handle port=INVALID_HANDLE;
    const Result rc=svcConnectToNamedPort(&port,K380_INPUT_SERVICE);
    if (R_SUCCEEDED(rc)) serviceCreate(service,port);
    return rc;
}

static void address_text(char text[18],BtdrvAddress address) {
    const u8 *b=address.address;
    snprintf(text,18,"%02X:%02X:%02X:%02X:%02X:%02X",
             (unsigned)b[0],(unsigned)b[1],(unsigned)b[2],
             (unsigned)b[3],(unsigned)b[4],(unsigned)b[5]);
}

static void screen(const char *title) {
    char address[18];
    if (target_selected) address_text(address,driver_target);
    else snprintf(address,sizeof(address),"-");
    printf(CONSOLE_RESET);
    consoleClear();
    printf(CONSOLE_CYAN
           "  KeyboardTaco Classic                         v" VERSION "\n"
           "  ---------------------------------------------------\n\n"
           CONSOLE_WHITE "  %s\n" CONSOLE_RESET
           "  Target   %.45s   %s\n\n",title,target_name,address);
}

static u64 input(void) {
    if (!appletMainLoop()) {
        running=false;
        return 0;
    }
    padUpdate(&pad);
    const u64 buttons=padGetButtonsDown(&pad);
    if (buttons&HidNpadButton_Plus) running=false;
    return buttons;
}

static bool same_address(BtdrvAddress address,BtdrvAddress expected) {
    BtdrvAddress reverse;
    for (size_t i=0;i<sizeof(reverse.address);++i)
        reverse.address[i]=expected.address[sizeof(reverse.address)-1-i];
    return !memcmp(address.address,expected.address,sizeof(address.address))||
           !memcmp(address.address,reverse.address,sizeof(address.address));
}

static bool matches_target(BtdrvAddress address) {
    return target_selected&&same_address(address,target);
}

static void record_target(const char *operation,BtdrvAddress address) {
    char text[18];
    address_text(text,address);
    record("%s: %s (%s)\n",operation,target_name,text);
}

typedef enum {
    TargetUnknown,
    TargetAbsent,
    TargetPresent,
} TargetState;

static TargetState manager_state(bool paired) {
    if (!manager_available) return TargetUnknown;
    union {
        BtmConnectedDeviceV13 connected[ManagerListCapacity];
        BtmDeviceInfoV13 paired[ManagerListCapacity];
    } devices={0};
    const size_t entry_size=paired?sizeof(devices.paired[0]):sizeof(devices.connected[0]);
    const size_t capacity=btmGetServiceSession()->pointer_buffer_size/entry_size;
    const size_t limit=capacity<manager_limit?capacity:manager_limit;
    if (!limit) return TargetUnknown;

    s32 count=0;
    const Result rc=paired?btmGetDeviceInfo(BtmProfile_None,devices.paired,limit,&count):
                            btmGetDeviceCondition(BtmProfile_Hid,devices.connected,limit,&count);
    if (R_FAILED(rc)) {
        result(paired?"btmGetDeviceInfo":"btmGetDeviceCondition",rc);
        if (rc==KERNELRESULT(ConnectionClosed)) {
            btmExit();
            manager_available=false;
            if (manager_limit>1) {
                manager_limit=1;
                const Result retry=btmInitialize();
                result("btmInitialize after closed session",retry);
                manager_available=R_SUCCEEDED(retry);
                if (manager_available) return manager_state(paired);
            }
        }
        return TargetUnknown;
    }

    for (s32 i=0;i<count&&i<(s32)limit;++i) {
        const BtdrvAddress address=paired?devices.paired[i].addr:devices.connected[i].address;
        if (matches_target(address)) {
            driver_target=address;
            return TargetPresent;
        }
    }
    if (count<0||count>=(s32)limit) {
        record("BTM %s status incomplete: count=%ld capacity=%zu\n",
               paired?"bond":"HID",(long)count,limit);
        return TargetUnknown;
    }
    return TargetAbsent;
}

static void open_mc_events(void) {
    if (eventActive(&mc_core_event)&&eventActive(&mc_hid_event)) return;
    Service service={0};
    Result rc=smGetService(&service,"mc");
    result("MissionControl service",rc);
    if (R_FAILED(rc)) return;
    u32 version=0;
    rc=serviceDispatchOut(&service,0,version);
    serviceClose(&service);
    result("MissionControl GetVersion",rc);
    if (R_FAILED(rc)) return;
    record("MissionControl version: %u.%u.%u\n",
           (unsigned)(version>>16),(unsigned)((version>>8)&255),(unsigned)(version&255));
    // The audited 0.14/0.15 releases and 0.16.2 provide the driver MITM to
    // applications. 0.16.0 routes the same commands to the native service.
    const bool app_events=(version>=0x000e01&&version<0x001000)||version==0x001002;
    if (!app_events) {
        record("MissionControl event handles unavailable for this version. Use MissionControl 0.16.2.\n");
        return;
    }

    // With MissionControl active and the system stack running, these calls
    // return its notification handles for applications.
    bool enabled=false;
    rc=btdrvIsBluetoothEnabled(&enabled);
    driver_result("btdrvIsBluetoothEnabled before MissionControl events",rc);
    if (R_FAILED(rc)||!enabled) return;
    if (!eventActive(&mc_core_event))
        driver_result("MissionControl core event",btdrvInitializeBluetooth(&mc_core_event));
    if (driver_available&&!eventActive(&mc_hid_event))
        driver_result("MissionControl HID event",btdrvInitializeHid(&mc_hid_event));
}

static void observe_mc_hid(void) {
    if (!eventActive(&mc_hid_event)||R_FAILED(eventWait(&mc_hid_event,0))) return;
    BtdrvHidEventInfo event={0};
    BtdrvHidEventType type=(BtdrvHidEventType)UINT32_MAX;
    const Result rc=btdrvGetHidEventInfo(&event,sizeof(event),&type);
    if (R_FAILED(rc)) {
        driver_result("MissionControl GetHidEventInfo",rc);
        return;
    }
    if (type!=BtdrvHidEventType_Connection||!matches_target(event.connection.v12.addr)) return;
    const BtdrvHidConnectionStatus connection=event.connection.v12.status;
    mc_hid_connected=connection==BtdrvHidConnectionStatus_Opened;
    record("MissionControl target HID state: %u\n",(unsigned)connection);
}

static TargetState hid_state(void) {
    observe_mc_hid();
    const TargetState state=manager_state(false);
    if (state==TargetAbsent) mc_hid_connected=false;
    return state==TargetUnknown&&mc_hid_connected?TargetPresent:state;
}

enum { MaxScanDevices=32, ScanPageSize=8, ScanFound=1, ScanPaired=2, ScanHci=4 };

typedef struct {
    BtdrvAddress address;
    char name[64];
    unsigned priority;
    unsigned sources;
} ScanDevice;

static bool name_contains(const char *name,const char *keyword) {
    const size_t length=strlen(keyword);
    for (;*name;++name)
        if (!strncasecmp(name,keyword,length)) return true;
    return false;
}

static void add_device(ScanDevice devices[],size_t *count,BtdrvAddress address,const char *name,unsigned sources) {
    const BtdrvAddress empty={0};
    ScanDevice candidate={ .address=address, .sources=sources };
    if (!memcmp(candidate.address.address,empty.address,sizeof(empty.address))) return;
    for (size_t i=0;i<sizeof(candidate.name)-1&&name[i];++i) {
        const unsigned char c=(unsigned char)name[i];
        candidate.name[i]=c>=32&&c<=126?(char)c:'?';
    }
    if (k380_configured&&same_address(address,k380_address)) {
        candidate.address=k380_address;
        candidate.priority=3;
    } else if (name_contains(candidate.name,"K380")) candidate.priority=2;
    else if (name_contains(candidate.name,"Keyboard")||name_contains(candidate.name,"Tastatur")) candidate.priority=1;

    size_t lowest=0;
    for (size_t i=0;i<*count;++i) {
        if (!memcmp(candidate.address.address,devices[i].address.address,sizeof(candidate.address.address))) {
            candidate.sources|=devices[i].sources;
            if (candidate.priority>devices[i].priority||(!devices[i].name[0]&&candidate.name[0]))
                devices[i]=candidate;
            else devices[i].sources=candidate.sources;
            return;
        }
        if (devices[i].priority<devices[lowest].priority) lowest=i;
    }
    if (*count<MaxScanDevices) devices[(*count)++]=candidate;
    else if (candidate.priority>devices[lowest].priority) devices[lowest]=candidate;
}

static void add_saved_keyboards(ScanDevice devices[],size_t *count) {
    if (!manager_available) return;
    BtmDeviceInfoV13 entries[ManagerListCapacity]={0};
    const size_t capacity=btmGetServiceSession()->pointer_buffer_size/sizeof(entries[0]);
    const size_t limit=capacity<manager_limit?capacity:manager_limit;
    if (!limit) return;
    s32 total=0;
    const Result rc=btmGetDeviceInfo(BtmProfile_None,entries,limit,&total);
    if (R_FAILED(rc)) {
        result("Read saved Bluetooth keyboards",rc);
        return;
    }
    for (s32 i=0;i<total&&i<(s32)limit;++i) {
        char name[64];
        snprintf(name,sizeof(name),"%.63s",entries[i].name);
        const u8 *cod=entries[i].class_of_device.class_of_device;
        const bool keyboard_class=(cod[1]&0x1f)==5&&(cod[0]&0x40)!=0;
        if ((k380_configured&&same_address(entries[i].addr,k380_address))||keyboard_class||
            name_contains(name,"Keyboard")||name_contains(name,"Tastatur"))
            add_device(devices,count,entries[i].addr,name,ScanPaired);
    }
}

static int compare_devices(const void *left,const void *right) {
    const ScanDevice *a=left;
    const ScanDevice *b=right;
    if (a->priority!=b->priority) return a->priority>b->priority?-1:1;
    const int by_name=strcasecmp(a->name,b->name);
    if (by_name) return by_name;
    return memcmp(a->address.address,b->address.address,sizeof(a->address.address));
}

static const char *scan_source_label(unsigned sources) {
    if (sources&ScanHci) return (sources&ScanPaired)?"HCI + paired":"HCI scan";
    if (sources&ScanFound) return (sources&ScanPaired)?"Radio + paired":"Radio";
    return (sources&ScanPaired)?"Paired":"Configured address";
}

static void choose_device(ScanDevice devices[],size_t count,bool target_seen) {
    qsort(devices,count,sizeof(devices[0]),compare_devices);
    size_t selected=0;
    bool redraw=true;
    while (running) {
        if (redraw) {
            screen("Select a Bluetooth device");
            printf("  Nearby devices and saved keyboards. K380 first.\n");
            if (!target_seen)
                printf("  The selected device did not reply to the scan.\n");
            printf("  [D-pad up/down] Move  [A] Select  [B] Back\n\n");
            const size_t first=selected/ScanPageSize*ScanPageSize;
            for (size_t i=first;i<count&&i<first+ScanPageSize;++i) {
                char address[18];
                address_text(address,devices[i].address);
                printf("%s  %c %-33.33s %s  %s" CONSOLE_RESET "\n",
                       i==selected?CONSOLE_CYAN:CONSOLE_RESET,
                       i==selected?'>':' ',
                       devices[i].name[0]?devices[i].name:"(Unknown name)",address,scan_source_label(devices[i].sources));
            }
            printf("\n  %zu of %zu devices\n",selected+1,count);
            consoleUpdate(NULL);
            redraw=false;
        }
        const u64 buttons=input();
        if ((buttons&HidNpadButton_B)||!running) break;
        if (buttons&HidNpadButton_A) {
            driver_target=target=devices[selected].address;
            target_selected=true;
            snprintf(target_name,sizeof(target_name),"%s",
                     devices[selected].name[0]?devices[selected].name:"Unknown name");
            mc_hid_connected=false;
            record_target("Selected Bluetooth target",driver_target);
            record("Selected Bluetooth sources: %s\n",scan_source_label(devices[selected].sources));
            status(CONSOLE_GREEN,"Device selected. [R] Pair, [X] Reconnect.");
            return;
        }
        if (buttons&HidNpadButton_Up) {
            selected=(selected+count-1)%count;
            redraw=true;
        } else if (buttons&HidNpadButton_Down) {
            selected=(selected+1)%count;
            redraw=true;
        }
        svcSleepThread(16000000);
    }
    status(CONSOLE_YELLOW,"Selection cancelled. Target is %s.",target_name);
}

static void show_inquiry_devices(ScanDevice devices[],size_t count,bool target_seen) {
    add_saved_keyboards(devices,&count);
    if (k380_configured) add_device(devices,&count,k380_address,"Logitech K380",0);
    if (count) choose_device(devices,count,target_seen);
    else status(CONSOLE_YELLOW,"No Classic devices found. Check pairing mode and try [A] again.");
}

static bool read_hci_scan(Service *service,ScanDevice devices[],size_t *count) {
    bool target_seen=false;
    unsigned received=0;
    for (u32 index=0;index<K380_SCAN_CAPACITY;++index) {
        K380ScanDevice found={0};
        const Result rc=serviceDispatchInOut(service,K380_INPUT_SCAN_READ,index,found);
        if (R_FAILED(rc)) {
            result("Read HCI Classic result",rc);
            break;
        }
        if (!found.present) break;
        BtdrvAddress address;
        memcpy(address.address,found.address,sizeof(address.address));
        target_seen|=matches_target(address);
        ++received;
        add_device(devices,count,address,found.name,ScanHci);
    }
    record("HCI Classic results: unique_devices=%u target_seen=%u\n",received,(unsigned)target_seen);
    return target_seen;
}

static void inquiry(void) {
    open_mc_events();
    if (!ensure_driver()) return;
    const bool mc_ready=eventActive(&mc_core_event);
    if (mc_ready) (void)eventWait(&mc_core_event,0);
    screen("Scan for Bluetooth devices");
    printf("  Hold a free Pair Button until its LED flashes fast.\n\n");
    printf(CONSOLE_CYAN "  [B] " CONSOLE_RESET "Stop scan and show results\n");
    consoleUpdate(NULL);

    // UINT32_MAX tells libnx to request the driver's default service set.
    ScanDevice devices[MaxScanDevices];
    size_t count=0;
    Service hci_scan={0};
    Result hci_rc=open_input_port(&hci_scan);
    if (R_SUCCEEDED(hci_rc)) hci_rc=serviceDispatch(&hci_scan,K380_INPUT_SCAN_BEGIN);
    result("Begin HCI Classic scan",hci_rc);
    const Result start=btdrvStartInquiry(UINT32_MAX,10*NS_PER_SECOND);
    driver_result("btdrvStartInquiry",start);
    if (R_FAILED(start)) {
        if (serviceIsActive(&hci_scan)) serviceClose(&hci_scan);
        if (running) show_inquiry_devices(devices,0,false);
        return;
    }

    const u64 deadline=armGetSystemTick()+armNsToTicks(10*NS_PER_SECOND);
    bool started_event=false, stopped_event=false;
    unsigned read_count=0;
    Result last_error=0;
    while (running&&armGetSystemTick()<deadline) {
        if (input()&HidNpadButton_B || !running) break;
        if (mc_ready&&R_FAILED(eventWait(&mc_core_event,0))) {
            svcSleepThread(30000000);
            continue;
        }
        BtdrvEventInfo event={0};
        BtdrvEventType type=(BtdrvEventType)UINT32_MAX;
        Result rc=btdrvGetEventInfo(&event,sizeof(event),&type);
        if (R_FAILED(rc)) {
            last_error=rc;
            if (rc==KERNELRESULT(ConnectionClosed)) break;
        }
        else {
            ++read_count;
            if (type==BtdrvEventType_InquiryDevice)
                add_device(devices,&count,event.inquiry_device.v12.addr,event.inquiry_device.v12.name,ScanFound);
            else if (type==BtdrvEventType_InquiryStatus) {
                const u8 state=event.inquiry_status.v12.status;
                if (state==BtdrvInquiryStatus_Started) started_event=true;
                else if (state==BtdrvInquiryStatus_Stopped&&started_event) {
                    stopped_event=true;
                    break;
                }
            }
        }
        svcSleepThread(30000000);
    }
    if (last_error) driver_result("Last btdrvGetEventInfo error",last_error);
    if (!stopped_event&&driver_available)
        driver_result("btdrvStopInquiry",btdrvStopInquiry());
    bool target_seen=false;
    for (size_t i=0;i<count;++i) target_seen|=matches_target(devices[i].address);
    record("Inquiry channel=%s unique_devices=%zu successful_reads=%u target_seen=%u\n",
           mc_ready?"MissionControl":"native",count,read_count,(unsigned)target_seen);
    if (running&&R_SUCCEEDED(hci_rc)) target_seen|=read_hci_scan(&hci_scan,devices,&count);
    if (serviceIsActive(&hci_scan)) serviceClose(&hci_scan);
    if (running) show_inquiry_devices(devices,count,target_seen);
}

typedef enum {
    PairingNone,
    PairingLegacyPin,
    PairingConfirmation,
    PairingNumber,
    PairingUnknown,
} PairingPrompt;

typedef struct {
    PairingPrompt prompt;
    s32 number;
    BtdrvAddress address;
} PairingNotice;

static PairingNotice pairing_notice(BtdrvEventType type,const BtdrvEventInfo *event) {
    if (type==BtdrvEventType_PairingPinCodeRequest&&
        matches_target(event->pairing_pin_code_request.addr))
        return (PairingNotice){ .prompt=PairingLegacyPin };
    if (type!=BtdrvEventType_SspRequest||!matches_target(event->ssp_request.v12.addr))
        return (PairingNotice){0};
    if (event->ssp_request.v12.flag==1)
        return (PairingNotice){
            .prompt=PairingConfirmation,
            .address=event->ssp_request.v12.addr,
        };
    const s32 number=event->ssp_request.v12.passkey;
    if (event->ssp_request.v12.flag==0&&number>=0&&number<=999999)
        return (PairingNotice){ .prompt=PairingNumber, .number=number };
    return (PairingNotice){ .prompt=PairingUnknown };
}

static bool same_notice(PairingNotice first,PairingNotice second) {
    return first.prompt==second.prompt&&first.number==second.number&&
           !memcmp(first.address.address,second.address.address,sizeof(first.address.address));
}

static Result read_signalled_pairing_notice(PairingNotice *notice) {
    BtdrvEventInfo event={0};
    BtdrvEventType type=(BtdrvEventType)UINT32_MAX;
    const Result rc=btdrvGetEventInfo(&event,sizeof(event),&type);
    if (R_SUCCEEDED(rc)) {
        *notice=pairing_notice(type,&event);
        record("MissionControl core event: type=%u target_prompt=%u\n",
               (unsigned)type,(unsigned)notice->prompt);
        if (type==BtdrvEventType_Connection&&matches_target(event.connection.v12.addr))
            record("Target connection event: type=%u\n",(unsigned)event.connection.v12.type);
    }
    return rc;
}

static void pairing_screen(PairingNotice notice,bool event_channel_ready,bool confirmation_sent) {
    screen("1 / 3    Pair keyboard");
    switch (notice.prompt) {
        case PairingNumber:
            printf(CONSOLE_GREEN "  Pairing code   %06ld\n\n" CONSOLE_RESET,(long)notice.number);
            printf("  Type the code on the keyboard and press Enter.\n");
            break;
        case PairingConfirmation:
            if (confirmation_sent) {
                printf("  Confirmation sent. Checking the connection.\n");
            } else {
                printf("  The system is waiting for controller confirmation.\n");
                printf(CONSOLE_CYAN "  [A] " CONSOLE_RESET "Confirm pairing with the selected device\n");
            }
            break;
        case PairingLegacyPin:
            printf(CONSOLE_GREEN "  Classic PIN   0000\n\n" CONSOLE_RESET);
            printf("  MissionControl sent the default PIN.\n");
            printf("  If prompted, type 0000 on the keyboard and press Enter.\n");
            break;
        case PairingUnknown:
            printf("  Pairing prompt received without a readable code.\n");
            break;
        case PairingNone:
            printf("  Put the keyboard in pairing mode.\n");
            if (!event_channel_ready)
                printf("  Pairing prompts require MissionControl 0.16.2.\n");
            break;
    }
    printf("\n  The key test starts when the keyboard connects.\n");
    printf(CONSOLE_CYAN "\n  [B] " CONSOLE_RESET "Cancel pairing\n");
    consoleUpdate(NULL);
}

static bool pair_target(bool *hid_requested) {
    *hid_requested=false;
    const TargetState initial_bond=manager_state(true);
    record("Pairing requested: saved_entry=%u status_known=%u\n",
           (unsigned)(initial_bond==TargetPresent),(unsigned)(initial_bond!=TargetUnknown));
    open_mc_events();
    if (!ensure_driver()) return false;
    const bool event_channel_ready=eventActive(&mc_core_event);
    pairing_screen((PairingNotice){0},event_channel_ready,false);
    // MissionControl signals its user event after handling the system event.
    // Drop an old signal without reading the native driver's shared slot.
    if (event_channel_ready) (void)eventWait(&mc_core_event,0);

    // TransportType is unused by CreateBond on this firmware.
    const BtdrvAddress address=driver_target;
    record_target("CreateBond target",address);
    const Result rc=btdrvCreateBond(address,0);
    driver_result("Native btdrvCreateBond",rc);
    if (R_FAILED(rc)) {
        if (rc==KERNELRESULT(ConnectionClosed))
            status(CONSOLE_RED,"The driver session closed during pairing. Outcome unknown.");
        else status(CONSOLE_RED,"Pairing request failed (0x%08lX).",(unsigned long)rc);
        return false;
    }

    const u64 start=armGetSystemTick();
    u64 deadline=start+armNsToTicks(25*NS_PER_SECOND);
    u64 next_status=start;
    PairingNotice displayed={0};
    bool cancelled=false;
    bool confirmation_sent=false;
    u64 try_hid_at=0;
    bool hid_connected=false;
    Result confirmation_rc=0;
    unsigned mc_signals=0;
    TargetState paired=TargetUnknown;
    bool saw_absent_bond=initial_bond==TargetAbsent;
    bool new_bond=false;
    while (running&&armGetSystemTick()<deadline) {
        const u64 buttons=input();
        if (buttons&HidNpadButton_B || !running) {
            cancelled=true;
            break;
        }
        const u64 now=armGetSystemTick();
        const PairingNotice pending=displayed;
        if (eventActive(&mc_core_event)&&R_SUCCEEDED(eventWait(&mc_core_event,0))) {
            ++mc_signals;
            PairingNotice notice={0};
            const Result read_rc=read_signalled_pairing_notice(&notice);
            if (R_FAILED(read_rc)) driver_result("MissionControl pairing event read",read_rc);
            else if (notice.prompt!=PairingNone&&!same_notice(notice,displayed)) {
                displayed=notice;
                if (notice.prompt==PairingNumber||notice.prompt==PairingLegacyPin) {
                    try_hid_at=0;
                    deadline=now+armNsToTicks(30*NS_PER_SECOND);
                } else if (notice.prompt==PairingConfirmation) {
                    deadline=now+armNsToTicks(30*NS_PER_SECOND);
                }
                pairing_screen(displayed,true,confirmation_sent);
            }
        }
        if (now>=next_status) {
            paired=manager_state(true);
            saw_absent_bond|=paired==TargetAbsent;
            new_bond=saw_absent_bond&&paired==TargetPresent;
            hid_connected=*hid_requested&&hid_state()==TargetPresent;
            if (new_bond||hid_connected) break;
            next_status=now+armNsToTicks(NS_PER_SECOND);
        }
        if ((buttons&HidNpadButton_A)&&pending.prompt==PairingConfirmation&&
            same_notice(pending,displayed)&&!confirmation_sent&&eventActive(&mc_core_event)&&
            armGetSystemTick()<deadline) {
            // On this firmware the driver uses the address and acceptance
            // flag for SSP consent. No passkey accompanies this request.
            confirmation_rc=btdrvRespondToSspRequest(pending.address,0,true,0);
            driver_result("Target SSP confirmation",confirmation_rc);
            if (R_FAILED(confirmation_rc)) break;
            confirmation_sent=true;
            const u64 confirmed_at=armGetSystemTick();
            deadline=confirmed_at+armNsToTicks(25*NS_PER_SECOND);
            try_hid_at=confirmed_at+armNsToTicks(4*NS_PER_SECOND);
            pairing_screen(displayed,true,true);
        }
        // Acknowledge the user's consent first. If BTM has not yet recorded
        // the bond, open the target HID link once during this same attempt.
        if (try_hid_at&&now>=try_hid_at) {
            try_hid_at=0;
            if (ensure_driver()) {
                const Result hid_rc=btdrvOpenHidConnection(address);
                driver_result("Target HID open during pairing",hid_rc);
                *hid_requested=R_SUCCEEDED(hid_rc);
            }
        }
        svcSleepThread(50000000);
    }
    record("Pairing result: stored=%u status_known=%u new_entry=%u event_channel=%u signals=%u prompt=%u confirmed_by_user=%u hid_requested=%u hid_connected=%u\n",
           (unsigned)(paired==TargetPresent),(unsigned)(paired!=TargetUnknown),(unsigned)new_bond,
           (unsigned)event_channel_ready,mc_signals,(unsigned)displayed.prompt,
           (unsigned)confirmation_sent,(unsigned)*hid_requested,(unsigned)hid_connected);
    if (new_bond||hid_connected) return true;
    if (confirmation_rc==KERNELRESULT(ConnectionClosed)) {
        status(CONSOLE_YELLOW,"The driver session closed during confirmation.");
        return false;
    }
    if (ensure_driver()) driver_result("btdrvCancelBond",btdrvCancelBond(address));
    if (R_FAILED(confirmation_rc)) {
        status(CONSOLE_RED,"Pairing confirmation failed (0x%08lX).",(unsigned long)confirmation_rc);
        return false;
    }
    if (cancelled||!running) status(CONSOLE_YELLOW,"Pairing cancelled.");
    else if (paired==TargetPresent)
        status(CONSOLE_YELLOW,"A saved pairing exists. Press [X] to reconnect.");
    else if (paired==TargetUnknown)
        status(CONSOLE_YELLOW,"Pairing status unknown. See classic-probe.log.");
    else
        status(CONSOLE_YELLOW,"Pairing unconfirmed. Press [R] to retry or [A] to scan.");
    return false;
}

static bool connect_target(bool hid_requested) {
    screen("2 / 3    Connect keyboard");
    printf("  Waiting for the keyboard to connect.\n");
    printf("  The key test starts as soon as the keyboard connects.\n\n");
    consoleUpdate(NULL);

    open_mc_events();
    if (hid_state()==TargetPresent) {
        record("Target HID link already active. Starting keyboard test.\n");
        return true;
    }
    if (!hid_requested) {
        if (!ensure_driver()) return false;
        record_target("OpenHidConnection target",driver_target);
        const Result rc=btdrvOpenHidConnection(driver_target);
        driver_result("btdrvOpenHidConnection",rc);
        if (R_FAILED(rc)) {
            status(CONSOLE_RED,"Connection failed (0x%08lX). Press [X] to retry.",(unsigned long)rc);
            return false;
        }
    }
    if (!manager_available&&!eventActive(&mc_hid_event)) {
        status(CONSOLE_YELLOW,"HID request accepted. Connection status unavailable.");
        return false;
    }

    const u64 deadline=armGetSystemTick()+armNsToTicks(15*NS_PER_SECOND);
    printf("  Waiting up to 15 seconds for the system to confirm.\n\n");
    printf(CONSOLE_CYAN "  [B] " CONSOLE_RESET "Stop waiting\n");
    consoleUpdate(NULL);
    TargetState state=TargetUnknown;
    while (running&&armGetSystemTick()<deadline) {
        if (input()&HidNpadButton_B || !running) {
            status(CONSOLE_YELLOW,"Stopped waiting for HID confirmation.");
            return false;
        }
        state=hid_state();
        if (state==TargetPresent) {
            record("Target HID link confirmed. Starting keyboard test.\n");
            return true;
        }
        svcSleepThread(200000000);
    }
    status(CONSOLE_YELLOW,state==TargetUnknown?
           "Connection status unknown. Press [X] to retry.":
           "Keyboard disconnected. [X] Reconnect, [R] Pair.");
    return false;
}

static void key_screen(bool confirmed,unsigned presses,const char *last) {
    screen("3 / 3    Test key presses");
    printf("  %s\n",
           confirmed?"Bluetooth reports the device is connected.":"Classic connection is unconfirmed.");
    printf("  TYPE ON THE KEYBOARD NOW\n");
    printf("  Press A, Shift, Space or Backspace\n");
    printf("  and release each key.\n\n");
    printf("  Key presses   %s%u" CONSOLE_RESET "\n",presses?CONSOLE_GREEN:CONSOLE_YELLOW,presses);
    printf("  Last input  %s\n\n",last);
    printf(CONSOLE_CYAN "  [B] " CONSOLE_RESET "Exit test\n");
    consoleUpdate(NULL);
}

static void test_system_keys(void) {
    static const char *const names[]={"A","Shift","Space","Backspace"};
    const TargetState state=hid_state();
    const bool confirmed=state==TargetPresent;
    record("System keyboard test: target_connected=%u status_known=%u\n",
           (unsigned)confirmed,(unsigned)(state!=TargetUnknown));
    unsigned presses=0;
    bool previous[4]={0};
    bool baseline=false;
    char last[48]="Waiting for test keys";
    key_screen(confirmed,presses,last);
    const u64 deadline=armGetSystemTick()+armNsToTicks(20*NS_PER_SECOND);
    while (running&&armGetSystemTick()<deadline) {
        if (input()&HidNpadButton_B || !running) break;
        HidKeyboardState sample;
        if (hidGetKeyboardStates(&sample,1)) {
            const bool keys[]={
                hidKeyboardStateGetKey(&sample,HidKeyboardKey_A),
                (sample.modifiers&HidKeyboardModifier_Shift)!=0,
                hidKeyboardStateGetKey(&sample,HidKeyboardKey_Space),
                hidKeyboardStateGetKey(&sample,HidKeyboardKey_Backspace),
            };
            bool redraw=false;
            for (size_t i=0;i<sizeof(keys)/sizeof(keys[0]);++i) {
                if (baseline&&keys[i]!=previous[i]) {
                    const char *edge=keys[i]?"pressed":"released";
                    if (keys[i]) ++presses;
                    record("SYSTEM KEY %s %s\n",names[i],edge);
                    snprintf(last,sizeof(last),"%s %s",names[i],edge);
                    redraw=true;
                }
                previous[i]=keys[i];
            }
            baseline=true;
            if (redraw) key_screen(confirmed,presses,last);
        }
        svcSleepThread(16000000);
    }
    if (!presses)
        status(CONSOLE_YELLOW,"The system received zero test keys.");
    else
        status(confirmed?CONSOLE_GREEN:CONSOLE_YELLOW,"%u key presses received. Connection %s.",
               presses,confirmed?"confirmed":"unconfirmed");
}

static void raw_key_screen(const K380TextInput *text,bool channel_open,unsigned reports,unsigned decoded,const char *last_report) {
    screen("3 / 3    Test direct K380 input");
    printf("  %s\n",channel_open?"HID channel connected.":"Waiting for the K380 HID channel.");
    printf("  QWERTZ. Arrow keys move the cursor. Delete erases right.\n\n");
    printf("  Bluetooth-Reports   %u    Decoded   %u    Key presses   %u\n\n",
           reports,decoded,k380TextPresses(text));
    char preview[K380_TEXT_PREVIEW_CAPACITY];
    const size_t cursor=k380TextConsolePreview(text,preview,sizeof(preview));
    printf(CONSOLE_GREEN "%.*s" CONSOLE_CYAN "|" CONSOLE_GREEN "%s" CONSOLE_RESET "\n\n",
           (int)cursor,preview,preview+cursor);
    printf("  Last key: %s\n",k380TextLastKey(text));
    printf("  HID usage  %s\n",k380TextLastCode(text));
    printf("  Last report  %s\n\n",last_report);
    printf(CONSOLE_CYAN "  [B] " CONSOLE_RESET "Exit test\n");
    consoleUpdate(NULL);
}

static void test_raw_keys(void) {
    Service service={0};
    Result rc=open_input_port(&service);
    if (R_FAILED(rc)) {
        result("Connect K380 input port",rc);
        status(CONSOLE_YELLOW,"K380 input service unavailable. Boot the configured emuMMC profile.");
        return;
    }
    u32 version=0;
    rc=serviceDispatchOut(&service,K380_INPUT_START_DIAGNOSTIC,version);
    if (R_FAILED(rc)) rc=serviceDispatchOut(&service,K380_INPUT_START_EXTENDED,version);
    if (R_FAILED(rc)) rc=serviceDispatchOut(&service,K380_INPUT_START,version);
    if (R_FAILED(rc)||version<K380_INPUT_VERSION||version>K380_INPUT_DIAGNOSTIC_VERSION) {
        result("Start K380 input session",rc);
        serviceClose(&service);
        status(CONSOLE_RED,"Could not start K380 input. Check the app and HCI module versions.");
        return;
    }

    K380TextInput *text=k380TextCreate();
    if (!text) {
        serviceClose(&service);
        status(CONSOLE_RED,"Could not start the key test.");
        return;
    }
    record("Raw K380 input test: service_version=%u\n",(unsigned)version);
    bool channel_open=false;
    unsigned reports=0, decoded=0, dropped=0;
    unsigned keyboard_reports=0, consumer_reports=0, system_reports=0, status_reports=0;
    unsigned unknown_reports=0;
    char last_report[80]="Waiting for HID reports";
    raw_key_screen(text,channel_open,reports,decoded,last_report);
    const u64 deadline=armGetSystemTick()+armNsToTicks(20*NS_PER_SECOND);
    while (running&&armGetSystemTick()<deadline) {
        if ((input()&HidNpadButton_B)||!running||appletGetFocusState()!=AppletFocusState_InFocus) break;
        bool redraw=false;
        for (unsigned i=0;i<32;++i) {
            K380InputFrame frame={0};
            rc=serviceDispatchOut(&service,K380_INPUT_READ,frame);
            if (R_FAILED(rc)) break;
            if (channel_open!=(frame.channel_open!=0)) {
                channel_open=frame.channel_open!=0;
                redraw=true;
            }
            if (frame.dropped) {
                dropped+=frame.dropped;
                k380TextReleaseKeys(text);
            }
            if (frame.kind==K380_INPUT_EMPTY) break;
            if (frame.kind==K380_INPUT_RESET) k380TextReleaseKeys(text);
            if (frame.kind==K380_INPUT_REPORT) {
                ++reports;
                const size_t size=version>=K380_INPUT_EXTENDED_VERSION?frame.report_size:K380_KEYBOARD_REPORT_SIZE;
                const bool valid=size<=sizeof(frame.report)&&k380TextReport(text,frame.report,size);
                snprintf(last_report,sizeof(last_report),"ID 0x%02X  %zu bytes%s",(unsigned)frame.report[0],size,
                         valid?"":"  Unknown format");
                if (valid) {
                    ++decoded;
                    switch (frame.report[0]) {
                        case K380_KEYBOARD_REPORT_ID: ++keyboard_reports; break;
                        case K380_CONSUMER_REPORT_ID: ++consumer_reports; break;
                        case K380_SYSTEM_REPORT_ID: ++system_reports; break;
                        case K380_DEVICE_STATUS_REPORT_ID: ++status_reports; break;
                    }
                }
                redraw=true;
            } else if (frame.kind==K380_INPUT_UNKNOWN_REPORT&&frame.report_size==3) {
                ++reports;
                ++unknown_reports;
                const unsigned size=(unsigned)frame.report[1]|((unsigned)frame.report[2]<<8);
                snprintf(last_report,sizeof(last_report),"ID 0x%02X  %u bytes  Unknown format",(unsigned)frame.report[0],size);
                redraw=true;
            }
        }
        if (R_FAILED(rc)) break;
        if (redraw) raw_key_screen(text,channel_open,reports,decoded,last_report);
        svcSleepThread(16000000);
    }
    serviceClose(&service);
    const unsigned presses=k380TextPresses(text);
    k380TextDestroy(text);
    if (R_FAILED(rc)) result("Read K380 input session",rc);
    record("Raw K380 test result: reports=%u decoded=%u presses=%u dropped=%u channel_open=%u\n",
           reports,decoded,presses,dropped,(unsigned)channel_open);
    record("Raw K380 report groups: keyboard=%u consumer=%u system=%u device_status=%u unknown=%u\n",
           keyboard_reports,consumer_reports,system_reports,status_reports,unknown_reports);
    if (R_FAILED(rc))
        status(CONSOLE_YELLOW,"K380 input interrupted after %u key presses.",presses);
    else if (reports&&!decoded)
        status(CONSOLE_YELLOW,"Received %u HID reports with an unsupported key format.",reports);
    else
        status(presses?CONSOLE_GREEN:CONSOLE_YELLOW,"Direct K380 input received %u key presses from %u reports.",presses,reports);
}

static void test_keys(void) {
    if (k380_configured&&matches_target(k380_address)) test_raw_keys();
    else test_system_keys();
}

static bool hci_available(void) {
    Service service={0};
    if (R_FAILED(open_input_port(&service))) return false;
    serviceClose(&service);
    return true;
}

static const char *setup_state(const KtSetupPlan *plan,const char *error,bool hci_running) {
    if (error) return "Check setup";
    if (!k380_configured||plan->boot_changes) return "Action needed";
    if (setup_reboot_pending||!hci_running) return "Installed - restart your console";
    return "Installed and running";
}

static void edit_keyboard_address(void) {
    SwkbdConfig keyboard;
    const Result created=swkbdCreate(&keyboard,0);
    if (R_FAILED(created)) {
        status(CONSOLE_RED,"Could not open the on-screen keyboard.");
        return;
    }
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetHeaderText(&keyboard,"Logitech K380 Bluetooth address");
    swkbdConfigSetGuideText(&keyboard,"Enter 12 hexadecimal digits, with or without colons");
    swkbdConfigSetOkButtonText(&keyboard,"Save");
    swkbdConfigSetStringLenMin(&keyboard,12);
    swkbdConfigSetStringLenMax(&keyboard,17);
    char initial[18];
    if (k380_configured) {
        address_text(initial,k380_address);
        swkbdConfigSetInitialText(&keyboard,initial);
    }
    char text[64]={0};
    const Result entered=swkbdShow(&keyboard,text,sizeof(text));
    swkbdClose(&keyboard);
    if (R_FAILED(entered)) return;
    const uint64_t address=k380_parse_address(text,strlen(text));
    if (!address) {
        status(CONSOLE_YELLOW,"Enter the six-byte Bluetooth address of your K380.");
    } else if (k380_configured&&address==k380_parse_address(initial,strlen(initial))) {
        status(CONSOLE_GREEN,"The keyboard address is already saved.");
    } else if (ktSetupSaveAddress(address)) {
        load_keyboard_address();
        setup_reboot_pending=true;
        status(CONSOLE_GREEN,"Address saved.");
    } else {
        status(CONSOLE_RED,"Could not save the keyboard address to the SD card.");
    }
}

static void first_run_setup(void) {
    bool redraw=true;
    KtSetupPlan plan;
    const char *error=NULL;
    while (running) {
        if (redraw) {
            error=ktSetupPlan(&plan);
            const bool hci_running=hci_available();
            const bool installed=!error&&k380_configured&&!plan.boot_changes;
            const bool needs_restart=installed&&(setup_reboot_pending||!hci_running);
            const char *state=setup_state(&plan,error,hci_running);
            record("Setup status: %s (address=%u, hci_running=%u, SD_changes=%u)\n",state,
                   (unsigned)k380_configured,(unsigned)hci_running,(unsigned)plan.boot_changes);
            screen("KeyboardTaco setup");
            if (status_text[0]) printf("  %s%s" CONSOLE_RESET "\n\n",status_color,status_text);
            printf("  %sSetup: %s" CONSOLE_RESET "\n",installed&&!needs_restart?CONSOLE_GREEN:CONSOLE_YELLOW,state);
            printf("  Keyboard address: %s\n",k380_configured?"saved":"required");
            printf("  HCI input service: %s\n",hci_running?"running":"inactive");
            if (error) printf("  %s\n",error);
            else {
                printf("  Hekate profile: %s\n",plan.profile.name);
                printf("  MissionControl 0.16.2: %s\n",plan.install_missioncontrol?"ready to install":"installed");
                if (needs_restart) printf("  If Hekate appears, select the profile above.\n");
                else if (installed) printf("  No restart needed.\n");
            }
            printf("\n  [Y] Enter or change the keyboard address\n");
            if (!error&&plan.boot_changes&&k380_configured)
                printf("  [A] Install setup files\n");
            printf("  [B] Return to main menu  [+] Exit\n");
            consoleUpdate(NULL);
            redraw=false;
        }
        const u64 buttons=input();
        if ((buttons&HidNpadButton_B)||!running) break;
        if (buttons&HidNpadButton_Y) {
            edit_keyboard_address();
            redraw=true;
        } else if ((buttons&HidNpadButton_A)&&!error&&plan.boot_changes&&k380_configured) {
            const char *install_error=ktSetupInstall(&plan);
            if (install_error) status(CONSOLE_RED,"%s",install_error);
            else {
                setup_reboot_pending=true;
                status(CONSOLE_GREEN,"Setup files saved.");
            }
            redraw=true;
        }
        svcSleepThread(16000000);
    }
}

static void menu(void) {
    KtSetupPlan plan;
    const char *setup_error=ktSetupPlan(&plan);
    const bool hci_running=hci_available();
    screen("Pair and test a Bluetooth keyboard");
    if (status_text[0]) printf("  %s%s" CONSOLE_RESET "\n\n",status_color,status_text);
    if (!k380_configured)
        printf("  Press [L], then [Y], to enter the keyboard address.\n\n");
    printf(CONSOLE_CYAN "  [L] " CONSOLE_RESET "Setup: %s\n\n",setup_state(&plan,setup_error,hci_running));
    if (hosversionAtLeast(13,0,0)) {
        printf("  To pair, hold a free Pair Button until its LED flashes fast.\n");
        printf(CONSOLE_CYAN "  [A] " CONSOLE_RESET "Scan for and select a Bluetooth device\n");
        printf(CONSOLE_CYAN "  [R] " CONSOLE_RESET "Pair selected keyboard\n");
        printf(CONSOLE_CYAN "  [X] " CONSOLE_RESET "Reconnect paired keyboard\n");
    } else {
        printf("  Classic scanning and pairing require firmware 13.0.0 or later.\n");
    }
    printf(CONSOLE_CYAN "  [Y] " CONSOLE_RESET "Open the key test\n");
    printf(CONSOLE_CYAN "  [+] " CONSOLE_RESET "Exit\n\n");
    printf("  Log: %s\n",logfile?"classic-probe.log":"Could not open log file.");
    consoleUpdate(NULL);
}

int main(void) {
    consoleInit(NULL);
    padConfigureInput(1,HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeKeyboard();
    mkdir(DIRECTORY,0777);
    load_keyboard_address();
    logfile=fopen(DIRECTORY "/classic-probe.log","a");
    record("\n=== KeyboardTaco Classic " VERSION " ===\n");
    record("K380 address configured: %u\n",(unsigned)k380_configured);
    const u32 firmware=hosversionGet();
    record("Horizon %u.%u.%u\n",HOSVER_MAJOR(firmware),HOSVER_MINOR(firmware),HOSVER_MICRO(firmware));

    if (hosversionAtLeast(13,0,0)) {
        const Result manager_rc=btmInitialize();
        manager_available=R_SUCCEEDED(manager_rc);
        result("btmInitialize",manager_rc);
        if (manager_available)
            record("BTM pointer buffer=%u connected entry=%zu paired entry=%zu\n",
                   (unsigned)btmGetServiceSession()->pointer_buffer_size,
                   sizeof(BtmConnectedDeviceV13),sizeof(BtmDeviceInfoV13));
        if (ensure_driver()) {
            bool enabled=false;
            const Result enabled_rc=btdrvIsBluetoothEnabled(&enabled);
            driver_result("btdrvIsBluetoothEnabled",enabled_rc);
            if (R_SUCCEEDED(enabled_rc)&&!enabled)
                status(CONSOLE_YELLOW,"Bluetooth is off. Enable it in System Settings.");
        }
    } else status(CONSOLE_YELLOW,"Classic diagnostics require firmware 13.0.0 or later.");

    if (firmware==MAKEHOSVERSION(21,1,0)&&(!k380_configured||!hci_available()))
        first_run_setup();
    if (running) menu();
    while (running) {
        const u64 buttons=input();
        if (!running) break;
        if (buttons&HidNpadButton_L) {
            first_run_setup();
        } else if (setup_reboot_pending&&(buttons&(HidNpadButton_R|HidNpadButton_X|HidNpadButton_Y))) {
            status(CONSOLE_YELLOW,"Restart your console to apply the setup changes.");
        } else if (hosversionAtLeast(13,0,0)&&(buttons&HidNpadButton_A)) {
            if (ensure_driver()) inquiry();
        } else if (hosversionAtLeast(13,0,0)&&(buttons&HidNpadButton_R)) {
            bool hid_requested=false;
            if (!target_selected) status(CONSOLE_YELLOW,"Set the keyboard address or use [A] to select a device.");
            const bool paired=target_selected&&ensure_driver()&&pair_target(&hid_requested);
            if (paired&&running&&connect_target(hid_requested)&&running)
                test_keys();
        } else if (hosversionAtLeast(13,0,0)&&(buttons&HidNpadButton_X)) {
            if (!target_selected) status(CONSOLE_YELLOW,"Set the keyboard address or use [A] to select a device.");
            if (target_selected&&ensure_driver()&&connect_target(false)&&running) test_keys();
        }
        else if (buttons&HidNpadButton_Y) test_keys();
        else {
            svcSleepThread(16000000);
            continue;
        }
        if (running) menu();
    }
    close_driver();
    if (manager_available) btmExit();
    if (logfile) fclose(logfile);
    consoleExit(NULL);
    return 0;
}
