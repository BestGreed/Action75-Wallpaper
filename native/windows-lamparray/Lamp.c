#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>
#include "BridgeProtocol.h"

typedef UCHAR uint8_t;
#define PROGMEM
#include "LampArrayReportDescriptor.h"
#undef PROGMEM

static const GUID BridgeInterface = ACTION75_INTERFACE_FIELDS;
static const GUID LampContainer = {0x90333397, 0x5a56, 0x4e31, {0x81, 0x56, 0xaa, 0xb6, 0x2d, 0x53, 0x24, 0xf8}};

#pragma pack(push, 1)
typedef struct {
    UCHAR id;
    USHORT count;
    ULONG width, height, depth, kind, interval;
} ArrayReport;
typedef struct {
    UCHAR id;
    USHORT lamp;
    ULONG x, y, z, latency, purpose;
    UCHAR red, green, blue, intensity, programmable, binding;
} LampReport;
#pragma pack(pop)
C_ASSERT(sizeof(ArrayReport) == 23);
C_ASSERT(sizeof(LampReport) == 29);

typedef struct {
    VHFHANDLE vhf;
    // Low 9 bits hold intensity or standby. Upper bits track ownership changes.
    volatile LONG state;
} DeviceContext;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DeviceContext, ContextOf);

static void SetLevel(DeviceContext* context, LONG level, BOOLEAN ownership) {
    LONG before, next;
    do {
        before = InterlockedCompareExchange(&context->state, 0, 0);
        if (ownership) {
            if (level == ACTION75_STANDBY && (before & 511) == ACTION75_STANDBY) return;
            if (level != ACTION75_STANDBY && (before & 511) != ACTION75_STANDBY) return;
            next = (LONG)(((ULONG)before + 512u) & ~511u) | level;
        } else {
            // A complete frame also allows hosts that omit the initial control report.
            next = (before & ~511) | level;
        }
    } while (InterlockedCompareExchange(&context->state, next, before) != before);
}

static NTSTATUS ReadFeature(HID_XFER_PACKET* packet) {
    const ArrayReport array = {1, 1, 150000, 55000, 1000, 4, 30000}; // Peripheral
    const LampReport lamp = {3, 0, 75000, 27500, 0, 30000, 2, 255, 255, 255, 1, 1, 0}; // Accent
    const void* data;
    ULONG size;
    switch (packet->reportId) {
    case 1: data = &array; size = sizeof(array); break;
    case 3: data = &lamp; size = sizeof(lamp); break;
    default: return STATUS_NOT_SUPPORTED;
    }
    if (packet->reportBufferLen < size) return STATUS_BUFFER_TOO_SMALL;
    RtlZeroMemory(packet->reportBuffer, packet->reportBufferLen);
    RtlCopyMemory(packet->reportBuffer, data, size);
    return STATUS_SUCCESS;
}

static UCHAR BrightnessFromColor(const UCHAR* rgb) {
    UCHAR highest = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
    return highest > rgb[2] ? highest : rgb[2];
}

static NTSTATUS WriteFeature(DeviceContext* context, HID_XFER_PACKET* packet) {
    const UCHAR* b = packet->reportBuffer;
    const ULONG size = packet->reportBufferLen;
    if (size == 0 || b[0] != packet->reportId) return STATUS_INVALID_PARAMETER;
    switch (packet->reportId) {
    case 2:
        return size >= 3 && b[1] == 0 && b[2] == 0 ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
    case 4:
        if (size < 51 || b[1] > 8) return STATUS_INVALID_PARAMETER;
        if (b[1] == 1 && b[3] == 0 && b[4] == 0) SetLevel(context, BrightnessFromColor(b + 19), FALSE);
        else if (b[1] != 0) return STATUS_INVALID_PARAMETER;
        break;
    case 5:
        if (size < 10 || b[2] || b[3] || b[4] || b[5]) return STATUS_INVALID_PARAMETER;
        SetLevel(context, BrightnessFromColor(b + 6), FALSE);
        break;
    case 6:
        if (size < 2 || b[1] > 1) return STATUS_INVALID_PARAMETER;
        if (b[1]) SetLevel(context, ACTION75_STANDBY, TRUE);
        // Wait for the first frame before exposing a new target to the bridge.
        break;
    default: return STATUS_NOT_SUPPORTED;
    }
    return STATUS_SUCCESS;
}

static EVT_VHF_ASYNC_OPERATION GetFeature;
static VOID GetFeature(PVOID context, VHFOPERATIONHANDLE operation, PVOID unused, PHID_XFER_PACKET packet) {
    UNREFERENCED_PARAMETER(context);
    UNREFERENCED_PARAMETER(unused);
    VhfAsyncOperationComplete(operation, ReadFeature(packet));
}

static EVT_VHF_ASYNC_OPERATION SetFeature;
static VOID SetFeature(PVOID context, VHFOPERATIONHANDLE operation, PVOID unused, PHID_XFER_PACKET packet) {
    UNREFERENCED_PARAMETER(unused);
    VhfAsyncOperationComplete(operation, WriteFeature(context, packet));
}

static EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL QueryLevel;
static VOID QueryLevel(WDFQUEUE queue, WDFREQUEST request, size_t outputLength, size_t inputLength, ULONG control) {
    LONG* output;
    NTSTATUS status;
    UNREFERENCED_PARAMETER(outputLength);
    UNREFERENCED_PARAMETER(inputLength);
    if (control != IOCTL_ACTION75_LEVEL) {
        WdfRequestComplete(request, STATUS_INVALID_DEVICE_REQUEST);
        return;
    }
    status = WdfRequestRetrieveOutputBuffer(request, sizeof(LONG), (PVOID*)&output, NULL);
    if (NT_SUCCESS(status)) {
        DeviceContext* context = ContextOf(WdfIoQueueGetDevice(queue));
        *output = InterlockedCompareExchange(&context->state, 0, 0);
    }
    WdfRequestCompleteWithInformation(request, status, NT_SUCCESS(status) ? sizeof(LONG) : 0);
}

static EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT StartLamp;
static NTSTATUS StartLamp(WDFDEVICE device) {
    DeviceContext* context = ContextOf(device);
    return VhfStart(context->vhf);
}

static EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP StopLamp;
static VOID StopLamp(WDFDEVICE device) {
    DeviceContext* context = ContextOf(device);
    if (context->vhf) {
        VhfDelete(context->vhf, TRUE);
        context->vhf = NULL;
    }
}

static EVT_WDF_DRIVER_DEVICE_ADD AddDevice;
static NTSTATUS AddDevice(WDFDRIVER driver, PWDFDEVICE_INIT init) {
    WDF_OBJECT_ATTRIBUTES attributes;
    WDFDEVICE device;
    WDF_PNPPOWER_EVENT_CALLBACKS events;
    WDF_IO_QUEUE_CONFIG queue;
    VHF_CONFIG config;
    NTSTATUS status;
    UNREFERENCED_PARAMETER(driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&events);
    events.EvtDeviceSelfManagedIoInit = StartLamp;
    events.EvtDeviceSelfManagedIoCleanup = StopLamp;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &events);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, DeviceContext);
    status = WdfDeviceCreate(&init, &attributes, &device);
    if (!NT_SUCCESS(status)) return status;
    status = WdfDeviceCreateDeviceInterface(device, &BridgeInterface, NULL);
    if (!NT_SUCCESS(status)) return status;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queue, WdfIoQueueDispatchSequential);
    queue.EvtIoDeviceControl = QueryLevel;
    status = WdfIoQueueCreate(device, &queue, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) return status;
    DeviceContext* context = ContextOf(device);
    context->state = ACTION75_STANDBY;
    VHF_CONFIG_INIT(&config, WdfDeviceWdmGetDeviceObject(device),
                    sizeof(LampArrayReportDescriptor), (PUCHAR)LampArrayReportDescriptor);
    config.ContainerID = LampContainer;
    config.VhfClientContext = context;
    config.EvtVhfAsyncOperationGetFeature = GetFeature;
    config.EvtVhfAsyncOperationSetFeature = SetFeature;
    return VhfCreate(&config, &context->vhf);
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry) {
    WDF_DRIVER_CONFIG config;
    WDF_DRIVER_CONFIG_INIT(&config, AddDevice);
    return WdfDriverCreate(driver, registry, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}
