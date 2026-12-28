#include <switch.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define DIRECTORY "sdmc:/switch/KeyboardTaco"
#define VERSION "0.2.6"
#define NS_PER_SECOND 1000000000ULL

static BtdrvAddress target={{0xf4,0x73,0x35,0x65,0xa9,0xc2}};
static BtdrvAddress driver_target={{0xf4,0x73,0x35,0x65,0xa9,0xc2}};
static char target_name[64]="Logitech K380 (Vorgabe)";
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
    record("Ergebnis: %s\n",status_text);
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
        status(CONSOLE_RED,"Bluetooth-Treibersitzung konnte nicht geoeffnet werden (0x%08lX).",(unsigned long)rc);
    return driver_available;
}

static void address_text(char text[18],BtdrvAddress address) {
    const u8 *b=address.address;
    snprintf(text,18,"%02X:%02X:%02X:%02X:%02X:%02X",
             (unsigned)b[0],(unsigned)b[1],(unsigned)b[2],
             (unsigned)b[3],(unsigned)b[4],(unsigned)b[5]);
}

static void screen(const char *title) {
    char address[18];
    address_text(address,driver_target);
    printf(CONSOLE_RESET);
    consoleClear();
    printf(CONSOLE_CYAN
           "  KeyboardTaco Classic                         v" VERSION "\n"
           "  ---------------------------------------------------\n\n"
           CONSOLE_WHITE "  %s\n" CONSOLE_RESET
           "  Ziel   %.45s   %s\n\n",title,target_name,address);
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

static bool matches_target(BtdrvAddress address) {
    BtdrvAddress reverse;
    for (size_t i=0;i<sizeof(reverse.address);++i)
        reverse.address[i]=target.address[sizeof(reverse.address)-1-i];
    return !memcmp(address.address,target.address,sizeof(address.address))||
           !memcmp(address.address,reverse.address,sizeof(address.address));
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

enum { MaxScanDevices=32, ScanPageSize=8 };

typedef struct {
    BtdrvAddress address;
    char name[64];
    unsigned priority;
} ScanDevice;

static bool name_contains(const char *name,const char *keyword) {
    const size_t length=strlen(keyword);
    for (;*name;++name)
        if (!strncasecmp(name,keyword,length)) return true;
    return false;
}

static void collect_device(ScanDevice devices[],size_t *count,const BtdrvEventInfo *event) {
    const BtdrvAddress empty={0};
    ScanDevice candidate={ .address=event->inquiry_device.v12.addr };
    if (!memcmp(candidate.address.address,empty.address,sizeof(empty.address))) return;
    const char *name=event->inquiry_device.v12.name;
    for (size_t i=0;i<sizeof(candidate.name)-1&&name[i];++i) {
        const unsigned char c=(unsigned char)name[i];
        candidate.name[i]=c>=32&&c<=126?(char)c:'?';
    }
    if (name_contains(candidate.name,"K380")) candidate.priority=2;
    else if (name_contains(candidate.name,"Keyboard")) candidate.priority=1;

    size_t lowest=0;
    for (size_t i=0;i<*count;++i) {
        if (!memcmp(candidate.address.address,devices[i].address.address,sizeof(candidate.address.address))) {
            if (candidate.priority>devices[i].priority||(!devices[i].name[0]&&candidate.name[0]))
                devices[i]=candidate;
            return;
        }
        if (devices[i].priority<devices[lowest].priority) lowest=i;
    }
    if (*count<MaxScanDevices) devices[(*count)++]=candidate;
    else if (candidate.priority>devices[lowest].priority) devices[lowest]=candidate;
}

static int compare_devices(const void *left,const void *right) {
    const ScanDevice *a=left;
    const ScanDevice *b=right;
    if (a->priority!=b->priority) return a->priority>b->priority?-1:1;
    const int by_name=strcasecmp(a->name,b->name);
    if (by_name) return by_name;
    return memcmp(a->address.address,b->address.address,sizeof(a->address.address));
}

static void choose_device(ScanDevice devices[],size_t count,bool target_seen) {
    qsort(devices,count,sizeof(devices[0]),compare_devices);
    size_t selected=0;
    bool redraw=true;
    while (running) {
        if (redraw) {
            screen("Bluetooth-Geraet auswaehlen");
            printf("  K380 und Keyboard zuerst. Pruefe Name und Adresse.\n");
            if (!target_seen)
                printf("  Ziel fehlt in der Liste. Mit [B] zurueck, dann [R] direkt koppeln.\n");
            printf("  [Steuerkreuz hoch/runter] Auswaehlen  [A] Uebernehmen  [B] Zurueck\n\n");
            const size_t first=selected/ScanPageSize*ScanPageSize;
            for (size_t i=first;i<count&&i<first+ScanPageSize;++i) {
                char address[18];
                address_text(address,devices[i].address);
                printf("%s  %c %-40.40s %s" CONSOLE_RESET "\n",
                       i==selected?CONSOLE_CYAN:CONSOLE_RESET,
                       i==selected?'>':' ',
                       devices[i].name[0]?devices[i].name:"(Name unbekannt)",address);
            }
            printf("\n  %zu von %zu Geraeten\n",selected+1,count);
            consoleUpdate(NULL);
            redraw=false;
        }
        const u64 buttons=input();
        if ((buttons&HidNpadButton_B)||!running) break;
        if (buttons&HidNpadButton_A) {
            driver_target=target=devices[selected].address;
            snprintf(target_name,sizeof(target_name),"%s",
                     devices[selected].name[0]?devices[selected].name:"Name unbekannt");
            mc_hid_connected=false;
            record_target("Selected Bluetooth target",driver_target);
            status(CONSOLE_GREEN,"Geraet ausgewaehlt. [R] startet die Kopplung.");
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
    status(CONSOLE_YELLOW,"Auswahl beendet. Ziel bleibt %s.",target_name);
}

static void inquiry(void) {
    open_mc_events();
    if (!ensure_driver()) return;
    const bool mc_ready=eventActive(&mc_core_event);
    if (mc_ready) (void)eventWait(&mc_core_event,0);
    screen("Bluetooth-Geraete suchen");
    printf("  An der K380 Easy-Switch 3 halten, bis die LED schnell blinkt.\n\n");
    printf(CONSOLE_CYAN "  [B] " CONSOLE_RESET "Suche beenden und Treffer anzeigen\n");
    consoleUpdate(NULL);

    // UINT32_MAX tells libnx to request the driver's default service set.
    const Result start=btdrvStartInquiry(UINT32_MAX,10*NS_PER_SECOND);
    driver_result("btdrvStartInquiry",start);
    if (R_FAILED(start)) {
        status(CONSOLE_RED,"Classic-Suche nicht gestartet (0x%08lX).",(unsigned long)start);
        return;
    }

    const u64 deadline=armGetSystemTick()+armNsToTicks(10*NS_PER_SECOND);
    ScanDevice devices[MaxScanDevices];
    size_t count=0;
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
            if (type==BtdrvEventType_InquiryDevice) collect_device(devices,&count,&event);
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
    if (running&&count) choose_device(devices,count,target_seen);
    else if (!driver_available)
        status(CONSOLE_YELLOW,"Treibersitzung waehrend der Suche geschlossen. [A] sucht erneut.");
    else status(CONSOLE_YELLOW,"Keine Treffer bei der Classic-Suche. [A] sucht erneut.");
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
    screen("1 / 3    Tastatur koppeln");
    switch (notice.prompt) {
        case PairingNumber:
            printf(CONSOLE_GREEN "  Kopplungscode   %06ld\n\n" CONSOLE_RESET,(long)notice.number);
            printf("  Diese Zahl auf der Tastatur eingeben und Enter druecken.\n");
            break;
        case PairingConfirmation:
            if (confirmation_sent) {
                printf("  Bestaetigung gesendet. Die App prueft die Verbindung.\n");
            } else {
                printf("  Das System wartet auf eine Bestaetigung am Controller.\n");
                printf(CONSOLE_CYAN "  [A] " CONSOLE_RESET "Kopplung mit dem Zielgeraet bestaetigen\n");
            }
            break;
        case PairingLegacyPin:
            printf(CONSOLE_GREEN "  Klassische PIN   0000\n\n" CONSOLE_RESET);
            printf("  MissionControl hat die Standard-PIN gesendet.\n");
            printf("  Bei PIN-Eingabe 0000 auf der Tastatur tippen und Enter druecken.\n");
            break;
        case PairingUnknown:
            printf("  Die Tastatur hat eine Kopplungsmeldung ohne lesbaren Code geliefert.\n");
            break;
        case PairingNone:
            printf("  Die Tastatur muss im Kopplungsmodus sein.\n");
            if (!event_channel_ready)
                printf("  Fuer die Codeanzeige ist MissionControl 0.16.2 erforderlich.\n");
            break;
    }
    printf("\n  Sobald die Tastatur verbunden ist, startet der Tastentest.\n");
    printf(CONSOLE_CYAN "\n  [B] " CONSOLE_RESET "Kopplung abbrechen\n");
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
            status(CONSOLE_RED,"Treibersitzung bei Kopplungsanfrage geschlossen. Ergebnis unbekannt.");
        else status(CONSOLE_RED,"Kopplungsanfrage fehlgeschlagen (0x%08lX).",(unsigned long)rc);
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
        status(CONSOLE_YELLOW,"Treibersitzung bei Bestaetigung geschlossen. Kopplungsstatus unbekannt.");
        return false;
    }
    if (ensure_driver()) driver_result("btdrvCancelBond",btdrvCancelBond(address));
    if (R_FAILED(confirmation_rc)) {
        status(CONSOLE_RED,"Kopplungsbestaetigung fehlgeschlagen (0x%08lX).",(unsigned long)confirmation_rc);
        return false;
    }
    if (cancelled||!running) status(CONSOLE_YELLOW,"Kopplungsversuch abgebrochen.");
    else if (paired==TargetPresent)
        status(CONSOLE_YELLOW,"Vorhandener Eintrag. Neue Kopplung nicht bestaetigt. [X] verbindet direkt.");
    else if (paired==TargetUnknown)
        status(CONSOLE_YELLOW,"Kopplungsstatus unbekannt. Details stehen in classic-probe.log.");
    else
        status(CONSOLE_YELLOW,"Kopplung nicht bestaetigt. [R] versucht es erneut. [A] sucht ein anderes Ziel.");
    return false;
}

static bool connect_target(bool hid_requested) {
    screen("2 / 3    Tastatur verbinden");
    printf("  Warte auf die Verbindung zur Tastatur.\n");
    printf("  Der Tastentest startet, sobald die Verbindung steht.\n\n");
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
            status(CONSOLE_RED,"Tastaturverbindung fehlgeschlagen (0x%08lX). [X] erneut versuchen.",(unsigned long)rc);
            return false;
        }
    }
    if (!manager_available&&!eventActive(&mc_hid_event)) {
        status(CONSOLE_YELLOW,"HID-Anfrage akzeptiert. Verbindungsstatus nicht lesbar.");
        return false;
    }

    const u64 deadline=armGetSystemTick()+armNsToTicks(15*NS_PER_SECOND);
    printf("  Warte bis zu 15 s auf die Bestaetigung vom System.\n\n");
    printf(CONSOLE_CYAN "  [B] " CONSOLE_RESET "Warten beenden\n");
    consoleUpdate(NULL);
    TargetState state=TargetUnknown;
    while (running&&armGetSystemTick()<deadline) {
        if (input()&HidNpadButton_B || !running) {
            status(CONSOLE_YELLOW,"Warten beendet. Kein HID-Link bestaetigt.");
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
           "Verbindungsstatus unbekannt. [X] versucht die Verbindung erneut.":
           "Tastatur nicht verbunden. [X] erneut versuchen oder mit [R] koppeln.");
    return false;
}

static void key_screen(bool confirmed,unsigned presses,const char *last) {
    screen("3 / 3    Tastendruecke testen");
    printf("  %s\n",
           confirmed?"Zielgeraet laut Bluetooth-System verbunden.":"Classic-Verbindung zum Zielgeraet nicht bestaetigt.");
    printf("  JETZT AUF DER TASTATUR TIPPEN\n");
    printf("  A, Umschalt, Leertaste oder Ruecktaste druecken\n");
    printf("  und jede Taste wieder loslassen.\n\n");
    printf("  Tastendruecke   %s%u" CONSOLE_RESET "\n",presses?CONSOLE_GREEN:CONSOLE_YELLOW,presses);
    printf("  Letzte Eingabe  %s\n\n",last);
    printf(CONSOLE_CYAN "  [B] " CONSOLE_RESET "Test beenden\n");
    consoleUpdate(NULL);
}

static void test_keys(void) {
    static const char *const names[]={"A","Umschalt","Leertaste","Ruecktaste"};
    const TargetState state=hid_state();
    const bool confirmed=state==TargetPresent;
    record("System keyboard test: target_connected=%u status_known=%u\n",
           (unsigned)confirmed,(unsigned)(state!=TargetUnknown));
    unsigned presses=0;
    bool previous[4]={0};
    bool baseline=false;
    char last[48]="Warte auf Testtasten";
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
                    const char *edge=keys[i]?"gedrueckt":"losgelassen";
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
        status(CONSOLE_YELLOW,"0 Testtasten vom System empfangen.");
    else
        status(confirmed?CONSOLE_GREEN:CONSOLE_YELLOW,"%u Testtasten empfangen. Verbindung zum Ziel %s.",
               presses,confirmed?"bestaetigt":"nicht bestaetigt");
}

static void menu(void) {
    screen("Bluetooth-Tastatur koppeln und testen");
    if (status_text[0]) printf("  %s%s" CONSOLE_RESET "\n\n",status_color,status_text);
    if (hosversionAtLeast(13,0,0)) {
        printf("  Bei der K380 Easy-Switch 3 halten, bis die LED blinkt.\n");
        printf(CONSOLE_CYAN "  [A] " CONSOLE_RESET "Bluetooth-Geraete suchen und auswaehlen\n");
        printf(CONSOLE_CYAN "  [R] " CONSOLE_RESET "Angezeigtes Ziel direkt koppeln (auch ohne Suche)\n");
        printf(CONSOLE_CYAN "  [X] " CONSOLE_RESET "Bereits gekoppelte Tastatur verbinden und testen\n");
    } else {
        printf("  Classic-Suche, Kopplung und HID-Link ab Firmware 13.0.0.\n");
    }
    printf(CONSOLE_CYAN "  [Y] " CONSOLE_RESET "Tastentest separat starten\n");
    printf(CONSOLE_CYAN "  [+] " CONSOLE_RESET "Beenden\n\n");
    printf("  Log: %s\n",logfile?"classic-probe.log":"Datei konnte nicht geoeffnet werden.");
    consoleUpdate(NULL);
}

int main(void) {
    consoleInit(NULL);
    padConfigureInput(1,HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeKeyboard();
    mkdir(DIRECTORY,0777);
    logfile=fopen(DIRECTORY "/classic-probe.log","a");
    record("\n=== KeyboardTaco Classic " VERSION " ===\n");
    record_target("Initial Bluetooth target",driver_target);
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
                status(CONSOLE_YELLOW,"Bluetooth ist aus. Schalte es in den Systemeinstellungen ein.");
        }
    } else status(CONSOLE_YELLOW,"Classic-Diagnose benoetigt Firmware 13.0.0 oder neuer.");

    menu();
    while (running) {
        const u64 buttons=input();
        if (!running) break;
        if (hosversionAtLeast(13,0,0)&&(buttons&HidNpadButton_A)) {
            if (ensure_driver()) inquiry();
        } else if (hosversionAtLeast(13,0,0)&&(buttons&HidNpadButton_R)) {
            bool hid_requested=false;
            const bool paired=ensure_driver()&&pair_target(&hid_requested);
            if (paired&&running&&connect_target(hid_requested)&&running)
                test_keys();
        } else if (hosversionAtLeast(13,0,0)&&(buttons&HidNpadButton_X)) {
            if (ensure_driver()&&connect_target(false)&&running) test_keys();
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
