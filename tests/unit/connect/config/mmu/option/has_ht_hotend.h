#pragma once

// This configuration stands for the CORE One, the HT-capable printer, so the HT tests run here

#define HAS_HT_HOTEND() 1

#ifdef __cplusplus

namespace option {
inline constexpr bool has_ht_hotend = 1;
}

#endif
