// SPDX-License-Identifier: GPL-3.0-or-later
// In place of src/services/audio_devices.cpp where there is no Windows: the system plays on the output it chose, the one there is.
#include <string>
#include <vector>

#include "nxrt/audio_sink.h"

namespace nxrt::audio {
std::wstring default_output_id() { return L"default"; }
std::vector<OutputDevice> list_output_devices() {
    OutputDevice d;
    d.id = L"default";
    d.name = "System output";
    d.is_default = true;
    return {d};
}
}  // namespace nxrt::audio
