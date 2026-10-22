/**
 * @file footer_item_wastebin.cpp
 */

#include "footer_item_wastebin.hpp"
#include "img_resources.hpp"
#include <guiconfig/GuiDefaults.hpp>
#include <utils/color.hpp>
#if HAS_WASTEBIN_FILL_TRACKING()
    #include <feature/wastebin_watcher/wastebin_watcher.hpp>
#else
    #include <odometer.hpp>
#endif

FooterItemWastebin::FooterItemWastebin(window_t *parent)
    : FooterIconText_IntVal(parent, &img::wastebin_16x16, static_makeView, static_readValue) {
}

#if HAS_WASTEBIN_FILL_TRACKING()
changed_t FooterItemWastebin::updateValue() {
    const changed_t changed = FooterIconText_IntVal::updateValue();
    // Warn (orange) once the wastebin is over 80 % full.
    text.SetTextColor(value > 80 ? COLOR_ORANGE : GuiDefaults::ColorText);
    return changed;
}

int FooterItemWastebin::static_readValue() {
    const uint32_t capacity = WastebinWatcher::instance().capacity();
    if (capacity == 0) {
        return 0;
    }
    return static_cast<int>(WastebinWatcher::instance().fill_level() * 100 / capacity);
}

string_view_utf8 FooterItemWastebin::static_makeView(int value) {
    static char buff[8];
    snprintf(buff, sizeof(buff), "%d%%", value);
    return string_view_utf8::MakeRAM(buff);
}
#else
int FooterItemWastebin::static_readValue() {
    return static_cast<int>(Odometer_s::instance().get_wastebin_droppings());
}

string_view_utf8 FooterItemWastebin::static_makeView(int value) {
    static char buff[8];
    snprintf(buff, sizeof(buff), "%d", value);
    return string_view_utf8::MakeRAM(buff);
}
#endif
