# KX Trainer Free

**This is the free, open-source version of KX Trainer. For the full-featured premium version with advanced tools and support, please visit our official website: [kxtools.xyz](https://kxtools.xyz)**

---

KX Trainer Free is a simple game utility for Guild Wars 2 that we've decided to make open-source. The code has evolved since its origin in 2018, and we believe in transparency for tools like this.

[➡️ Download the Latest Release](https://github.com/Krixx1337/KX-Trainer-Free/releases/latest)

> **Disclaimer:** This tool is provided for educational purposes. Users are responsible for using this tool in compliance with all applicable terms of service. Use responsibly and at your own risk.

![KX Trainer Free GUI](./images/kx_trainer_free_imgui_v3.png)

## Why Open-Source?

We believe transparency is important, especially for game tools. KX Trainer Free has been around for a while, and opening it up allows the community to see how it works, learn from it, or contribute.

While our main development efforts focus on the advanced features in our **[premium tools available at kxtools.xyz](https://kxtools.xyz)**, KX Trainer Free will be actively maintained to ensure it remains functional after Guild Wars 2 updates and to fix critical bugs. New features exclusive to the premium version will not be added here. We hope the community finds this base useful and potentially builds upon it.

## A Little History

Originating as a hobby project in 2018, KX Trainer Free has evolved significantly. The codebase has recently been refactored into an in-game overlay (DLL injection) to improve structure, clarity, and maintainability.

## Contributions

We welcome contributions! Pull requests for **bug fixes**, **compatibility updates** following game patches, or **code improvements** are highly encouraged. While new features mirroring the paid version won't be merged, community-driven additions that fit the scope of the free trainer are welcome for discussion. Your input is valuable in keeping this tool functional for everyone.

## How to Use

KX Trainer Free is a C++ project for Windows. It injects into Guild Wars 2 as a DLL and draws an in-game menu overlay.

### Prerequisites
- **CMake 3.28+** and **Ninja**
- **Visual Studio 2026** with **Desktop development with C++**, or **Build Tools 2026** with **C++ build tools** (MSVC **v145** toolset)

### Build Instructions

1.  **Clone the Repository**:
    Open your terminal or Git Bash, and clone the repository:
    ```bash
    git clone https://github.com/Krixx1337/KX-Trainer-Free.git
    ```

2.  **Build** from the repository root:
    ```bash
    cmake --preset release
    cmake --build --preset release
    ```

    Outputs are written to `bin/Release/` (`KX-Trainer-Free.dll` and `KXTrainerInject.exe`). Use `--preset debug` for a Debug build (`bin/Debug/`).

### Running

1.  Start Guild Wars 2 and load into the game world.
2.  Run `KXTrainerInject.exe` from `bin/Release/` (keep the DLL in the same folder).
3.  Press **Insert** to toggle the menu. The interface has six tabs in Simplified Chinese. Open **点灯助手** for lanterns or **资源与宝箱** for gathering nodes, chests, and mirrors. In **快捷键** (Hotkeys), choose **应用推荐键位** for the suggested bindings. The English configuration keys are preserved for existing profiles. Settings are saved to `config.json` alongside the binaries.

### Resource Nodes (optional data)

The **资源与宝箱** tab teleports to known gathering spawn points on the current map. It reads `nodes/maps/<mapId>.json` next to the DLL and does not modify any game files. The shipped data covers flax (Tangled Depths, Verdant Brink, Bloodstone Fen, Draconis Mons), rich ore (core Tyria, Verdant Brink, Jahai Bluffs), Janthir Wilds gathering routes (Lowland Shore: honey flower and lowland pine sapling; Mistburned Barrens: titan heatstone and mursaat obsidian), Visions of Eternity magic mirrors and obscured chests, Bjora Marches essence chests, Eternal Ice and Norn chests, and Pact Supply Network agents.

The tab also lists every map that has node data, including its map ID, node count and type breakdown. Selecting another map shows its points as a read-only preview; teleport buttons are enabled only for the map your character is currently in, because the game only accepts coordinates for the active map. Use **回到当前地图** to return to the live map.

**Greater Arcane Chests (大型秘法宝箱)** are listed in the same window. The three Secrets of the Obscure maps contain 29 candidate locations.

| Map | ID | Locations |
| --- | ---: | ---: |
| Skywatch Archipelago | 1510 | 12 |
| Amnytas | 1517 | 8 |
| Inner Nayos | 1526 | 9 |

Choose **大型秘法宝箱** in the **类型** filter to show only these chests. An asterisk marks a position found in only one of the two chest packs. Some chests have multiple possible spawn locations. The list does not detect which chests are present or open them. Each **传送** click selects one destination on the current map.

### Visions of Eternity: magic mirrors and obscured chests

The same window lists the four Castora maps of **永恒愿景** (Visions of Eternity). Choose **魔镜**, **大型隐秘宝箱**, **中型隐秘宝箱** or **隐秘宝箱（未分级）** in the **类型** filter.

| Map | ID | Mirrors | Large chests | Medium chests | Unclassified chests |
| --- | ---: | ---: | ---: | ---: | ---: |
| 星光林地 (Starlit Weald) | 1593 | 10 | 4 | 12 | - |
| 船难海岸 (Shipwreck Strand) | 1595 | 9 | 4 | 10 | - |
| 永恒花园 (Eternity's Garden) | 1622 | 9 | 1 | 20 | - |
| 魔泉空洞 (Leyspring Hollows) | 1633 | 6 | - | - | 23 |

Mirrors and chests only appear after completing the in-game mirror minigame, and a chest may fail to spawn until the mirror is solved again. The points are candidate spawn locations, not live detection. Chest sizes in 魔泉空洞 are not recorded by the available marker packs, so those points are grouped as **隐秘宝箱（未分级）**.

### 波卓拉边境：精华宝箱与永恒之冰

The same window lists **波卓拉边境** (Bjora Marches, map 1343). The **类型** filter separates the three essence chests and the harvestable Eternal Ice nodes.

| Type | Points |
| --- | ---: |
| 坚韧宝箱 (Resilience) | 12 |
| 勇气宝箱 (Valor) | 12 |
| 警惕宝箱 (Vigilance) | 12 |
| 永恒之冰节点 (Eternal Ice) | 76 |

Essence chests require the matching essence to open. The data comes from Tekkit's marker pack; positions are candidate spawn points and have not been verified in game. The pack's additional E2 markers are merged with the named locations.

### 波卓拉边境：诺恩宝箱

The same map also contains Tekkit's **诺恩宝箱** (Norn chests) category. The **类型** filter shows them as **诺恩宝箱**.

| Type | Points |
| --- | ---: |
| 固定诺恩宝箱 | 11 |
| 诺恩宝箱 E2 候选点 | 51 |

The eleven named chests (艾斯吉遗产, 南部山脉, 冰霜通道, 斯瓦尼亚之子营地) are fixed locations. The E2 entry contains 52 candidate spawn points for the eastern Norn chest; one pair within five metres was merged, leaving 51. An E2 candidate may be empty. Positions have not been verified in game.

### 契约团补给网络

The **契约团探员** (Pact Supply Network agents) type covers 42 vendor positions on 28 maps. Each agent is available only on its weekday; the weekday is included in the point name, for example **契约团探员（周一）01**.

Tekkit's pack also contains route start signs and "next agent" navigation markers. Those are not exported as separate points, because they are route aids rather than vendors. The map files therefore contain 42 agent positions, not the pack's 119 raw Pact markers. Agents sell the daily Pact supplies; they are not gathering nodes.

The files under `data/nodes` were generated from Tekkit's, Lady Elyssa's and Assumine's TacO marker packs. See `data/nodes/README.txt` for attribution and caveats. A node may be absent, on a respawn timer, or already harvested by the current character. Landing positions have not been verified in game. **落点抬高 1 单位** adds one unit of height if a destination is inside terrain.

## Contact & Community

For any questions or support, feel free to join our [Discord server](https://discord.gg/z92rnB4kHm).

Explore all our Guild Wars 2 projects and the premium KX Trainer at **[kxtools.xyz](https://kxtools.xyz)**.
