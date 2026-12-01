/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/hid/IOHIDLib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { REPORT_SIZE = 32 };
enum transport { WIRED, RECEIVER, BLUETOOTH };

typedef struct {
    enum transport transport;
    unsigned matching_devices;
    unsigned valid_paths;
} probe_t;

typedef struct {
    uint8_t sent[REPORT_SIZE];
    uint8_t reply[REPORT_SIZE];
    bool replied;
} exchange_t;

static const uint8_t diagnostic[] = {0x70, '6', '0', '9', '5'};

static long number_property(IOHIDDeviceRef device, CFStringRef key) {
    CFTypeRef property = IOHIDDeviceGetProperty(device, key);
    long value = -1;
    if (property && CFGetTypeID(property) == CFNumberGetTypeID()) {
        CFNumberGetValue(property, kCFNumberLongType, &value);
    }
    return value;
}

static bool property_starts_with(IOHIDDeviceRef device, CFStringRef key, CFStringRef prefix) {
    CFTypeRef property = IOHIDDeviceGetProperty(device, key);
    return property && CFGetTypeID(property) == CFStringGetTypeID() && CFStringHasPrefix(property, prefix);
}

static bool is_target(IOHIDDeviceRef device, enum transport transport) {
    if (transport == BLUETOOTH) {
        return property_starts_with(device, CFSTR(kIOHIDTransportKey), CFSTR("Bluetooth")) &&
               property_starts_with(device, CFSTR(kIOHIDProductKey), CFSTR("6095"));
    }
    const long vendor = number_property(device, CFSTR(kIOHIDVendorIDKey));
    const long product = number_property(device, CFSTR(kIOHIDProductIDKey));
    if (transport == WIRED) {
        return vendor == 0xfffe && product == 0x0063;
    }
    return (vendor == 0x0c45 && product == 0xfefe) ||
           (vendor == 0xfffe && product == 0x0063);
}

static bool matches(const exchange_t *exchange, const uint8_t *report) {
    switch (exchange->sent[0]) {
        case 0x01:
            return report[0] == 0x01 && report[1] == 0x00 && report[2] != 0x00;
        case 0x70:
            return memcmp(report, diagnostic, sizeof(diagnostic)) == 0 &&
                   report[5] == 4 && memcmp(report + 28, exchange->sent + 28, 4) == 0;
        case 0x11:
            return report[0] == 0x11 && report[1] == 8;
        case 0xFE: {
            static const uint8_t uid[] = {0x1E, 0xC7, 0x04, 0xAD, 0x5B, 0x90, 0x66, 0xD2};
            return memcmp(report + 4, uid, sizeof(uid)) == 0;
        }
        default:
            return false;
    }
}

static void got_report(void *context, IOReturn status, void *sender, IOHIDReportType type, uint32_t report_id, uint8_t *report, CFIndex length) {
    (void)sender;
    (void)type;
    exchange_t *exchange = context;
    if (status != kIOReturnSuccess || report_id != 0 || length < REPORT_SIZE) {
        return;
    }
    if (matches(exchange, report)) {
        memcpy(exchange->reply, report, sizeof(exchange->reply));
        exchange->replied = true;
        CFRunLoopStop(CFRunLoopGetCurrent());
    } else {
        printf("Unmatched input (%ld bytes): %02X %02X %02X %02X\n", length, report[0], report[1], report[2], report[3]);
    }
}

static bool send_query(IOHIDDeviceRef device, exchange_t *exchange, CFIndex output_size) {
    uint8_t output[64] = {0};
    memcpy(output, exchange->sent, sizeof(exchange->sent));
    exchange->replied = false;
    IOReturn sent = IOHIDDeviceSetReport(device, kIOHIDReportTypeOutput, 0, output, output_size);
    if (sent != kIOReturnSuccess) {
        printf("Sending 0x%02X failed: %#x\n", exchange->sent[0], sent);
        return false;
    }
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 2, false);
    return exchange->replied;
}

static uint16_t u16_be(const uint8_t *data) {
    return ((uint16_t)data[0] << 8) | data[1];
}

static void probe_device(const void *object, void *context) {
    probe_t *probe = context;
    IOHIDDeviceRef device = (IOHIDDeviceRef)object;
    if (!is_target(device, probe->transport)) {
        return;
    }
    probe->matching_devices++;
    const long page = number_property(device, CFSTR(kIOHIDPrimaryUsagePageKey));
    const long usage = number_property(device, CFSTR(kIOHIDPrimaryUsageKey));
    const long input_size = number_property(device, CFSTR(kIOHIDMaxInputReportSizeKey));
    const long output_size = number_property(device, CFSTR(kIOHIDMaxOutputReportSizeKey));
    printf("Device %04lX:%04lX, HID %04lX:%04lX, input %ld, output %ld\n",
           number_property(device, CFSTR(kIOHIDVendorIDKey)),
           number_property(device, CFSTR(kIOHIDProductIDKey)),
           page, usage, input_size, output_size);
    if (page != 0xff60 || usage != 0x61 ||
        (input_size != 32 && input_size != 64) || (output_size != 32 && output_size != 64)) {
        return;
    }
    const IOReturn opened = IOHIDDeviceOpen(device, kIOHIDOptionsTypeNone);
    if (opened != kIOReturnSuccess) {
        printf("Could not open Raw HID interface: %#x\n", opened);
        return;
    }

    uint8_t input[64];
    exchange_t exchange = {0};
    memcpy(exchange.sent, diagnostic, sizeof(diagnostic));
    arc4random_buf(exchange.sent + 28, 4);
    IOHIDDeviceRegisterInputReportCallback(device, input, sizeof(input), got_report, &exchange);
    IOHIDDeviceScheduleWithRunLoop(device, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);

    bool has_diagnostic = send_query(device, &exchange, output_size);
    bool expected_path = false;
    if (has_diagnostic) {
        const uint8_t *data = exchange.reply;
        printf("Keyboard reply: mode 0x%02X, wireless path %u, STOP %u, wake flags 0x%02X, STOP entries %u\n",
               data[6], data[23], data[24], data[25], u16_be(data + 26));
        printf("UART Raw requests/replies/ACKs: %u/%u/%u\n", u16_be(data + 7), u16_be(data + 9), u16_be(data + 11));
        expected_path = probe->transport == WIRED ? data[23] == 0 :
                        data[23] == 1 && (probe->transport == RECEIVER ? data[6] == 0x30 : data[6] >= 0x31 && data[6] <= 0x33);
    } else {
        puts("No matching diagnostic reply from the keyboard MCU.");
    }

    memset(exchange.sent, 0, sizeof(exchange.sent));
    exchange.sent[0] = 0x01;
    bool has_protocol = send_query(device, &exchange, output_size);
    exchange.sent[0] = 0x11;
    bool has_layers = send_query(device, &exchange, output_size);
    exchange.sent[0] = 0xFE;
    bool has_vial_id = send_query(device, &exchange, output_size);
    if (has_protocol && has_layers && has_vial_id && (!has_diagnostic || expected_path)) {
        probe->valid_paths++;
        puts("Verified: 6095 Vial UID and all eight layers respond on this path.");
    } else {
        printf("Incomplete verification: protocol %u, expected path %u, layer count %u, Vial UID %u\n",
               has_protocol, has_diagnostic ? expected_path : 0, has_layers, has_vial_id);
    }
    IOHIDDeviceUnscheduleFromRunLoop(device, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(device, kIOHIDOptionsTypeNone);
}

int main(int argc, char **argv) {
    probe_t probe = {0};
    if (argc != 2) {
        fputs("Usage: probe_6095_vial usb|2g4|ble\n", stderr);
        return 2;
    }
    if (strcmp(argv[1], "usb") == 0) {
        probe.transport = WIRED;
    } else if (strcmp(argv[1], "2g4") == 0) {
        probe.transport = RECEIVER;
    } else if (strcmp(argv[1], "ble") == 0) {
        probe.transport = BLUETOOTH;
    } else {
        fputs("Usage: probe_6095_vial usb|2g4|ble\n", stderr);
        return 2;
    }

    IOHIDManagerRef manager = IOHIDManagerCreate(NULL, kIOHIDOptionsTypeNone);
    IOHIDManagerSetDeviceMatching(manager, NULL);
    CFSetRef devices = IOHIDManagerCopyDevices(manager);
    if (devices) {
        CFSetApplyFunction(devices, probe_device, &probe);
        CFRelease(devices);
    }
    CFRelease(manager);
    printf("%u matching HID collection(s), %u verified path(s)\n", probe.matching_devices, probe.valid_paths);
    return probe.valid_paths ? 0 : 1;
}
