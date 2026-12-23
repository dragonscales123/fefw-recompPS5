// SPDX-License-Identifier: GPL-3.0-or-later
// Tests that look at the protection of single 4 KiB pages cannot hold where the host protects larger ones (the PS5: 16 KiB, or a Linux build
// run with NXWIN_HOST_PAGE=16384): a page is accessible as long as any page of its host page is.
#pragma once
#include <cstdint>

#include "test_framework.h"
#ifndef _WIN32
#include "nxwin_host.h"
inline uint64_t test_host_page() { return nxwin::host_page_size(); }
#else
inline uint64_t test_host_page() { return 4096; }
#endif
#define NEEDS_4K_HOST_PAGES()                                                         \
    do {                                                                              \
        if (test_host_page() != 4096) {                                               \
            ::nxtest::skip("looks at the protection of single 4 KiB pages");          \
            return;                                                                   \
        }                                                                             \
    } while (0)
