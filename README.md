# Paid Vehicles

Paid Vehicles is a standalone Dirt Town mod that adds equipment purchases and ownership to the Forward Station. Players can buy stock and compatible modded vehicles, attachments, and trailers. Equipment authors can set prices, map creators can tune purchase prices for a site, and code mods can build progression around ownership and vehicle access.

## What's new in 0.2.26

- Fixed equipment ownership across regular sites. Vehicle, attachment, and trailer purchases and sales are shared through the player profile. Sites with **Map-only ownership** enabled keep a separate fleet per save.
- Map authors can grant starting vehicles with their fitted attachments, preview equipment prices as they adjust price weights, set exact prices, and choose whether to honor external price overrides.

[Changelog and play-test checklist](CHANGELOG.md)

## Install and play

Paid Vehicles 0.2.26 supports Windows x64, Dirt Town 0.2.0 public Steam build 27366926 (`25c710534b58`), and Dirt Town Mod Loader 4.0.1. Install the loader's player ZIP before installing Paid Vehicles. [Dirt Town Mod Loader 4.0.1](https://github.com/veilednet/DirtTownModLoader/releases/tag/v4.0.1)

1. Close Dirt Town and place `Paid-Vehicles-0.2.26.zip` in the `mods` folder beside `dirttown.exe`. Leave the ZIP intact.
2. When updating, move the older Paid Vehicles ZIP or unpacked folder out of `mods` so the loader sees one copy.
3. Launch a single-player site. Open **Forward Station → Shop**, choose a vehicle, attachment, or trailer, and confirm the purchase.

Purchases use the in-game balance and unlock one unit per model for dispatch. Ordinary sites share equipment ownership through the player profile. Sites with **Map-only ownership** enabled store their fleet in the terrain save. If the Forward Station selects an unowned attachment, it dispatches the owned vehicle without it. Buy the attachment separately to have it fitted. Placed vehicles with a recognized model ID require ownership for entry by default. The game continues to handle Materials purchases.

To carry forward purchases from an older regular-site save, open that save once and save or leave the site normally. Sales already recorded in the shared fleet still take precedence.

Purchases and sales use Dirt Town's native profile balance by default. With Cash Control installed, a site with Cash Control enabled uses its own wallet.

Select an owned vehicle at the Forward Station and choose **Sell vehicle** beside **Despawn**. Select **Sell for** with the displayed amount to confirm. The station despawns deployed copies, removes the model from your fleet, and credits 75% of the current Shop price without a return fee. The Shop also supports selling owned vehicles.

Dirt Town loads Workshop equipment directly. The Shop prices the compatible equipment the game exposes in its station catalog. Generated prices are provisional. A fresh save with little or no money may need a starting equipment grant, mission payouts, or custom pricing to get going.

To temporarily restore standard dispatch and entry rules, set `vehicle ownership = off` in `mod_configs/paid_vehicles.ini` and restart. Set `vehicles shop = off` to disable the added Shop catalogs.

## For equipment mod authors

Use the `id` from the item's `[[item]]` entry in your format 2 `mod.toml`. Choose a distinct item ID so Paid Vehicles can match it to the game's station catalog. Exact author prices and calculated quotes require the item to be loaded by Dirt Town before it can appear in the Shop.

- **Steam Workshop.** Add a comment such as `# paid-vehicles: heavy_rock_bucket = 12500` to your manifest. The comment travels with the manifest through Dirt Town's Workshop publisher.
- **Complete folder download.** Include `paid-vehicles.toml` beside the manifest and put your item prices under `[prices]`.
- **Calculated prices.** Supply the equipment's usual Dirt Town specs, such as engine power, gearing, cargo space, blade size, or bucket geometry. Paid Vehicles fills in a quote using the available measurements and the appropriate reference prices.

Use positive whole amounts in game currency. The Shop shows the final quote after applying any local player overrides. Press **Alt+V** to open or refresh the read-only price preview and **Alt+N** to cycle through scanned definitions. The preview can include files from disabled packs. Check the Shop to confirm the game has loaded the item. [Equipment author guide and examples](MOD-AUTHOR-GUIDE.md)

## For map creators

To grant a starting vehicle, select it in the site editor, choose its attachment, check **Owned**, and save the map. A new single-player save starts with that vehicle model and its fitted attachment at no cost. Choosing **None** grants only the vehicle. The placement grants ownership when **Map-only ownership** is enabled as well.

1. Open a saved local map in the site editor and click **Pricing** in the bottom toolbar.
2. Turn on **Map-only ownership** to give this map its own fleet. Check **Set** next to the price weights you want the map to supply.
3. Search **Price preview** to see live quotes for installed vehicles, attachments, and trailers. Select an item to enter its exact **Map price**. Turn off **Honor external price overrides** to use calculated prices for items without a map price.
4. Click **Save** at the bottom of the Pricing panel. When sharing the map, include the generated `<map>.paid-vehicles.toml` alongside the map's `<map>.toml` in the local site folder, `%APPDATA%/Dirt Town/<profile>/sites/<map>/`. Keep both files together and give them the same map name. Include the compatible equipment pack when the map relies on modded items.

Map prices apply in all three player pricing modes and bypass price weights. The player's tuning mode controls how calculated prices use those weights. [Map packaging and tuning guide](package/paid_vehicles/PRICING.md)

## For code mod developers

Include [`paid_vehicles_api.h`](package/paid_vehicles/paid_vehicles_api.h) and resolve the versioned exports from the loaded Paid Vehicles DLL. Make calls from a main-thread `ML_FRAME` or `ML_TICK` callback with its current `site` value. Check the API version and table size before reading optional entries. If Paid Vehicles is an optional integration, handle a missing DLL or export and an unavailable result when there is no active single-player economy.

| Export | What you can do |
| --- | --- |
| `PVGetOwnershipApi` | Check, grant, or revoke ownership for loaded equipment. Use `visit_vehicles` to read current vehicle offers, prices, ownership, and affordability for the active site. |
| `PVGetVehicleAccessApi` | Read or temporarily override entry permission for all placed copies of a vehicle model during the active site session. |

For example, a mission mod can check whether the player owns a dozer, grant one as a reward, or lend a placed dozer for a job. Ownership grants are saved on the game's next normal save. For a loan, use `PV_VEHICLE_ACCESS_FORCE_ALLOW` during the job and restore `PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP` when it ends. Temporary entry overrides expire when the site closes or a save is loaded. [API reference and C++ examples](package/paid_vehicles/OWNERSHIP-API.md)

## Player price overrides

Create `mod_configs/paid_vehicles/prices.toml` in the Dirt Town installation folder to set exact item prices. Use `[vanilla]` with the native item ID for stock equipment, and `[overrides.<mod_id>]` with the manifest item ID for modded equipment.

```toml
[vanilla]
dozer = 65000

[overrides.my_tool_pack]
heavy_rock_bucket = 10000
```

For modded items, Paid Vehicles uses the first valid exact price from the personal override, packaged override, author sidecar, and author manifest comment, in that order. Items without a valid exact price receive a calculated quote. Personal stock prices take priority over packaged stock prices.

To adjust calculated prices across equipment, edit `mod_configs/paid_vehicles/tuning.toml`, which Paid Vehicles creates on launch if missing. The three modes are **map first with global fallback**, **global only**, and **map first with built-in defaults fallback**. Tuning applies per field. [Configuration keys and ranges](package/paid_vehicles/PRICING.md)

## Debugging and support

- **Clear a test site.** Set `spawner = true` in `mod_configs/mod_loader.ini` if the Spawner is disabled. In a single-player site, press **F10** and use **Paid Vehicles: Debug despawn all equipment**. The confirmation includes owned equipment. The Forward Station stays on the site, and a later terrain save can persist the removals. [Debug cleanup details](package/paid_vehicles/DEBUG-CLEANUP.md)
- **Report a problem.** Include your game build, Mod Loader version, Paid Vehicles version, and steps to reproduce it. Attach the relevant session log from `mods/logs/paid_vehicles/`. Paid Vehicles also writes to `mods/modloader.log`.

## Build from source

Use an x64 Visual Studio Developer Command Prompt and the Mod Loader 4.0.1 SDK. Run `build.cmd` with the path to the SDK folder that contains `modloader.h`. The [shared GUI headers](framework/gui) and [Dear ImGui sources](vendor/imgui) are part of this checkout and compile into the DLL. The build writes the DLL to `package/paid_vehicles/` and the pricing CLI to `build/`. [Mod Loader SDK](https://github.com/veilednet/DirtTownModLoader/blob/v4.0.1/docs/CODE_MODS.md)

```bat
build.cmd "C:\path\to\mod-loader\sdk"
```

To preview quotes for a set of equipment definitions, run:

```powershell
.\build\price-preview.exe .\package\paid_vehicles\prices.toml 'C:\path\to\mods'
```

The CLI uses the same pricing scanner as the Paid Vehicles DLL, including the stock references, equipment geometry estimates, and drivetrain adjustments. See the [pricing guide](package/paid_vehicles/PRICING.md) for CLI arguments that reproduce a map's tuning and player overrides.

After building, run `tests\run-shop-navigation.cmd "C:\path\to\mod-loader\sdk"` to check price resolution, Shop input, dispatch, cleanup, and ownership. Run `tests\run-shipping.cmd "C:\path\to\Dirt Town\dirttown.exe" "C:\path\to\mod-loader\sdk"` for the native build checks and loader fixture. The shipping test uses Python. [Project license](LICENSE) · [Third-party notices](package/paid_vehicles/THIRD-PARTY-LICENSES.txt)
