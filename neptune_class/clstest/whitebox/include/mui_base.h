/*
 *----------------------------------------------------------------------------
 *              class suites: the MUI base accessor, for a whitebox build
 *----------------------------------------------------------------------------
 * Stands in for neptune_class/mui_base.h: the GUI is no fold's business, so
 * there is no MUI base to reach. A class's header defines the two names the
 * real one takes; they are dropped as the real one drops them.
 */
#undef MUI_BASE_USERDATA
#undef MUI_BASE_FIELD
