// SPDX-License-Identifier: GPL-3.0-or-later
// What the runtime may ask about the system under the compat layer.
#pragma once
#include <cstddef>
#include <cstdint>
namespace nxwin {
// The unit protection really works in: 4 KiB on Linux, 16 KiB on the PS5. A page watched by its protection must be a whole one of these.
size_t host_page_size();
// The stack [*low, *high) of a thread (a handle of the compat layer, GetCurrentThread() included); false when unknown.
bool thread_stack_bounds(void* thread, uint64_t* low, uint64_t* high);
}
