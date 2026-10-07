#pragma once

#include <option/has_xbuddy_extension.h>
#include <option/xl_enclosure_support.h>
#include <printers.h>

#undef HAS_XBUDDY_EXTENSION
#define HAS_XBUDDY_EXTENSION() 0

#undef XL_ENCLOSURE_SUPPORT
#define XL_ENCLOSURE_SUPPORT() 1

#undef PRINTER_IS_PRUSA_COREONE
#define PRINTER_IS_PRUSA_COREONE() 0

#undef PRINTER_IS_PRUSA_COREONEL
#define PRINTER_IS_PRUSA_COREONEL() 0

#undef PRINTER_IS_PRUSA_XL
#define PRINTER_IS_PRUSA_XL() 1

#include <bsod/bsod.h>
