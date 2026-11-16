# rndis.class - USB RNDIS (Windows/phone tethering) -> usbrndis.device (SANA-II). Dual library, no
# GUI; +if_urndis.c (the BSD-derived RNDIS core). See add_neptune_class().
add_neptune_class(rndis BASETYPE NepEthBase
    SOURCES dev.c if_urndis.c DEPS sana2_headers mui_headers)
# -lnix: the C library's memmove() (a split RNDIS message's tail is slid down over itself to
# the head of the carry buffer) rests on a block copy that lives there. Nothing else is taken
# from it. usbvideo and the VHI driver do the same.
target_link_libraries(rndis_class PRIVATE
    -Wl,--start-group -lc -lnix -lgcc -Wl,--end-group)
