# bthci.class - Bluetooth controllers on USB as units of bthci.device, the transport a Bluetooth host
# stack opens (devices/hcitransport.h, Harald's interface, vendored in include/). Its files are layered
# (bthci.class.c's header has the map); hci_frame.c and hci_ring.c are pure logic, tested by the suite in
# tests/ (tests/run.sh). The task's lifecycle is the class block cls_task, the failed transfers in a row
# cls_failures with cls_clock. PRI -120: never in ROM.
add_neptune_class(bthci BASETYPE NepHciBase PRI -120
    SOURCES hci_unit.c hci_pipes.c hci_requests.c dev.c hci_frame.c hci_ring.c
    BLOCKS clock failures task)
