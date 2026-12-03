# bthci.class - Bluetooth controllers on USB as units of bthci.device, the transport a Bluetooth host
# stack opens (devices/hcitransport.h, Harald's interface, vendored in include/). It takes the place of
# bluetooth.class and its usbbluetooth.device. Its files are layered (bthci.class.c's header has the map);
# hci_frame.c and hci_ring.c are pure logic, tested by the suite in tests/ (tests/run.sh). The task's
# lifecycle is the class block cls_task. PRI -120: never in ROM.
add_neptune_class(bthci BASETYPE NepHciBase PRI -120
    SOURCES hci_unit.c hci_pipes.c hci_requests.c dev.c hci_frame.c hci_ring.c
    BLOCKS task)
