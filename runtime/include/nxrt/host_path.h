// SPDX-License-Identifier: GPL-3.0-or-later
// The separator of the host's paths, as a character and as a string literal, for paths the runtime puts together itself.
#pragma once
#ifdef _WIN32
#define NXRT_PATH_SEP "\\"
#else
#define NXRT_PATH_SEP "/"
#endif
namespace nxrt {
constexpr char kPathSep = NXRT_PATH_SEP[0];
}
