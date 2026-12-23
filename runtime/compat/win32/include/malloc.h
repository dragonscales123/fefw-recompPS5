// SPDX-License-Identifier: GPL-3.0-or-later
// <malloc.h> is an #error in the PS5 SDK (as on FreeBSD); what the sources want of it is in <stdlib.h> there.
#pragma once
#if defined(__FreeBSD__) || defined(__PROSPERO__)
#include <stdlib.h>
#else
#include_next <malloc.h>
#endif
