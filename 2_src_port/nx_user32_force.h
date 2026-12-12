/* nx_user32_force.h - forced include for the overlay and loader targets.
 *
 * windows.h must be parsed before the nx_ macros rename the USER32 exports;
 * the include guard makes the source's own windows.h include a no-op and the
 * macros then cover every call site in the translation unit.
 */
#ifndef NX_USER32_FORCE_H
#define NX_USER32_FORCE_H

/* winsock2.h before windows.h: windows.h would otherwise pull the legacy
 * winsock.h and the source's own winsock2.h then redefines its structs. */
#include <winsock2.h>
#include <windows.h>
#include "nx_user32.h"
#include "nx_str.h"

#endif
