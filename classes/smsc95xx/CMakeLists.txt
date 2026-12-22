# smsc95xx.class - USB Ethernet (SMSC/Microchip LAN95xx) -> usbsmsc95xx.device (SANA-II). Dual
# library, no GUI. See add_neptune_class().
add_neptune_class(smsc95xx BASETYPE NepEthBase
    INCLUDE smsc95xx.class.h SOURCES dev.c DEFINES HAS_LIBOPEN DEPS sana2_headers mui_headers)
