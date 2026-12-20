#pragma once
#include "esp_err.h"
#include "fdd_engine.h"
#include "hdd_engine.h"
#include "lsm_engine.h"

// Per-drive FDD select line, HDD coil direction and rubber, and LSM coil drive persisted in NVS
// (docs/FIRMWARE.md). Call after
// nvs_flash_init().
namespace drive_settings {
// Missing, unreadable or invalid entries keep fdd::default_select.
void load(fdd::Line (&lines)[fdd::count]);
esp_err_t store(const fdd::Line (&lines)[fdd::count]);
// Drives whose coil is wired the other way round; none when nothing is stored.
hdd::Mask load_hdd_reversed();
esp_err_t store_hdd_reversed(hdd::Mask reversed);
// Drives without a rubber band (two-way tone); none when nothing is stored.
hdd::Mask load_hdd_free();
esp_err_t store_hdd_free(hdd::Mask free);
// LSM coil drive for every tone; wave when nothing valid is stored.
lsm::Drive load_lsm_drive();
esp_err_t store_lsm_drive(lsm::Drive drive);
} // namespace drive_settings
