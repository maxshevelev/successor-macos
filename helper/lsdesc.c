#include <stdio.h>
#include <libusb.h>
int main(void){
  libusb_context *c; libusb_init(&c);
  libusb_device_handle *h = libusb_open_device_with_vid_pid(c, 0x2a2d, 0x2019);
  libusb_device **list; ssize_t n = libusb_get_device_list(c, &list);
  for (ssize_t i = 0; i < n; i++) {
    struct libusb_device_descriptor d; libusb_get_device_descriptor(list[i], &d);
    if (d.idVendor != 0x2a2d || d.idProduct != 0x2019) continue;
    printf("device: bcdUSB %04x class %02x/%02x/%02x mps0 %u bcdDevice %04x iMan %u iProd %u iSer %u nConf %u speed %d\n",
      d.bcdUSB, d.bDeviceClass, d.bDeviceSubClass, d.bDeviceProtocol, d.bMaxPacketSize0, d.bcdDevice,
      d.iManufacturer, d.iProduct, d.iSerialNumber, d.bNumConfigurations, libusb_get_device_speed(list[i]));
    for (int ci = 0; ci < d.bNumConfigurations; ci++) {
      struct libusb_config_descriptor *cfg; if (libusb_get_config_descriptor(list[i], ci, &cfg)) continue;
      printf(" config %u: wTotalLength %u nIf %u attr %02x maxpower %u\n", cfg->bConfigurationValue, cfg->wTotalLength, cfg->bNumInterfaces, cfg->bmAttributes, cfg->MaxPower);
      for (int ii = 0; ii < cfg->bNumInterfaces; ii++)
        for (int ai = 0; ai < cfg->interface[ii].num_altsetting; ai++) {
          const struct libusb_interface_descriptor *id = &cfg->interface[ii].altsetting[ai];
          printf("  if %u alt %u: class %02x/%02x/%02x nEp %u\n", id->bInterfaceNumber, id->bAlternateSetting, id->bInterfaceClass, id->bInterfaceSubClass, id->bInterfaceProtocol, id->bNumEndpoints);
          for (int e = 0; e < id->bNumEndpoints; e++) {
            const struct libusb_endpoint_descriptor *ep = &id->endpoint[e];
            static const char *t[] = {"control","isoch","bulk","interrupt"};
            printf("   ep %02x %s %s mps %u interval %u\n", ep->bEndpointAddress, (ep->bEndpointAddress & 0x80) ? "IN " : "OUT", t[ep->bmAttributes & 3], ep->wMaxPacketSize, ep->bInterval);
          }
        }
      libusb_free_config_descriptor(cfg);
    }
  }
  printf("open: %s\n", h ? "ok" : "failed");
  if (h) libusb_close(h);
  libusb_free_device_list(list, 1); libusb_exit(c); return 0;
}
