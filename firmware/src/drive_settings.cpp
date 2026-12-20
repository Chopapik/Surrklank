#include "drive_settings.h"
#include "nvs.h"

namespace {
constexpr const char *storage = "surrklank";
constexpr const char *select_key = "select";
constexpr const char *hdd_reversed_key = "hdd_reversed";
constexpr const char *hdd_free_key = "hdd_free";
constexpr const char *lsm_drive_key = "lsm_drive";
} // namespace

void drive_settings::load(fdd::Line (&lines)[fdd::count]) {
    for (auto &line : lines)
        line = fdd::default_select;
    nvs_handle_t handle;
    if (nvs_open(storage, NVS_READONLY, &handle) != ESP_OK)
        return;
    uint8_t stored[fdd::count];
    size_t size = sizeof(stored);
    if (nvs_get_blob(handle, select_key, stored, &size) == ESP_OK && size == sizeof(stored))
        for (int i = 0; i < fdd::count; ++i) {
            const auto line = static_cast<fdd::Line>(stored[i]);
            if (fdd::is_select(line))
                lines[i] = line;
        }
    nvs_close(handle);
}

esp_err_t drive_settings::store(const fdd::Line (&lines)[fdd::count]) {
    uint8_t stored[fdd::count];
    for (int i = 0; i < fdd::count; ++i)
        stored[i] = static_cast<uint8_t>(lines[i]);
    nvs_handle_t handle;
    esp_err_t error = nvs_open(storage, NVS_READWRITE, &handle);
    if (error != ESP_OK)
        return error;
    error = nvs_set_blob(handle, select_key, stored, sizeof(stored));
    if (error == ESP_OK)
        error = nvs_commit(handle);
    nvs_close(handle);
    return error;
}

namespace {
hdd::Mask load_mask(const char *key) {
    nvs_handle_t handle;
    if (nvs_open(storage, NVS_READONLY, &handle) != ESP_OK)
        return 0;
    uint8_t stored = 0;
    if (nvs_get_u8(handle, key, &stored) != ESP_OK)
        stored = 0;
    nvs_close(handle);
    return stored;
}
esp_err_t store_mask(const char *key, hdd::Mask mask) {
    nvs_handle_t handle;
    esp_err_t error = nvs_open(storage, NVS_READWRITE, &handle);
    if (error != ESP_OK)
        return error;
    error = nvs_set_u8(handle, key, mask);
    if (error == ESP_OK)
        error = nvs_commit(handle);
    nvs_close(handle);
    return error;
}
} // namespace

hdd::Mask drive_settings::load_hdd_reversed() {
    return load_mask(hdd_reversed_key);
}
esp_err_t drive_settings::store_hdd_reversed(hdd::Mask reversed) {
    return store_mask(hdd_reversed_key, reversed);
}
hdd::Mask drive_settings::load_hdd_free() {
    return load_mask(hdd_free_key);
}
esp_err_t drive_settings::store_hdd_free(hdd::Mask free) {
    return store_mask(hdd_free_key, free);
}

lsm::Drive drive_settings::load_lsm_drive() {
    nvs_handle_t handle;
    if (nvs_open(storage, NVS_READONLY, &handle) != ESP_OK)
        return lsm::Drive::wave;
    uint8_t stored = 0;
    if (nvs_get_u8(handle, lsm_drive_key, &stored) != ESP_OK)
        stored = 0;
    nvs_close(handle);
    return stored == uint8_t(lsm::Drive::full) ? lsm::Drive::full : lsm::Drive::wave;
}

esp_err_t drive_settings::store_lsm_drive(lsm::Drive drive) {
    nvs_handle_t handle;
    esp_err_t error = nvs_open(storage, NVS_READWRITE, &handle);
    if (error != ESP_OK)
        return error;
    error = nvs_set_u8(handle, lsm_drive_key, uint8_t(drive));
    if (error == ESP_OK)
        error = nvs_commit(handle);
    nvs_close(handle);
    return error;
}
