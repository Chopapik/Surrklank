#pragma once
#include "esp_err.h"
#include "fdd_engine.h"
#include "hdd_engine.h"

// Per-drive FDD select line and HDD coil direction persisted in NVS
// (docs/FIRMWARE.md). Call after
// nvs_flash_init().
namespace drive_settings {
// Missing, unreadable or invalid entries keep fdd::default_select.
void load(fdd::Line (&lines)[fdd::count]);
esp_err_t store(const fdd::Line (&lines)[fdd::count]);
// Drives whose coil is wired the other way round; none when nothing is stored.
hdd::Mask load_hdd_reversed();
esp_err_t store_hdd_reversed(hdd::Mask reversed);
} // namespace drive_settings
