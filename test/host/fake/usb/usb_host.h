#pragma once
/* The parts of Espressif's USB host library that src/audio/usb_mic.c uses; test_usb_mic.c plays the host. */
#include "fake.h"
typedef struct fake_client *usb_host_client_handle_t;
typedef struct fake_dev *usb_device_handle_t;
typedef enum { USB_SPEED_LOW, USB_SPEED_FULL, USB_SPEED_HIGH } usb_speed_t;
typedef enum { USB_TRANSFER_STATUS_COMPLETED, USB_TRANSFER_STATUS_ERROR, USB_TRANSFER_STATUS_TIMED_OUT, USB_TRANSFER_STATUS_CANCELED,
    USB_TRANSFER_STATUS_STALL, USB_TRANSFER_STATUS_OVERFLOW, USB_TRANSFER_STATUS_SKIPPED, USB_TRANSFER_STATUS_NO_DEVICE } usb_transfer_status_t;
typedef struct { uint8_t bLength, bDescriptorType; uint16_t wData[]; } usb_str_desc_t;
typedef struct { uint8_t bLength, bDescriptorType; uint16_t wTotalLength; } usb_config_desc_t;
typedef struct { uint16_t idVendor, idProduct; } usb_device_desc_t;
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t d, const usb_device_desc_t **dd);
typedef struct { usb_speed_t speed; uint8_t bMaxPacketSize0; const usb_str_desc_t *str_desc_product; } usb_device_info_t;
typedef struct __attribute__((packed)) { uint8_t bmRequestType, bRequest; uint16_t wValue, wIndex, wLength; } usb_setup_packet_t;
typedef struct { int num_bytes, actual_num_bytes; usb_transfer_status_t status; } usb_isoc_packet_desc_t;
typedef struct usb_transfer_s usb_transfer_t;
struct usb_transfer_s {
    uint8_t *data_buffer; size_t data_buffer_size; int num_bytes, actual_num_bytes;
    usb_device_handle_t device_handle; uint8_t bEndpointAddress; usb_transfer_status_t status;
    void (*callback)(usb_transfer_t *); void *context; int num_isoc_packets; usb_isoc_packet_desc_t isoc_packet_desc[];
};
typedef enum { USB_HOST_CLIENT_EVENT_NEW_DEV, USB_HOST_CLIENT_EVENT_DEV_GONE } usb_host_client_event_t;
typedef struct { usb_host_client_event_t event; union { struct { uint8_t address; } new_dev; struct { usb_device_handle_t dev_hdl; } dev_gone; }; } usb_host_client_event_msg_t;
typedef struct { int intr_flags; struct { uint32_t nptx_fifo_lines, ptx_fifo_lines, rx_fifo_lines; } fifo_settings_custom; } usb_host_config_t;
typedef struct { bool is_synchronous; int max_num_event_msg; struct { void (*client_event_callback)(const usb_host_client_event_msg_t *, void *); void *callback_arg; } async; } usb_host_client_config_t;
typedef struct { int num_devices, num_clients; } usb_host_lib_info_t;
static inline esp_err_t usb_host_lib_info(usb_host_lib_info_t *i) { i->num_devices = i->num_clients = 0; return 0; }
esp_err_t usb_host_install(const usb_host_config_t *c);
esp_err_t usb_host_lib_handle_events(TickType_t t, uint32_t *f);
esp_err_t usb_host_client_register(const usb_host_client_config_t *c, usb_host_client_handle_t *h);
esp_err_t usb_host_client_handle_events(usb_host_client_handle_t h, TickType_t t);
esp_err_t usb_host_client_unblock(usb_host_client_handle_t h);
esp_err_t usb_host_device_open(usb_host_client_handle_t h, uint8_t addr, usb_device_handle_t *d);
esp_err_t usb_host_device_close(usb_host_client_handle_t h, usb_device_handle_t d);
esp_err_t usb_host_device_info(usb_device_handle_t d, usb_device_info_t *i);
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t d, const usb_config_desc_t **c);
esp_err_t usb_host_interface_claim(usb_host_client_handle_t h, usb_device_handle_t d, uint8_t i, uint8_t alt);
esp_err_t usb_host_interface_release(usb_host_client_handle_t h, usb_device_handle_t d, uint8_t i);
esp_err_t usb_host_endpoint_halt(usb_device_handle_t d, uint8_t ep);
esp_err_t usb_host_endpoint_flush(usb_device_handle_t d, uint8_t ep);
esp_err_t usb_host_endpoint_clear(usb_device_handle_t d, uint8_t ep);
esp_err_t usb_host_transfer_alloc(size_t n, int packets, usb_transfer_t **t);
esp_err_t usb_host_transfer_free(usb_transfer_t *t);
esp_err_t usb_host_transfer_submit(usb_transfer_t *t);
esp_err_t usb_host_transfer_submit_control(usb_host_client_handle_t h, usb_transfer_t *t);
