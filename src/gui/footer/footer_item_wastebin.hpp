/**
 * @file footer_item_wastebin.hpp
 * @brief footer item displaying the wastebin fill (INDX: % of capacity, otherwise the dropping count)
 */

#pragma once
#include "ifooter_item.hpp"
#include <option/has_wastebin_fill_tracking.h>

class FooterItemWastebin final : public FooterIconText_IntVal {
    static string_view_utf8 static_makeView(int value);
    static int static_readValue();

#if HAS_WASTEBIN_FILL_TRACKING()
    changed_t updateValue() override;
#endif

public:
    FooterItemWastebin(window_t *parent);
};
