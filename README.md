# World of Warcraft Discord Rich Presence (Vulkan Layer Edition)

This project provides Discord Rich Presence for World of Warcraft (specifically optimized for the WotLK 3.3.5a client) by utilizing a Vulkan layer that hooks into the game and reads its memory directly.

By moving away from screen pixel-grabbing addons, this Vulkan layer edition offers:
- **Direct Memory Access**: Reads zone, player level, health, target, party, and quest state directly from the client.
- **Window/Screen Agnostic**: Works perfectly in any display mode (windowed, borderless windowed, or full-screen).
- **Extremely Efficient**: Zero overhead from screen grabbing or Python pixel processing.
- **Modular and Customizeable**: Simple JSON configuration (`discord_presence.json`) to adjust templates and display parameters.

## Building

### Prerequisites
- CMake 3.10+
- Vulkan SDK
- C++17 compatible compiler
- Linux (layer compilation is Linux-specific)

### Build Steps
```bash
cd script
mkdir build
cd build
cmake ..
make -j$(nproc)
```
This compiles and produces `libvklayer_understyx_wotlk.so` under `script/build/` which is the Vulkan layer shared library.

## Configuration
You can customize the text, images, and update interval of your Discord Rich Presence via `discord_presence.json`. If it does not exist, a default config file will be generated automatically in your working directory.

Example configuration:
```json
{
    "client_id": "1123581321345589144",
    "details": "{playerName} - Lvl {playerLevel}",
    "state": "{zoneText} ({subZoneText})",
    "large_image": "wotlk_logo",
    "large_text": "WoTLK GUI Vulkan Layer",
    "small_image": "horde",
    "small_text": "HP: {playerHealth}/{playerMaxHealth}",
    "update_interval_seconds": 5
}
```

### Supported Placeholders
- `{playerName}`: Current character name
- `{realmName}`: Connected realm name
- `{zoneText}`: Current zone name
- `{subZoneText}`: Current subzone name
- `{continentName}`: Current continent name
- `{playerHealth}`: Current player health
- `{playerMaxHealth}`: Max player health
- `{playerLevel}`: Current player level
- `{playerPower}`: Current player power (Mana/Rage/Energy)
- `{playerMaxPower}`: Max player power
- `{activeQuestsCount}`: Number of active quests in quest log
- `{numPartyMembers}`: Current number of party members

## Running

Launch the game with the compiled Vulkan layer enabled.

```bash
export VK_LAYER_PATH=/path/to/wow-discord-rpc/script/build
export VK_INSTANCE_LAYERS=VK_LAYER_understyx_WOTLK
wine WoW.exe
```

## LICENSE
The codebase is in the public domain / licensed under the MIT License where applicable.
