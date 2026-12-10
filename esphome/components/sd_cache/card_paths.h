#pragma once

// Where the card is and how its files are named: shared by everything in this component that touches it.

namespace esphome::sd_cache {

inline constexpr const char *BASE_PATH = "/sdcard";
inline constexpr const char *PART_SUFFIX = ".part";
// Plays a cached file by name (sdcache://<key>.<ext>), for cycling through the cache from the device's buttons.
inline constexpr const char *LOCAL_SCHEME = "sdcache://";

}  // namespace esphome::sd_cache
