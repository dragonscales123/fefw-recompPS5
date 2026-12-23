// SPDX-License-Identifier: GPL-3.0-or-later
// In place of src/media/movie_mf.cpp where there is no Media Foundation. That player serves Switch 1 titles only; the movies of Switch 2
// titles go through src/media/movie_vdec.cpp, which every build has.
#include "nxrt/movie.h"

namespace nxrt::media {
const char* const* movie_import_names(size_t* count) {
    if (count) *count = 0;
    return nullptr;
}
bool install_movie_hle() { return false; }
MovieStats movie_stats() { return {}; }
}  // namespace nxrt::media
