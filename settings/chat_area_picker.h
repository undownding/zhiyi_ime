// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef CXXIME_SETTINGS_CHAT_AREA_PICKER_H_
#define CXXIME_SETTINGS_CHAT_AREA_PICKER_H_

#include "basic_services.h"

namespace cxxime::settings {

// Runs on the Settings window thread. The overlay records two points, never screen pixels.
BasicServices::ChatPick pick_chat_area(void* owner, Config::ChatArea& area);

} // namespace cxxime::settings
#endif
