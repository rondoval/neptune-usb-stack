# neptune_class is the class framework: what every class driver is built on.
#
#   neptune_class.sfd   the class ABI. Nothing opens a neptune_class.library at runtime
#                       (psdAddClass opens each class library by name, and every class
#                       implements the 3 LVO functions itself), so there is no binary: only
#                       its headers are generated, for neptune.library and the classes.
#   class_main.c        the class library skeleton every class compiles (add_neptune_class());
#                       common.h, class_version.h and mui_base.h go with it.
#   common/             the class blocks (cls_*): generic code a class compiles in by naming
#                       it in add_neptune_class(... BLOCKS <name>...). No class type appears
#                       in them.
#   clstest/            the class test suites' shared harness (Python), for the suites in
#                       classes/<class>/tests/.
#
# The headers here are found as "common.h", "mui_base.h" and "common/cls_<block>.h": every
# class has this folder on its include path.

generate_sfd_headers(neptune_class NEPTUNE_CLASS_GEN_DIR)

add_library(neptune_class_headers INTERFACE)
target_include_directories(neptune_class_headers INTERFACE ${NEPTUNE_CLASS_GEN_DIR})
