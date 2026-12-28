// Diagnostic for the native application-facing BLE services, not btdrv
// driver initialization or a system-wide HID/Controller MITM.
#include <switch.h>
#include <switch/runtime/btdev.h>
#include <switch/services/bt.h>
#include <switch/services/btmu.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <ctype.h>

#define DIR "sdmc:/switch/KeyboardTaco"
#define ADDRESS_FILE DIR "/address.txt"
#define PROBE_VERSION "0.3.2"
#define MAX_DEVICES 24
#define INVALID_CONNECTION_HANDLE UINT32_MAX

static FILE *logfile;
static PadState pad;
static BtdrvAddress devices[MAX_DEVICES];
static size_t device_count, selected;
static bool running = true;
static bool pending_timeout = false;
static bool notification_cancelled = false;
static bool hid_found;
static bool capture_attempted;
static unsigned notification_count;
static const char *result_color=CONSOLE_WHITE;
static char last_result[128];
static BtdevGattService services[100];
static BtdevGattCharacteristic chars[100];
static BtdevGattDescriptor descs[100];

static void line(const char *fmt, ...) {
    if (!logfile) return;
    va_list args;
    va_start(args,fmt);
    vfprintf(logfile,fmt,args);
    va_end(args);
    fflush(logfile);
}
static void rc_line(const char *name,Result rc) {
    line("%s: 0x%08lX\n",name,(unsigned long)rc);
}
static void screen(const char *title) {
    printf(CONSOLE_RESET);
    consoleClear();
    printf(CONSOLE_CYAN
           "  KeyboardTaco                                      v" PROBE_VERSION "\n"
           "  --------------------------------------------------------\n"
           CONSOLE_RESET "\n");
    printf(CONSOLE_WHITE "  %s\n\n" CONSOLE_RESET,title);
}
static void action(const char *button,const char *label) {
    char key[5];
    snprintf(key,sizeof(key),"[%s]",button);
    printf(CONSOLE_CYAN "  %-4s  " CONSOLE_RESET "%s\n",key,label);
}
static void status(const char *color,const char *fmt, ...) {
    result_color=color;
    va_list args;
    va_start(args,fmt);
    vsnprintf(last_result,sizeof(last_result),fmt,args);
    va_end(args);
}
static void address_text(char text[18],BtdrvAddress address) {
    const u8 *bytes=address.address;
    snprintf(text,18,"%02X:%02X:%02X:%02X:%02X:%02X",
             (unsigned)bytes[0],(unsigned)bytes[1],(unsigned)bytes[2],
             (unsigned)bytes[3],(unsigned)bytes[4],(unsigned)bytes[5]);
}
static void addr_line(const char *prefix,BtdrvAddress a) {
    char text[18];
    address_text(text,a);
    line("%s%s\n",prefix,text);
}
static bool same_addr(BtdrvAddress a,BtdrvAddress b) {
    return memcmp(a.address,b.address,6)==0;
}
// The smart-device filter copies the full 128-bit UUID; sending only 2
// bytes as in v0.1 was insufficient. Start with little-endian Bluetooth
// Base UUID, offer the reverse order as a diagnostic only.
static BtdrvGattAttributeUuid uuid128(u16 id,bool reversed) {
    BtdrvGattAttributeUuid u={0};
    const u8 le[16]={0xfb,0x34,0x9b,0x5f,0x80,0x00,0x00,0x80,
                     0x00,0x10,0x00,0x00,(u8)id,(u8)(id>>8),0,0};
    u.size=16;
    for (size_t i=0;i<16;++i) u.uuid[i]=le[reversed?15-i:i];
    return u;
}
static bool uuid_is(BtdrvGattAttributeUuid u,u16 id) {
    if (u.size==2) return u.uuid[0]==(u8)id && u.uuid[1]==(u8)(id>>8);
    if (u.size!=16) return false;
    BtdrvGattAttributeUuid le=uuid128(id,false), be=uuid128(id,true);
    return !memcmp(u.uuid,le.uuid,16)||!memcmp(u.uuid,be.uuid,16);
}
static void uuid_line(const char *name,BtdrvGattAttributeUuid u) {
    line("%s UUID bytes(size %lu):",name,(unsigned long)u.size);
    for (size_t i=0;i<u.size && i<16;++i) line(" %02X",(unsigned)u.uuid[i]);
    line("\n");
}
static u64 poll_pad(void) {
    if (!appletMainLoop()) { running=false; return 0; }
    padUpdate(&pad);
    u64 down=padGetButtonsDown(&pad);
    if (down&HidNpadButton_Plus) running=false;
    consoleUpdate(NULL);
    return down;
}
static bool add_device(BtdrvAddress addr) {
    for (size_t i=0;i<device_count;++i)
        if (same_addr(devices[i],addr)) return false;
    if (device_count==MAX_DEVICES) return false;
    devices[device_count++]=addr;
    line("Candidate %lu: ",(unsigned long)device_count);
    addr_line("",addr);
    return true;
}
static void show_selected(void) {
    if (!device_count) { printf("  Kein Geraet ausgewaehlt\n"); return; }
    char text[18];
    address_text(text,devices[selected]);
    printf("  Ziel   " CONSOLE_WHITE "%s" CONSOLE_RESET,text);
    if (device_count>1)
        printf("   (%lu von %lu)",(unsigned long)(selected+1),(unsigned long)device_count);
    printf("\n");
}
static void scan_progress(unsigned seconds) {
    screen("1 / 3    Geraet suchen");
    printf("  Die Easy-Switch-LED der Tastatur muss schnell blinken.\n\n");
    printf("  Noch %u s    |    Gefunden: %lu\n\n",seconds,(unsigned long)device_count);
    action("B","Suche abbrechen");
    consoleUpdate(NULL);
}
static void scan(bool reversed) {
    BtdrvGattAttributeUuid hid=uuid128(0x1812,reversed);
    line("Scanning HID 00001812-0000-1000-8000-00805f9b34fb (%s bytes)\n",
         reversed?"reversed":"little endian");
    Event scan_event={0};
    Result event_rc=btdevAcquireBleScanEvent(&scan_event);
    rc_line("Acquire scan event",event_rc);
    Result rc=btdevStartBleScanSmartDevice(&hid);
    rc_line("Start scan",rc);
    if (R_FAILED(rc)) {
        if (R_SUCCEEDED(event_rc)) eventClose(&scan_event);
        status(CONSOLE_RED,"Suche nicht gestartet (0x%08lX).",(unsigned long)rc);
        return;
    }
    device_count=selected=0;
    bool cancelled=false;
    for (unsigned tick=0;tick<60 && running;++tick) {
        if (tick%4==0) scan_progress(15-tick/4);
        if (poll_pad()&HidNpadButton_B || !running) {
            cancelled=true;
            break;
        }
        // The asynchronous event is acquired when available. Poll results
        // too, since some firmware may signal only changes.
        if (R_SUCCEEDED(event_rc)) (void)eventWait(&scan_event,0);
        BtdrvBleScanResult found[10]={0};
        u8 total=0;
        rc=btmuGetBleScanResultsForSmartDevice(found,10,&total);
        if (R_FAILED(rc)) { rc_line("Get scan result",rc); break; }
        for (size_t i=0;i<total && i<10;++i) (void)add_device(found[i].addr);
        svcSleepThread(250000000LL);
    }
    rc_line("Stop scan",btdevStopBleScanSmartDevice());
    if (R_SUCCEEDED(event_rc)) eventClose(&scan_event);
    line("Candidates: %lu (no name guaranteed)\n",(unsigned long)device_count);
    if (R_FAILED(rc))
        status(CONSOLE_RED,"Suche fehlgeschlagen (0x%08lX).",(unsigned long)rc);
    else if (cancelled)
        status(CONSOLE_YELLOW,"Suche beendet. %lu Geraet(e) gefunden.",(unsigned long)device_count);
    else if (!device_count)
        status(CONSOLE_YELLOW,"0 Geraete gefunden. [ZL] Adresse laden oder [Y] eingeben.");
    else
        status(CONSOLE_GREEN,"%lu Geraet(e) gefunden.",(unsigned long)device_count);
}
static int hexval(char c) {
    if (c>='0'&&c<='9') return c-'0';
    if (c>='a'&&c<='f') return c-'a'+10;
    if (c>='A'&&c<='F') return c-'A'+10;
    return -1;
}
static bool parse_address(const char *start,BtdrvAddress *address) {
    while (*start&&isspace((unsigned char)*start)) ++start;
    size_t n=strlen(start);
    while (n&&isspace((unsigned char)start[n-1])) --n;
    if (n!=12&&n!=17) return false;
    const size_t stride=n==12?2:3;
    const char separator=stride==3?start[2]:'\0';
    if (stride==3&&separator!=':'&&separator!='-') return false;
    for (size_t i=0;i<6;++i) {
        int a=hexval(start[i*stride]),b=hexval(start[i*stride+1]);
        if (a<0||b<0||(stride==3&&i<5&&start[i*stride+2]!=separator)) return false;
        address->address[i]=(u8)((a<<4)|b);
    }
    return true;
}
static void select_address(BtdrvAddress address,const char *message) {
    device_count=1;
    selected=0;
    devices[0]=address;
    status(CONSOLE_GREEN,"%s",message);
}
static void load_address(bool reverse) {
    FILE *file=fopen(ADDRESS_FILE,"r");
    if (!file) {
        status(CONSOLE_YELLOW,"address.txt fehlt oder ist nicht lesbar.");
        return;
    }
    char input[80]={0};
    BtdrvAddress address={0};
    const bool valid=fgets(input,sizeof(input),file)&&parse_address(input,&address);
    fclose(file);
    if (!valid) {
        status(CONSOLE_RED,"Ungueltige Adresse in address.txt.");
        return;
    }
    if (reverse) {
        for (size_t i=0;i<3;++i) {
            u8 byte=address.address[i];
            address.address[i]=address.address[5-i];
            address.address[5-i]=byte;
        }
    }
    select_address(address,reverse?"Adresse von SD geladen (umgekehrte Reihenfolge).":"Adresse von SD geladen.");
}
static void enter_address(void) {
    SwkbdConfig keyboard;
    Result rc=swkbdCreate(&keyboard,0);
    if (R_FAILED(rc)) {
        status(CONSOLE_RED,"Bildschirmtastatur nicht verfuegbar (0x%08lX).",(unsigned long)rc);
        return;
    }
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetHeaderText(&keyboard,"Bluetooth-Adresse");
    swkbdConfigSetGuideText(&keyboard,"12 Hex-Zeichen, z. B. AABBCCDDEEFF");
    swkbdConfigSetOkButtonText(&keyboard,"Uebernehmen");
    swkbdConfigSetStringLenMin(&keyboard,12);
    swkbdConfigSetStringLenMax(&keyboard,17);
    if (device_count) {
        char initial[18];
        address_text(initial,devices[selected]);
        swkbdConfigSetInitialText(&keyboard,initial);
    }
    char input[32]={0};
    consoleUpdate(NULL);
    rc=swkbdShow(&keyboard,input,sizeof(input));
    swkbdClose(&keyboard);
    if (R_FAILED(rc)) {
        rc_line("Address keyboard",rc);
        status(CONSOLE_WHITE,"Keine neue Adresse uebernommen.");
        return;
    }
    BtdrvAddress address={0};
    if (!parse_address(input,&address)) {
        status(CONSOLE_RED,"Adresse ungueltig. Beispiel: AABBCCDDEEFF.");
        return;
    }
    select_address(address,"Manuelle Adresse uebernommen.");
}
static Result lookup_handle(BtdrvAddress addr,u32 *handle) {
    BtdrvBleConnectionInfo info[4]={0};
    u8 total=0;
    *handle=INVALID_CONNECTION_HANDLE;
    Result rc=btdevGetBleConnectionInfoList(info,4,&total);
    if (R_SUCCEEDED(rc)) {
        for (size_t i=0;i<total&&i<4;++i)
            if (same_addr(info[i].addr,addr)&&info[i].connection_handle!=INVALID_CONNECTION_HANDLE)
                *handle=info[i].connection_handle;
    }
    return rc;
}
static bool read_report_map(BtdevGattService *service,BtdevGattCharacteristic *c,u8 auth) {
    Event operation={0};
    Result rc=btdevAcquireBleGattOperationEvent(&operation);
    rc_line("Acquire GATT operation event",rc);
    if (R_FAILED(rc)) return false;
    rc=btdevRegisterGattOperationNotification(&service->attr.uuid);
    rc_line("Register GATT service data path",rc);
    if (R_FAILED(rc)) { eventClose(&operation); return false; }
    BtdrvGattId service_id={0},char_id={0};
    service_id.instance_id=(u8)service->instance_id;
    service_id.uuid=service->attr.uuid;
    char_id.instance_id=(u8)c->instance_id;
    char_id.uuid=c->attr.uuid;
    line("Read HID Report Map (auth request %u)\n",(unsigned)auth);
    rc=btLeClientReadCharacteristic(service->attr.connection_handle,
          service->primary_service,&service_id,&char_id,auth);
    rc_line("Queue Report Map read",rc);
    bool ok=false,received=false;
    if (R_SUCCEEDED(rc)) {
        for (unsigned i=0;i<150&&running;++i) {
            if (poll_pad()&HidNpadButton_B || !running) break;
            if (R_FAILED(eventWait(&operation,100000000LL))) continue;
            BtdrvBleClientGattOperationInfo result={0};
            rc=btdevGetGattOperationResult(&result);
            rc_line("Get GATT result",rc);
            if (R_FAILED(rc)) break;
            line("GATT: status=%u flags=0x%02X connection=%lu bytes=%llu\n",
                 (unsigned)result.unk_x0,(unsigned)result.unk_x8,
                 (unsigned long)result.unk_x4,(unsigned long long)result.size);
            uuid_line("Event service",result.uuid0);
            uuid_line("Event characteristic",result.uuid1);
            // Do not dump keystroke notifications or another device's data.
            if (result.unk_x4!=service->attr.connection_handle ||
                !uuid_is(result.uuid0,0x1812)||!uuid_is(result.uuid1,0x2a4b)||
                (result.unk_x8&7)!=0) continue;
            received=true;
            if (result.unk_x0==0 && result.size>0) {
                size_t n=result.size>sizeof(result.data)?sizeof(result.data):(size_t)result.size;
                line("HID Report Map bytes (may be partial):\n");
                for (size_t j=0;j<n;++j) {
                    line("%02X ",(unsigned)result.data[j]);
                    if ((j+1)%16==0) line("\n");
                }
                line("\n");
                ok=true;
            }
            break;
        }
        if (!received) line("No matching Report Map response before timeout/cancel.\n");
    }
    rc_line("Unregister GATT data path",btdevUnregisterGattOperationNotification(&service->attr.uuid));
    eventClose(&operation);
    return ok;
}

static bool uuid_equal(BtdrvGattAttributeUuid a,BtdrvGattAttributeUuid b) {
    // Characteristic events may use 16-bit UUIDs instead of the expanded base UUID.
    if (a.size==2) return uuid_is(b,(u16)(a.uuid[0]|((u16)a.uuid[1]<<8)));
    if (b.size==2) return uuid_is(a,(u16)(b.uuid[0]|((u16)b.uuid[1]<<8)));
    return a.size==b.size&&a.size>0&&a.size<=16&&memcmp(a.uuid,b.uuid,a.size)==0;
}
static bool event_for(BtdrvBleClientGattOperationInfo *r,
                      const BtdevGattService *service,const BtdevGattCharacteristic *c) {
    return r->unk_x4==service->attr.connection_handle &&
           uuid_equal(r->uuid0,service->attr.uuid) &&
           uuid_equal(r->uuid1,c->attr.uuid);
}
static bool wait_desc_result(Event *event,const BtdevGattService *service,
                             const BtdevGattCharacteristic *c,
                             const BtdevGattDescriptor *d,bool write,
                             BtdrvBleClientGattOperationInfo *out,
                             unsigned ticks,bool cancellable) {
    for (unsigned i=0;i<ticks;++i) {
        if (cancellable) {
            if ((poll_pad()&HidNpadButton_B)||!running) { notification_cancelled=true; return false; }
        }
        if (R_FAILED(eventWait(event,100000000LL))) continue;
        BtdrvBleClientGattOperationInfo r={0};
        Result rc=btdevGetGattOperationResult(&r);
        rc_line("Get descriptor result",rc);
        if (R_FAILED(rc)) return false;
        if (!event_for(&r,service,c)||!uuid_equal(r.uuid2,d->attr.uuid)||
            (r.unk_x8&7)!=(write?3u:2u)) continue;
        *out=r;
        line("Descriptor %s status=%u bytes=%llu\n",write?"write":"read",
             (unsigned)r.unk_x0,(unsigned long long)r.size);
        return r.unk_x0==0;
    }
    line("No matching descriptor acknowledgement.\n");
    return false;
}
static bool ask_capture(void) {
    screen("3 / 3    Tastatur testen");
    show_selected();
    printf(CONSOLE_GREEN "  Verbunden. Ein Eingabereport ist verfuegbar.\n\n" CONSOLE_RESET);
    action("X","Tastaturtest starten");
    action("B","Diesen Report ueberspringen");
    printf("\n  Testdaten werden in ble-probe.log gespeichert.\n");
    line("X: test THIS report for up to 20 seconds; B: skip.\n");
    for (unsigned t=0;t<150&&running;++t) {
        u64 down=poll_pad();
        if ((down&HidNpadButton_B)||!running) return false;
        if (down&HidNpadButton_X) return true;
        svcSleepThread(100000000LL);
    }
    return false;
}
static void capture_screen(unsigned reports,const u8 *bytes,size_t size) {
    screen("3 / 3    Tastaturtest laeuft");
    printf("  A, Umschalt+A, Leertaste und Ruecktaste druecken\n");
    printf("  und jede Taste wieder loslassen.\n\n");
    printf("  Empfangene Meldungen   %s%u" CONSOLE_RESET "\n",reports?CONSOLE_GREEN:CONSOLE_YELLOW,reports);
    if (reports) {
        printf("  Letzte Meldung         ");
        for (size_t i=0;i<size&&i<12;++i) printf("%02X ",(unsigned)bytes[i]);
        if (size>12) printf("...");
        printf("\n");
    }
    printf("\n");
    action("B","Test beenden");
    consoleUpdate(NULL);
}
static void test_notifications(BtdevGattService *service,BtdevGattCharacteristic *c,
                               BtdevGattDescriptor *cccd,BtdevGattDescriptor *reference) {
    if (!ask_capture()) return;
    screen("3 / 3    Tastaturtest vorbereiten");
    printf("  Die Probe meldet sich fuer Tastatureingaben an.\n\n");
    action("B","Test abbrechen");
    consoleUpdate(NULL);
    capture_attempted=true;
    notification_cancelled=false;
    Event operation={0};
    Result rc=btdevAcquireBleGattOperationEvent(&operation);
    rc_line("Acquire notification event",rc);
    if (R_FAILED(rc)) return;
    rc=btdevRegisterGattOperationNotification(&service->attr.uuid);
    rc_line("Register HID service data path",rc);
    if (R_FAILED(rc)) { eventClose(&operation); return; }

    bool enabled=false, changed=false;
    const bool notify=(c->properties&BtdrvGattCharacteristicProperty_Notify)!=0;
    const bool indicate=(c->properties&BtdrvGattCharacteristicProperty_Indicate)!=0;
    const u8 enable[2]={notify?1u:(indicate?2u:0u),0};
    u8 restore[2]={0,0};
    BtdrvBleClientGattOperationInfo response={0};

    if (!enable[0]) goto cleanup;
    // The report reference tells us the report ID and whether it is INPUT.
    // Boot Keyboard Input has a separate UUID and no Report Reference.
    if (reference) {
        rc=btdevReadGattDescriptor(reference);
        rc_line("Read Report Reference",rc);
        if (R_SUCCEEDED(rc)&&
            wait_desc_result(&operation,service,c,reference,false,&response,50,true)&&
            response.size>=2) {
            line("Report ID=%u, type=%u (1=input)\n",
                 (unsigned)response.data[0],(unsigned)response.data[1]);
            if (response.data[1]!=1) goto cleanup;
        } else line("Report Reference unavailable; payload will remain raw.\n");
    }
    if (!running||notification_cancelled) goto cleanup;
    // Try to preserve the original client configuration before changing it.
    rc=btdevReadGattDescriptor(cccd);
    rc_line("Read original CCCD",rc);
    if (R_SUCCEEDED(rc)&&
        wait_desc_result(&operation,service,c,cccd,false,&response,50,true)&&response.size>=2) {
        restore[0]=response.data[0]; restore[1]=response.data[1];
    } else line("Original CCCD unavailable; will disable subscription on cleanup.\n");
    if (!running||notification_cancelled) goto cleanup;

    rc=btdevEnableGattCharacteristicNotification(c,true);
    rc_line("Register characteristic notification",rc);
    if (R_FAILED(rc)) goto cleanup;
    enabled=true;
    btdevGattDescriptorSetValue(cccd,enable,sizeof(enable));
    rc=btdevWriteGattDescriptor(cccd);
    rc_line("Write CCCD to subscribe",rc);
    if (R_FAILED(rc)) goto cleanup;
    changed=true;
    if (!wait_desc_result(&operation,service,c,cccd,true,&response,75,true)) {
        line("Subscription not confirmed; listen anyway for positive evidence.\n");
    }
    if (!running||notification_cancelled) goto cleanup;
    line("Listening now. Press ONLY the named test keys. B ends the test.\n");
    unsigned reports=0;
    capture_screen(reports,NULL,0);
    for (unsigned t=0;t<200&&running;++t) {
        if ((poll_pad()&HidNpadButton_B)||!running) break;
        if (R_FAILED(eventWait(&operation,100000000LL))) continue;
        BtdrvBleClientGattOperationInfo report={0};
        rc=btdevGetGattOperationResult(&report);
        if (R_FAILED(rc)) { rc_line("Read notification",rc); break; }
        if (!event_for(&report,service,c)||(report.unk_x8&4)==0) continue;
        if (report.unk_x0!=0) {
            line("Notification status=%u\n",(unsigned)report.unk_x0); continue;
        }
        size_t n=report.size>sizeof(report.data)?sizeof(report.data):(size_t)report.size;
        ++reports;
        line("NOTIFY #%u (%lu bytes): ",reports,(unsigned long)n);
        for (size_t j=0;j<n;++j) line("%02X ",(unsigned)report.data[j]);
        line("\n");
        capture_screen(reports,report.data,n);
        // Do not assume ordinary Report-mode notifications are boot format.
        if (uuid_is(c->attr.uuid,0x2a22)&&n==8)
            line("Boot keyboard: modifiers=0x%02X, first usage=0x%02X\n",
                 (unsigned)report.data[0],(unsigned)report.data[2]);
    }
    line("Received %u matching test notifications.\n",reports);
    notification_count+=reports;
cleanup:
    if (running) {
        screen("3 / 3    Tastaturtest abschliessen");
        printf("  Die Probe beendet den Empfang fuer diesen Report.\n");
        consoleUpdate(NULL);
    }
    if (changed) {
        btdevGattDescriptorSetValue(cccd,restore,sizeof(restore));
        rc=btdevWriteGattDescriptor(cccd);
        rc_line("Restore CCCD",rc);
        if (R_SUCCEEDED(rc))
            (void)wait_desc_result(&operation,service,c,cccd,true,&response,25,false);
    }
    if (enabled)
        rc_line("Deregister characteristic notification",
                btdevEnableGattCharacteristicNotification(c,false));
    rc_line("Unregister HID data path",btdevUnregisterGattOperationNotification(&service->attr.uuid));
    eventClose(&operation);
}

static void inspect(u32 handle,Event *discovery,bool have_event) {
    screen("2 / 3    Bluetooth-Dienste pruefen");
    show_selected();
    printf(CONSOLE_GREEN "  Verbunden. Suche nach Tastatur-Eingaben.\n\n" CONSOLE_RESET);
    action("B","Pruefung abbrechen");
    consoleUpdate(NULL);
    u8 total=0;
    Result rc=0;
    for (unsigned t=0;t<40&&running;++t) {
        if (poll_pad()&HidNpadButton_B || !running) return;
        if (have_event) (void)eventWait(discovery,0);
        rc=btdevGetGattServices(handle,services,100,&total);
        if (R_SUCCEEDED(rc)&&total) break;
        svcSleepThread(250000000LL);
    }
    rc_line("Get GATT services",rc);
    line("GATT services: %u\n",(unsigned)total);
    if (R_FAILED(rc)||!total) return;

    for (size_t i=0;i<total&&i<100&&running;++i) {
        BtdevGattService *service=&services[i];
        uuid_line("Service",service->attr.uuid);
        u8 nc=0;
        rc=btdevGattServiceGetCharacteristics(service,chars,100,&nc);
        rc_line("Get characteristics",rc);
        if (R_FAILED(rc)) continue;
        const bool hid=uuid_is(service->attr.uuid,0x1812);
        if (hid) {
            hid_found=true;
            line("HID service found!\n");
        }
        for (size_t j=0;j<nc&&j<100&&running;++j) {
            BtdevGattCharacteristic *c=&chars[j];
            uuid_line("  Characteristic",c->attr.uuid);
            line("  handle=%u properties=0x%02X\n",(unsigned)c->attr.handle,(unsigned)c->properties);
            if (!hid) continue;
            u8 nd=0;
            rc=btdevGattCharacteristicGetDescriptors(c,descs,100,&nd);
            rc_line("  Get descriptors",rc);
            BtdevGattDescriptor *cccd=NULL,*reference=NULL;
            if (R_SUCCEEDED(rc)) {
                for (size_t k=0;k<nd&&k<100;++k) {
                    uuid_line("    Descriptor",descs[k].attr.uuid);
                    if (uuid_is(descs[k].attr.uuid,0x2902)) cccd=&descs[k];
                    if (uuid_is(descs[k].attr.uuid,0x2908)) reference=&descs[k];
                }
            }
            if (uuid_is(c->attr.uuid,0x2a4b)&&(c->properties&BtdrvGattCharacteristicProperty_Read)) {
                if (!read_report_map(service,c,BtdrvGattAuthReqType_None)&&running) {
                    // Request real authenticated access only after opt-in. The
                    // user may encounter a passkey prompt, or firmware may reject it.
                    screen("2 / 3    Zugriff auf Tastatur-Report");
                    printf("  Der erste Leseversuch ist fehlgeschlagen.\n\n");
                    action("R","Mit Bluetooth-Authentifizierung erneut lesen");
                    action("B","Diesen Leseversuch ueberspringen");
                    printf("\n  Nach 15 Sekunden geht es automatisch weiter.\n");
                    line("R: try authenticated (MITM) read; B: skip. 15s timeout.\n");
                    for (unsigned t=0;t<150&&running;++t) {
                        u64 down=poll_pad();
                        if (down&HidNpadButton_B || !running) break;
                        if (down&HidNpadButton_R) {
                            screen("2 / 3    Tastatur-Report lesen");
                            printf("  Warte auf die Antwort der Tastatur.\n\n");
                            action("B","Lesen abbrechen");
                            consoleUpdate(NULL);
                            (void)read_report_map(service,c,BtdrvGattAuthReqType_Mitm);
                            break;
                        }
                        svcSleepThread(100000000LL);
                    }
                }
            }
            if (running&&cccd&&(uuid_is(c->attr.uuid,0x2a4d)||uuid_is(c->attr.uuid,0x2a22))&&
               (c->properties&(BtdrvGattCharacteristicProperty_Notify|BtdrvGattCharacteristicProperty_Indicate))) {
                line("Candidate HID input-report characteristic (handle %u).\n",(unsigned)c->attr.handle);
                test_notifications(service,c,cccd,reference);
            }
        }
    }
}
static void connect_selected(void) {
    if (!device_count) {
        status(CONSOLE_YELLOW,"Erst suchen oder eine Adresse auswaehlen.");
        return;
    }
    if (pending_timeout) {
        status(CONSOLE_YELLOW,"Verbindungsversuch abgelaufen. Probe neu starten.");
        return;
    }
    screen("2 / 3    Verbindung aufbauen");
    show_selected();
    printf("\n  Warte auf die Bluetooth-Verbindung.\n");
    consoleUpdate(NULL);
    hid_found=false;
    capture_attempted=false;
    notification_count=0;
    BtdrvAddress addr=devices[selected]; u32 handle=INVALID_CONNECTION_HANDLE;
    addr_line("Connect selected: ",addr);
    Result rc=lookup_handle(addr,&handle);
    rc_line("Initial connection state",rc);
    if (R_FAILED(rc)) {
        status(CONSOLE_RED,"Verbindungsstatus nicht lesbar (0x%08lX).",(unsigned long)rc);
        return;
    }
    if (handle!=INVALID_CONNECTION_HANDLE) {
        status(CONSOLE_YELLOW,"Geraet ist bereits verbunden. Test nicht gestartet.");
        return;
    }
    Event connection={0},discovery={0};
    Result ce=btdevAcquireBleConnectionStateChangedEvent(&connection);
    Result de=btdevAcquireBleServiceDiscoveryEvent(&discovery);
    rc_line("Acquire connection event",ce);
    rc_line("Acquire discovery event",de);
    rc=btdevConnectToGattServer(addr);
    rc_line("Request BLE connection",rc);
    if (R_SUCCEEDED(rc)) {
        // No guessed cancellation API. Wait a bounded time for the connection
        // and clean up only a handle that belongs to our selected device.
        for (unsigned t=0;t<80&&running;++t) {
            (void)poll_pad();
            if (R_SUCCEEDED(ce)) (void)eventWait(&connection,0);
            rc=lookup_handle(addr,&handle);
            if (R_FAILED(rc)) { rc_line("Poll connection state",rc); break; }
            if (handle!=INVALID_CONNECTION_HANDLE) break;
            svcSleepThread(250000000LL);
        }
        if (handle==INVALID_CONNECTION_HANDLE) (void)lookup_handle(addr,&handle);
        if (handle!=INVALID_CONNECTION_HANDLE) {
            line("Connected: handle=%lu\n",(unsigned long)handle);
            if (running) inspect(handle,&discovery,R_SUCCEEDED(de));
            rc_line("Disconnect selected",btdevDisconnectFromGattServer(handle));
            if (capture_attempted)
                status(notification_count?CONSOLE_GREEN:CONSOLE_YELLOW,
                       "Verbindung OK. %u Tastaturmeldung(en) empfangen.",notification_count);
            else
                status(CONSOLE_YELLOW,"Verbindung OK. %s",
                       hid_found?"Kein Tastaturtest durchgefuehrt.":"Kein HID-Dienst gefunden.");
        } else {
            pending_timeout=true;
            line("No connection handle. Request may have timed out. Restart probe before retry.\n");
            status(CONSOLE_RED,"Keine Verbindung. Probe vor dem naechsten Versuch neu starten.");
        }
    } else {
        status(CONSOLE_RED,"Verbindung fehlgeschlagen (0x%08lX).",(unsigned long)rc);
    }
    if (R_SUCCEEDED(de)) eventClose(&discovery);
    if (R_SUCCEEDED(ce)) eventClose(&connection);
}
static void menu(void) {
    screen("Bluetooth-Tastatur testen");
    show_selected();
    if (last_result[0]) printf("  %s%s" CONSOLE_RESET "\n",result_color,last_result);
    if (device_count>1) printf("  Steuerkreuz oben/unten   Geraet wechseln\n");
    printf("\n");
    if (device_count) {
        action("X","Verbinden und Tastatur testen");
        printf("\n");
    }
    printf(CONSOLE_WHITE "  GERAET AUSWAEHLEN\n\n" CONSOLE_RESET);
    action("ZL","Gespeicherte Adresse von der SD-Karte laden");
    action("Y","Adresse mit der Bildschirmtastatur eingeben");
    action("A","Bluetooth-Suche starten");
    printf("\n" CONSOLE_WHITE "  WEITERE OPTIONEN\n\n" CONSOLE_RESET);
    action("L","Alternative Bluetooth-Suche");
    action("ZR","Gespeicherte Adresse in umgekehrter Byte-Reihenfolge laden");
    action("+","Beenden");
    if (!logfile) printf("\n" CONSOLE_YELLOW "  ble-probe.log konnte nicht geoeffnet werden.\n" CONSOLE_RESET);
}
int main(void) {
    consoleInit(NULL);
    padConfigureInput(1,HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    mkdir(DIR,0777);
    logfile=fopen(DIR "/ble-probe.log","w");
    line("KeyboardTaco BLE/HID diagnostic v" PROBE_VERSION "\n");
    line("No virtual controller, no driver MITM, no automatic pairing.\n");
    Result rc=btdevInitialize();
    rc_line("btdevInitialize",rc);
    if (R_SUCCEEDED(rc)) {
        menu();
    } else {
        screen("Bluetooth-Dienst nicht verfuegbar");
        printf(CONSOLE_RED "  Bluetooth konnte nicht gestartet werden (0x%08lX).\n" CONSOLE_RESET,(unsigned long)rc);
        printf("  Starte das Homebrew-Menue ueber ein Spiel.\n\n");
        action("+","Beenden");
        consoleUpdate(NULL);
        line("BLE user services unavailable. Testing service access separately.\n");
        Result btm=btmuInitialize();
        rc_line("btmuInitialize (separate)",btm);
        Result bt=btInitialize();
        rc_line("btInitialize (separate)",bt);
        if (R_SUCCEEDED(bt)) btExit();
        if (R_SUCCEEDED(btm)) btmuExit();
        line("Try full-title takeover. + exits.\n");
    }
    while (running) {
        u64 down=poll_pad();
        if (!running) break;
        if (R_FAILED(rc)) continue;
        if (down&HidNpadButton_A) scan(false);
        else if (down&HidNpadButton_L) scan(true);
        else if (down&HidNpadButton_Y) enter_address();
        else if (down&HidNpadButton_ZL) load_address(false);
        else if (down&HidNpadButton_ZR) load_address(true);
        else if (down&HidNpadButton_X) connect_selected();
        else if (device_count>1&&(down&HidNpadButton_Down)) selected=(selected+1)%device_count;
        else if (device_count>1&&(down&HidNpadButton_Up)) selected=(selected+device_count-1)%device_count;
        else continue;
        if (running) menu();
    }
    if (R_SUCCEEDED(rc)) btdevExit();
    if (logfile) fclose(logfile);
    consoleExit(NULL);
    return 0;
}
