#include <stdio.h>
#include <libusb.h>
int main(void){
  libusb_context *c; libusb_init(&c);
  libusb_device_handle *h = libusb_open_device_with_vid_pid(c, 0x2a2d, 0x2019);
  if(!h){puts("open failed (busy? helper running)");return 1;}
  unsigned char b[1024]; int r = libusb_get_descriptor(h, LIBUSB_DT_CONFIG, 0, b, sizeof b);
  printf("get_descriptor(1024) -> %d:", r); for(int i=0;i<r && i<40;i++) printf(" %02x", b[i]); puts("");
  r = libusb_get_descriptor(h, LIBUSB_DT_CONFIG, 0, b, 32);
  printf("get_descriptor(32)   -> %d:", r); for(int i=0;i<r && i<40;i++) printf(" %02x", b[i]); puts("");
  libusb_close(h); libusb_exit(c); return 0;
}
