# Player Status Modifier CDAL Preview 2.50

**Partial compatibility on Steam 1.0.0.4090.** The Release build reproduces Preview 2.50 for Steam 2.07.01 (1.0.0.4014). The game update changes several native checks. The existing ASI keeps those paths off.

| Check | Result on 1.0.0.4090 |
| --- | --- |
| Published CDAL requirements | 200 of 200 distinct IDs available across 30 features |
| Offline CTest suite | 10 of 10 passed, including configuration, CMM, inventory and ownership policy |
| Actor, Health, damage and recovery | Startup checks passed. The separate HP instruction and branch test passed. |
| Stamina and Spirit | Both paths, gauge hooks and the Spirit recovery lockout registered. |
| Grounded Force Palm | The native action and server debit hooks registered with simulated Combat Evolved presence. The test skips this path by default. |
| Ship healing | Hooks registered. The fixture has no occupied ship or live Health event. |
| Inventory gain | Disabled. The native storage planner failed validation. Storage, world pickups, catches and shop delivery depend on it. |
| Oxygen | Disabled. The Breath callback layout needs verification for this executable. |
| Mount controls | Disabled. The unmounted reserve ownership check failed. Some read-only diagnostics still register. |
| Blackstar village and roof | Both checks refused. The roof path still expects the older summon frame. |

The inventory failure occurs on the stock image without a second mod. Neither the planner nor the holder function matches an accepted body in [the inventory contract](source/src/inventory_public_contract.h). The earlier Kaehotic Creation load-order tests apply to 4014. Revalidate the transfer, inventory and settlement relationships before accepting a new profile.

The startup probe exercises registration. Gameplay, gauge timing, item counts and live protection still need in-game tests. See [the feature list](features.json) and [the test sources](verification/).

## Source history

Preview 2.50 added support for a verified shared inventory holder with Kaehotic Creation. This publication adds a mapped startup diagnostic, portable SDK selection and a public ID check. The optional development log backup now uses a relative directory beside the log. That code is disabled in the reproduced Release build.

Original [Player Status Modifier](https://github.com/Orcax-1399/CrimsonDesert-player-status-modifier) by Orcax1399. The version resource credits NattKh and contributors. CDAL preview maintained by sreerajjay.

## Build and check

This folder contains source and tests. The original standalone trees remain separate. Use Windows x64, Visual Studio 2026 with the C++ workload, and the [official CDAL SDK 0.9.1](https://github.com/cdal-dev/CDAL/releases/tag/v0.9.1). The reference build used MSVC 19.52.37032, Windows SDK 10.0.26100.0 and CMake 4.3.1. See [SDK input hashes](sdk-inputs.sha512) and [source checksums](checksums.sha512).

Run these commands in PowerShell from this `cdal` directory. Set `CDAL_SDK` to the extracted SDK, `GAME_BIN` to the game's bin64 folder, and `CATALOG` to the full path of the matching official .cdal file. Use a new build directory. Keep catalog snapshots separate when comparing releases.

```powershell
cmake -S source -B build -G "Visual Studio 18 2026" -A x64 -DPSM_BUILD_TESTS=ON
cmake --build build --config Release --parallel 5
Get-FileHash .\build\Release\player-status-modifier-cdal-preview.asi
Copy-Item -LiteralPath "$env:GAME_BIN\cdal.dll" -Destination .\build\Release
ctest --test-dir build -C Release --output-on-failure
```

The reproduced `player-status-modifier-cdal-preview.asi` has SHA-256 `84d8ec0ca99f6d31670a17e2ac2cc1d8416d21ca47bbab0e6821c576d3dd8add`. The test executables use the installed official runtime copied into the build directory. For the optional ID check, use Python with `pefile` and the SDK's `cdal_tools`. Run only against a trusted local game executable.

```powershell
$env:PYTHONPATH = "$env:CDAL_SDK\python"
$image = Join-Path $env:GAME_BIN 'CrimsonDesert.exe'
$data = (New-Item -ItemType Directory -Path .\build\CDAL).FullName
$db = (Copy-Item -LiteralPath $env:CATALOG -Destination $data -PassThru).FullName
python -B .\verification\check_ids.py $image $db .\features.json
python -B .\verification\damage-native-witnesses.py $image $db
.\build\Release\mapped-startup-test.exe $image $data
.\build\Release\mapped-startup-test.exe $image $data --combat-present
```

The startup test returns 1 when any reported requirement fails and 2 on a setup error. The optional flag simulates a module presence query only. No third-party ASI or live INI is loaded.

## Verification inputs on 23 December 2026

The installed catalog and the [December 22 data release](https://github.com/cdal-dev/CDAL/releases/tag/data-1.0.0.4090) gave the same results for this source. Both catalogs match the executable timestamp and image size. Tests ran in isolated processes with private data directories. No game session was launched.

| Input | SHA-256 |
| --- | --- |
| Steam CrimsonDesert.exe 1.0.0.4090 | `0b51531ccd56e3699c6aee3101171ca3379a506ed5857308c35d35fb7859fe1e` |
| CDAL runtime 0.10.0 | `b9feb3c899110b9e6b9fbd7b2c0d1a3711bc24849c5b6f33aec740742440a127` |
| Installed 4090 catalog | `760d0df85d68f3e8206fce1ad16ccd80fc87d4a146b8a1d1c1cddfc053a75764` |
| December 22 catalog | `7f0710d3a6a3675a4828a9e3c23abc8796681dea4d5d175b2074652ba156209c` |

[Enrollment reference](https://github.com/cdal-dev/CDAL/tree/f488533e8ac6485386403a5ba81ead80e391cd68/db/mods). The ID check reads the published feature names and symbols. The mapped tests also check the game's instructions and the relationships between them.

## Dependencies

CDAL supplies the shared runtime and hook API. See the [license](CDAL-LICENSE.txt) and [third-party notices](CDAL-THIRD-PARTY-NOTICES.md). The optional [Crimson Mod Menu](https://github.com/dofo7777/Crimson-Mod-Menu) integration uses the included 1.2.0 API headers and their [MIT license](source/cmm/CRIMSON-MOD-MENU-LICENSE.txt).
