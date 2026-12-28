#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#define DYMO_VID 0x0922

static void die(const char *msg, kern_return_t kr) {
    fprintf(stderr, "ERROR: %s (0x%08x)\n", msg, (unsigned int)kr);
    exit(1);
}

static IOUSBInterfaceInterface300 **open_dymo(uint16_t *out_pid, uint8_t *out_in_pipe, uint8_t *out_out_pipe, char *out_serial, size_t serial_sz) {
    CFMutableDictionaryRef matching = IOServiceMatching("IOUSBHostInterface");
    if (!matching) die("IOServiceMatching failed", -1);

    io_iterator_t iter = 0;
    kern_return_t kr = IOServiceGetMatchingServices(kIOMainPortDefault, matching, &iter);
    if (kr != KERN_SUCCESS) die("IOServiceGetMatchingServices failed", kr);

    IOUSBInterfaceInterface300 **intf = NULL;
    uint16_t found_pid = 0;
    uint8_t in_pipe = 0, out_pipe = 0;
    if (out_serial && serial_sz > 0) out_serial[0] = '\0';

    io_service_t usbIf = 0;
    while ((usbIf = IOIteratorNext(iter)) != 0) {
        int32_t vid = 0;
        CFTypeRef vidRef = IORegistryEntryCreateCFProperty(usbIf, CFSTR(kUSBVendorID), kCFAllocatorDefault, 0);
        if (vidRef && CFGetTypeID(vidRef) == CFNumberGetTypeID()) {
            CFNumberGetValue(vidRef, kCFNumberSInt32Type, &vid);
        }
        if (vidRef) CFRelease(vidRef);
        if (vid != DYMO_VID) {
            IOObjectRelease(usbIf);
            continue;
        }

        CFTypeRef pidRef = IORegistryEntryCreateCFProperty(usbIf, CFSTR(kUSBProductID), kCFAllocatorDefault, 0);
        if (pidRef && CFGetTypeID(pidRef) == CFNumberGetTypeID()) {
            int32_t p = 0;
            CFNumberGetValue(pidRef, kCFNumberSInt32Type, &p);
            found_pid = (uint16_t)p;
        }
        if (pidRef) CFRelease(pidRef);

        if (out_serial && serial_sz > 0) {
            CFTypeRef serRef = IORegistryEntryCreateCFProperty(usbIf, CFSTR("USB Serial Number"), kCFAllocatorDefault, 0);
            if (serRef && CFGetTypeID(serRef) == CFStringGetTypeID()) {
                CFStringGetCString(serRef, out_serial, (CFIndex)serial_sz, kCFStringEncodingUTF8);
            }
            if (serRef) CFRelease(serRef);
        }

        IOCFPlugInInterface **plugIn = NULL;
        SInt32 score = 0;
        kr = IOCreatePlugInInterfaceForService(usbIf, kIOUSBInterfaceUserClientTypeID, kIOCFPlugInInterfaceID, &plugIn, &score);
        IOObjectRelease(usbIf);
        if (kr != KERN_SUCCESS || !plugIn) continue;

        HRESULT res = (*plugIn)->QueryInterface(plugIn, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID300), (LPVOID *)&intf);
        (*plugIn)->Release(plugIn);
        if (res || !intf) continue;

        kr = (*intf)->USBInterfaceOpen(intf);
        if (kr != KERN_SUCCESS) {
            (*intf)->Release(intf);
            intf = NULL;
            continue;
        }

        uint8_t numEndpoints = 0;
        (*intf)->GetNumEndpoints(intf, &numEndpoints);
        for (uint8_t i = 1; i <= numEndpoints; i++) {
            uint8_t dir = 0, num = 0, ttype = 0, interval = 0;
            uint16_t maxPkt = 0;
            if ((*intf)->GetPipeProperties(intf, i, &dir, &num, &ttype, &maxPkt, &interval) == KERN_SUCCESS) {
                if (ttype == kUSBBulk) {
                    if (dir == kUSBIn && in_pipe == 0) in_pipe = i;
                    if (dir == kUSBOut && out_pipe == 0) out_pipe = i;
                }
            }
        }
        if (in_pipe && out_pipe) break;

        (*intf)->USBInterfaceClose(intf);
        (*intf)->Release(intf);
        intf = NULL;
    }
    IOObjectRelease(iter);

    if (!intf) {
        fprintf(stderr, "ERROR: No DYMO USB printer (VID 0x0922) found.\n");
        exit(2);
    }

    *out_pid = found_pid;
    *out_in_pipe = in_pipe;
    *out_out_pipe = out_pipe;
    return intf;
}

static void close_dymo(IOUSBInterfaceInterface300 **intf) {
    if (intf) {
        (*intf)->USBInterfaceClose(intf);
        (*intf)->Release(intf);
    }
}

static kern_return_t usb_write(IOUSBInterfaceInterface300 **intf, uint8_t out_pipe, const uint8_t *buf, size_t len, UInt32 timeout_ms) {
    size_t offset = 0;
    while (offset < len) {
        size_t chunk = len - offset;
        if (chunk > 16384) chunk = 16384;
        kern_return_t kr = (*intf)->WritePipeTO(intf, out_pipe, (void *)(buf + offset), (UInt32)chunk, timeout_ms, timeout_ms);
        if (kr != KERN_SUCCESS) return kr;
        offset += chunk;
    }
    return KERN_SUCCESS;
}

static kern_return_t usb_read(IOUSBInterfaceInterface300 **intf, uint8_t in_pipe, uint8_t *buf, UInt32 *len, UInt32 timeout_ms) {
    return (*intf)->ReadPipeTO(intf, in_pipe, buf, len, timeout_ms, timeout_ms);
}

static void print_hex(const char *key, const uint8_t *buf, UInt32 len) {
    printf("%s_LEN=%u\n%s_HEX=", key, (unsigned int)len, key);
    for (UInt32 i = 0; i < len; i++) printf("%02x", buf[i]);
    printf("\n");
}

static void put_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put_u32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static int cmd_info(IOUSBInterfaceInterface300 **intf, uint16_t pid, const char *serial, uint8_t in_pipe, uint8_t out_pipe) {
    printf("PID=0x%04x\nSERIAL=%s\n", pid, serial);

    // 1. ESC A 0 heartbeat; if printer is waking from standby (status == 4),
    //    poll until RFID scan completes (typically ~0.6-1.5s) and returns status 0 + SKU.
    uint8_t reqA[3] = {0x1B, 0x41, 0x00};
    uint8_t respA[64] = {0};
    UInt32 lenA = sizeof(respA);
    for (int attempt = 0; attempt < 15; attempt++) {
        lenA = sizeof(respA);
        kern_return_t kr = usb_write(intf, out_pipe, reqA, sizeof(reqA), 2000);
        if (kr != KERN_SUCCESS) die("WritePipeTO (ESC A 0) failed", kr);
        kr = usb_read(intf, in_pipe, respA, &lenA, 2000);
        if (kr != KERN_SUCCESS) die("ReadPipeTO (ESC A 0) failed", kr);
        if (lenA >= 1 && respA[0] == 4) {
            usleep(200000);
            continue;
        }
        break;
    }
    print_hex("STATUS", respA, lenA);

    // 2. ESC V (34-byte HW/FW/PID version)
    uint8_t reqV[2] = {0x1B, 0x56};
    uint8_t respV[64] = {0};
    UInt32 lenV = sizeof(respV);
    if (usb_write(intf, out_pipe, reqV, sizeof(reqV), 2000) == KERN_SUCCESS) {
        if (usb_read(intf, in_pipe, respV, &lenV, 2000) == KERN_SUCCESS) {
            print_hex("VERSION", respV, lenV);
        }
    }
    return 0;
}

static int cmd_recover(IOUSBInterfaceInterface300 **intf, uint8_t in_pipe, uint8_t out_pipe, int hard) {
    uint8_t seq[2] = {0x1B, hard ? 0x40 : 0x51}; // ESC @ (reboot) or ESC Q (soft unlock/reset)
    kern_return_t kr = usb_write(intf, out_pipe, seq, sizeof(seq), 2000);
    if (kr != KERN_SUCCESS) die("WritePipeTO (recover) failed", kr);
    usleep(hard ? 1500000 : 150000);

    // Drain any stale response if present (short timeout)
    uint8_t drain[128];
    UInt32 dlen = sizeof(drain);
    usb_read(intf, in_pipe, drain, &dlen, 150);

    uint8_t reqA[3] = {0x1B, 0x41, 0x00};
    uint8_t respA[64] = {0};
    UInt32 lenA = sizeof(respA);
    kr = usb_write(intf, out_pipe, reqA, sizeof(reqA), 2000);
    if (kr == KERN_SUCCESS && usb_read(intf, in_pipe, respA, &lenA, 2000) == KERN_SUCCESS) {
        print_hex("STATUS", respA, lenA);
    }
    return 0;
}

static int cmd_feed(IOUSBInterfaceInterface300 **intf, uint8_t in_pipe, uint8_t out_pipe) {
    // Acquire lock (poll if waking from standby), feed to tear position, release lock
    uint8_t resp[64] = {0};
    UInt32 rlen = sizeof(resp);
    for (int attempt = 0; attempt < 20; attempt++) {
        uint8_t lockReq[3] = {0x1B, 0x41, 0x01};
        rlen = sizeof(resp);
        kern_return_t kr = usb_write(intf, out_pipe, lockReq, sizeof(lockReq), 3000);
        if (kr != KERN_SUCCESS) die("Lock write failed", kr);
        kr = usb_read(intf, in_pipe, resp, &rlen, 3000);
        if (kr != KERN_SUCCESS) die("Lock read failed", kr);
        if (rlen >= 1 && (resp[0] == 4 || resp[0] == 5)) {
            usleep(250000);
            continue;
        }
        break;
    }

    uint32_t job_id = (uint32_t)(getpid() & 0xFFFF) | 0x00020000;
    uint8_t feedJob[10];
    feedJob[0] = 0x1B; feedJob[1] = 0x73;
    put_u32le(feedJob + 2, job_id);
    feedJob[6] = 0x1B; feedJob[7] = 0x45; // ESC E (feed to tear bar)
    feedJob[8] = 0x1B; feedJob[9] = 0x51; // ESC Q (end job)
    kern_return_t kr = usb_write(intf, out_pipe, feedJob, sizeof(feedJob), 5000);
    if (kr != KERN_SUCCESS) die("Feed write failed", kr);
    usleep(500000);
    printf("FED=1\n");
    return 0;
}

// print <width_lines> <height_dots> <copies> <density> <mode:text|graphics>
// Reads exact raster payload from stdin: width_lines * ((height_dots + 7) / 8) bytes
static int cmd_print(IOUSBInterfaceInterface300 **intf, uint8_t in_pipe, uint8_t out_pipe, int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s print <width_lines> <height_dots> [copies=1] [density=100] [mode=graphics]\n", argv[0]);
        return 1;
    }
    uint32_t width_lines = (uint32_t)strtoul(argv[2], NULL, 10);
    uint32_t height_dots = (uint32_t)strtoul(argv[3], NULL, 10);
    int copies = (argc > 4) ? atoi(argv[4]) : 1;
    int density = (argc > 5) ? atoi(argv[5]) : 100;
    const char *mode = (argc > 6) ? argv[6] : "graphics";

    if (width_lines == 0 || height_dots == 0 || height_dots > 1248) {
        fprintf(stderr, "ERROR: Invalid dimensions width=%u height=%u\n", width_lines, height_dots);
        return 1;
    }
    if (copies < 1) copies = 1;
    if (copies > 100) copies = 100;
    if (density < 10) density = 10;
    if (density > 200) density = 200;

    // DYMO LW550 requires height_dots in ESC D to be an exact multiple of 8 (byte-aligned)!
    uint32_t bytes_per_line = (height_dots + 7) / 8;
    uint32_t aligned_height = bytes_per_line * 8;
    size_t expected = (size_t)width_lines * (size_t)bytes_per_line;
    uint8_t *raster = (uint8_t *)malloc(expected);
    if (!raster) die("Out of memory", -1);

    size_t got = 0;
    while (got < expected) {
        size_t n = fread(raster + got, 1, expected - got, stdin);
        if (n == 0) break;
        got += n;
    }
    if (got != expected) {
        free(raster);
        fprintf(stderr, "ERROR: Expected %zu raster bytes on stdin, got %zu\n", expected, got);
        return 1;
    }

    // 1. Acquire lock: ESC A 1 (poll while printer wakes from standby = 4 or lock pending = 5)
    uint8_t resp[64] = {0};
    UInt32 rlen = sizeof(resp);
    for (int attempt = 0; attempt < 20; attempt++) {
        uint8_t lockReq[3] = {0x1B, 0x41, 0x01};
        rlen = sizeof(resp);
        kern_return_t kr = usb_write(intf, out_pipe, lockReq, sizeof(lockReq), 3000);
        if (kr != KERN_SUCCESS) { free(raster); die("Lock write failed", kr); }
        kr = usb_read(intf, in_pipe, resp, &rlen, 3000);
        if (kr != KERN_SUCCESS) { free(raster); die("Lock read failed", kr); }
        if (rlen >= 1 && (resp[0] == 4 || resp[0] == 5)) {
            usleep(250000);
            continue;
        }
        break;
    }

    if (rlen < 11) {
        free(raster);
        fprintf(stderr, "ERROR: Short status reply (%u bytes)\n", (unsigned int)rlen);
        return 1;
    }
    if (resp[0] == 5 || resp[0] == 4) {
        free(raster);
        fprintf(stderr, "ERROR: Printer not ready (status=%u)\n", resp[0]);
        return 1;
    }
    uint8_t bay = resp[10];
    if (bay != 6 && bay != 7 && bay != 8) {
        uint8_t escQ[2] = {0x1B, 0x51};
        usb_write(intf, out_pipe, escQ, sizeof(escQ), 2000);
        free(raster);
        fprintf(stderr, "ERROR: Media not ready (bay status=%u)\n", bay);
        return 1;
    }

    // Trim trailing all-zero raster lines (matching DYMO CupsFilter RemoveEmptyLines)
    // so the optical gap sensor always sees the end of the label cleanly before ESC G / ESC E.
    uint32_t send_lines = width_lines;
    while (send_lines > 16) {
        const uint8_t *row = raster + (size_t)(send_lines - 1) * (size_t)bytes_per_line;
        int blank = 1;
        for (uint32_t b = 0; b < bytes_per_line; b++) {
            if (row[b] != 0) { blank = 0; break; }
        }
        if (!blank) break;
        send_lines--;
    }
    size_t send_bytes = (size_t)send_lines * (size_t)bytes_per_line;

    // 2. Job header matching DYMO Connect Wireshark capture (minlux/dymon) & thermal-label:
    //    ESC s <jobId u32 LE> + ESC C <density> + ESC h/i + ESC M <8 zeros>
    //    (Omit ESC L so LW550 uses the exact die-cut label pitch & tear offset from the NFC tag!)
    uint32_t job_id = (uint32_t)(getpid() & 0xFFFF) | 0x00010000;
    uint8_t jobHdr[21];
    memset(jobHdr, 0, sizeof(jobHdr));
    jobHdr[0] = 0x1B; jobHdr[1] = 0x73;
    put_u32le(jobHdr + 2, job_id);
    jobHdr[6] = 0x1B; jobHdr[7] = 0x43; jobHdr[8] = (uint8_t)density;
    jobHdr[9] = 0x1B; jobHdr[10] = (strcmp(mode, "text") == 0) ? 0x68 : 0x69;
    jobHdr[11] = 0x1B; jobHdr[12] = 0x4D; // ESC M + 8 zero bytes (bytes 13..20 = 0)

    kern_return_t kr = usb_write(intf, out_pipe, jobHdr, sizeof(jobHdr), 5000);
    if (kr != KERN_SUCCESS) {
        uint8_t escQ[2] = {0x1B, 0x51};
        usb_write(intf, out_pipe, escQ, sizeof(escQ), 2000);
        free(raster);
        die("Job header write failed", kr);
    }

    // 3. Per label loop (1-indexed label numbers matching LabelWriterDriverV2 / dymon)
    int pending_hs = 0;
    for (int i = 0; i < copies; i++) {
        int is_last = (i == copies - 1);
        if (pending_hs) {
            rlen = sizeof(resp);
            kr = usb_read(intf, in_pipe, resp, &rlen, 15000);
            pending_hs = 0;
            if (kr != KERN_SUCCESS) {
                uint8_t escQ[2] = {0x1B, 0x51};
                usb_write(intf, out_pipe, escQ, sizeof(escQ), 2000);
                free(raster);
                die("Deferred handshake read failed", kr);
            }
        }

        // ESC n <index u16 LE (1-based)> + ESC D <bpp=1> <align=2> <send_lines u32 LE> <aligned_height u32 LE>
        uint8_t lblHdr[16];
        lblHdr[0] = 0x1B; lblHdr[1] = 0x6E;
        put_u16le(lblHdr + 2, (uint16_t)(i + 1));
        lblHdr[4] = 0x1B; lblHdr[5] = 0x44;
        lblHdr[6] = 1; // bpp = 1
        lblHdr[7] = 2; // align = 2 (bottom)
        put_u32le(lblHdr + 8, send_lines);
        put_u32le(lblHdr + 12, aligned_height);

        kr = usb_write(intf, out_pipe, lblHdr, sizeof(lblHdr), 5000);
        if (kr == KERN_SUCCESS) kr = usb_write(intf, out_pipe, raster, send_bytes, 20000);
        uint8_t escG[2] = {0x1B, 0x47};
        if (kr == KERN_SUCCESS) kr = usb_write(intf, out_pipe, escG, sizeof(escG), 5000);
        if (kr != KERN_SUCCESS) {
            uint8_t escQ[2] = {0x1B, 0x51};
            usb_write(intf, out_pipe, escQ, sizeof(escQ), 2000);
            free(raster);
            die("Label data write failed", kr);
        }

        // Mandatory post-ESC G handshake (per dymon & thermal-label protocol-550.ts):
        //   - Last label: send ESC A 0 and read 32-byte reply immediately.
        //   - Non-last label: send ESC A 2 and defer reading until before the next label.
        uint8_t hsReq[3] = {0x1B, 0x41, is_last ? 0x00 : 0x02};
        kr = usb_write(intf, out_pipe, hsReq, sizeof(hsReq), 15000);
        if (kr != KERN_SUCCESS) {
            uint8_t escQ[2] = {0x1B, 0x51};
            usb_write(intf, out_pipe, escQ, sizeof(escQ), 2000);
            free(raster);
            die("Handshake write failed", kr);
        }
        if (is_last) {
            rlen = sizeof(resp);
            kr = usb_read(intf, in_pipe, resp, &rlen, 15000);
            if (kr != KERN_SUCCESS) {
                uint8_t escQ[2] = {0x1B, 0x51};
                usb_write(intf, out_pipe, escQ, sizeof(escQ), 2000);
                free(raster);
                die("Handshake read failed", kr);
            }
            if (rlen >= 1 && resp[0] == 2) {
                uint8_t escQ[2] = {0x1B, 0x51};
                usb_write(intf, out_pipe, escQ, sizeof(escQ), 2000);
                uint32_t err_id = (rlen >= 27) ? ((uint32_t)resp[23] | ((uint32_t)resp[24] << 8) | ((uint32_t)resp[25] << 16) | ((uint32_t)resp[26] << 24)) : 0;
                print_hex("STATUS", resp, rlen);
                free(raster);
                fprintf(stderr, "ERROR: Printer reported error during print (bay=%u, err=0x%x)\n", (rlen > 10 ? resp[10] : 0), err_id);
                return 1;
            }
        } else {
            pending_hs = 1;
        }
    }

    // 4. Job trailer: ESC E (feed to tear bar) + ESC Q (end job & release lock)
    uint8_t trailer[4] = {0x1B, 0x45, 0x1B, 0x51};
    kr = usb_write(intf, out_pipe, trailer, sizeof(trailer), 10000);
    if (kr != KERN_SUCCESS) {
        free(raster);
        die("Job trailer write failed", kr);
    }
    usleep(500000);

    free(raster);
    printf("PRINTED=%d\n", copies);
    print_hex("STATUS", resp, rlen);
    return 0;
}

int main(int argc, char **argv) {
    const char *cmd = (argc > 1) ? argv[1] : "info";
    uint16_t pid = 0;
    uint8_t in_pipe = 0, out_pipe = 0;
    char serial[64] = {0};
    IOUSBInterfaceInterface300 **intf = open_dymo(&pid, &in_pipe, &out_pipe, serial, sizeof(serial));

    int rc = 0;
    if (strcmp(cmd, "info") == 0 || strcmp(cmd, "status") == 0) {
        rc = cmd_info(intf, pid, serial, in_pipe, out_pipe);
    } else if (strcmp(cmd, "recover") == 0) {
        int hard = (argc > 2 && strcmp(argv[2], "--hard") == 0);
        rc = cmd_recover(intf, in_pipe, out_pipe, hard);
    } else if (strcmp(cmd, "feed") == 0) {
        rc = cmd_feed(intf, in_pipe, out_pipe);
    } else if (strcmp(cmd, "print") == 0) {
        rc = cmd_print(intf, in_pipe, out_pipe, argc, argv);
    } else if (strcmp(cmd, "txrx") == 0) {
        uint8_t buf[4096];
        size_t n = 0;
        if (argc > 2) {
            const char *hex = argv[2];
            size_t hlen = strlen(hex);
            for (size_t i = 0; i + 1 < hlen && n < sizeof(buf); i += 2) {
                unsigned int byte = 0;
                if (sscanf(hex + i, "%2x", &byte) == 1) buf[n++] = (uint8_t)byte;
            }
        }
        uint8_t resp[256] = {0};
        UInt32 readLen = (argc > 3) ? (UInt32)atoi(argv[3]) : 64;
        if (readLen > sizeof(resp)) readLen = sizeof(resp);
        if (n > 0) {
            kern_return_t kr = usb_write(intf, out_pipe, buf, n, 2000);
            if (kr != KERN_SUCCESS) { close_dymo(intf); die("WritePipeTO (txrx) failed", kr); }
        }
        kern_return_t kr = usb_read(intf, in_pipe, resp, &readLen, 1500);
        printf("KR=0x%08x LEN=%u HEX=", (unsigned int)kr, (unsigned int)readLen);
        for (UInt32 i = 0; i < readLen; i++) printf("%02x", resp[i]);
        printf("\n");
    } else {
        fprintf(stderr, "Usage: %s [info|recover [--hard]|feed|print <w> <h> [copies] [density] [mode]|txrx <hex> [len]]\n", argv[0]);
        rc = 1;
    }

    close_dymo(intf);
    return rc;
}
