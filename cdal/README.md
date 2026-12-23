# Player Status Modifier CDAL Preview 2.51

**Steam 2.07.03 for Windows x64** (1.0.0.4090). The Release build passed offline checks with CDAL 0.10.0. Back up your settings and enable only one edition of PSM. Keep the CDAL ASI and its matching INI together.

| Check | Result |
| --- | --- |
| Enrollment | All 200 distinct IDs across 30 features resolve in both catalogs. The published groupings are unchanged. |
| Automated suite | 24/24 passed with the additional inventory fixtures. The HP instruction and branch check also passed. |
| Startup | All 15 reported groups registered with simulated Combat Evolved presence. Without it, the test skips Grounded Palm. Both current catalogs and the archived 3850 image passed the extended startup check. |
| Item gain | Verified the storage debit and insert sequence, stack eligibility, world receipts, catches, retail delivery and direct purchase contexts. The tests cover stock startup, the Kaehotic Creation holder callback registering first, PSM registering first and registration during setup. |
| Oxygen and mounts | The status group and reserve frame now use CDAL locations and checked instructions. The expanded village frame reads its saved actor instead of the row sentinel. The ride-off diagnostic observes the server acknowledgement. |
| Invalid inputs | Seven independently altered CDAL entries disabled their affected groups. The stock control stayed active. |

### Gameplay checks still needed

- At 2×, withdraw a stackable item and check the source debit and inventory gain independently. Try a deposit, a pickup, a catch, a vendor purchase and a nonstackable item. Check price and stock. The shared-holder test models registration order. It cannot measure a live transaction with another mod.
- Check the Breath gauge underwater and the configured Health and Stamina policy on an owned mount. Compare rider and mount, then dismount. Check ship healing on an occupied, damaged ship.
- Blackstar village and roof handlers cover the first restrictions. The separate placement result, obstacles and later regional dismount rules still apply. A registered hook or a summon animation alone does not establish a successful ride. The sensitive lifetime detours remain disabled.
- Retest heavy swings, Turning Slash, a single grounded Force Palm and a delayed triple combo. The isolated debit still waits for the continuation decision.

### Compatibility with later patches

The new [inventory profile](source/src/inventory_public_contract.h) validates 22 owner bodies, two chained blocks and 11 lifecycle routines. These local checks can still reject changed code after a CDAL refresh. There is no executable version allowlist in the vehicle selection path. The test harness uses stock image hashes to choose expected results. See the [feature list](features.json) and [test sources](verification/).

## Source history

[Preview 2.50 and the original 4090 failures](https://github.com/sreerajjayaraj/player-status-modifier/blob/6479989e88549cc701e626c3385dc6ced9380849/cdal/README.md) document the stock inventory, Oxygen and mount failures. The shared inventory support and existing user configuration are retained.

Original [Player Status Modifier](https://github.com/Orcax-1399/CrimsonDesert-player-status-modifier) by Orcax1399. The version resource credits NattKh and contributors. CDAL preview maintained by sreerajjay.

## Build and check

This folder contains source and tests. The original standalone trees remain separate. Use Windows x64, Visual Studio 2026 with the C++ workload, and the [official CDAL SDK 0.9.1](https://github.com/cdal-dev/CDAL/releases/tag/v0.9.1). The reference build used MSVC 19.52.37032, Windows SDK 10.0.26100.0 and CMake 4.3.1. See [SDK input hashes](sdk-inputs.sha512) and [source checksums](checksums.sha512).

Run these commands in PowerShell from this `cdal` directory. Set `CDAL_SDK` to the extracted SDK, `GAME_BIN` to the game's bin64 folder, and `CATALOG` to the full path of the matching official .cdal file. Use a new build directory. Keep catalog snapshots separate when comparing releases.

```powershell
cmake -S source -B build -G "Visual Studio 18 2026" -A x64 "-DCDAL_SDK_DIR=$env:CDAL_SDK" -DPSM_BUILD_TESTS=ON
cmake --build build --config Release --parallel 5
Get-FileHash .\build\Release\player-status-modifier-cdal-preview.asi
Copy-Item -LiteralPath "$env:GAME_BIN\cdal.dll" -Destination .\build\Release
ctest --test-dir build -C Release --output-on-failure
```

The default suite runs 10 tests. For all 24, add `"-DPSM_INVENTORY_TEST_IMAGE=$env:GAME_BIN/CrimsonDesert.exe" "-DPSM_INVENTORY_TEST_DATA=$env:TEST_DATA"` to the configure command. Set `TEST_DATA` to a private directory containing the original CDAL catalogs for 3850 and 3999 and the matching catalog for your 4090 or 4014 test executable. Use a fresh directory per run.

The reproduced `player-status-modifier-cdal-preview.asi` has SHA-256 `68975b9553f9c9acb141b2d43b6d753d8c02167f6221b2b7eeb905ede7257e9a`. The test executables use the installed official runtime copied into the build directory. For the optional ID check, use Python with `pefile` and the SDK's `cdal_tools`. Run only against a trusted local game executable.

```powershell
$env:PYTHONPATH = "$env:CDAL_SDK\python"
$image = Join-Path $env:GAME_BIN 'CrimsonDesert.exe'
$data = (New-Item -ItemType Directory -Path .\build\CDAL).FullName
$db = (Copy-Item -LiteralPath $env:CATALOG -Destination $data -PassThru).FullName
python -B .\verification\check_ids.py $image $db .\features.json
python -B .\verification\damage-native-witnesses.py $image $db
.\build\Release\mapped-startup-test.exe $image $data
.\build\Release\mapped-startup-test.exe $image $data --combat-present
python -B .\verification\check_refusals.py .\build\Release\mapped-startup-test.exe $image $db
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
