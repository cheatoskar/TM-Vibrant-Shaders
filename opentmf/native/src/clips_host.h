// OpenTMF's recorder (clips_get_state, clips_save: PLUGIN-API 8.6b) as clips.h takes it.
#pragma once

#include "clips.h"
#include "opentmf_plugin.h"

namespace tmvs {
namespace clips {

Bridge hostBridge(const OtmfHostApi* host, OtmfPluginHandle plugin); // empty: this OpenTMF has none

} // namespace clips
} // namespace tmvs
